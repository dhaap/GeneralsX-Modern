/*
**	Command & Conquer Generals Zero Hour(tm)
**	Copyright 2026 Electronic Arts Inc.
**
**	This program is free software: you can redistribute it and/or modify
**	it under the terms of the GNU General Public License as published by
**	the Free Software Foundation, either version 3 of the License, or
**	(at your option) any later version.
**
**	This program is distributed in the hope that it will be useful,
**	but WITHOUT ANY WARRANTY; without even the implied warranty of
**	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
**	GNU General Public License for more details.
**
**	You should have received a copy of the GNU General Public License
**	along with this program.  If not, see <http://www.gnu.org/licenses/>.
*/


// FILE: gxeffekseer.cpp //////////////////////////////////////////////////////
// GeneralsX @feature dhaap 27/12/2026 ModernEffekseer stage 1 (see gxeffekseer.h). Compiled as C++17 inside the
// gx_effekseer library, without the game's precompiled header: the only file of ours that includes Effekseer.
//////////////////////////////////////////////////////////////////////////////

#include "gxeffekseer.h"

#include <Effekseer.h>
#include <EffekseerRendererDX9.h>
// The renderer's material loader is replaced below (the upstream one needs the HLSL compiler)
#include <EffekseerRendererDX9/EffekseerRendererDX9.MaterialLoader.h>
// Internal: the per-node emissive scale is the only colour multiplier the stock shaders have (see applyIntensity)
#include <Effekseer/Effekseer.EffectNode.h>
#include <EffekseerRendererDX9/GraphicsDevice.h>

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <map>
#include <string>
#include <vector>

// ---------------------------------------------------------------------------------------------------------------------
// Stand-in for EffekseerRendererDX9.MaterialLoader.cpp (left out of the build, see cmake/effekseer.cmake): material
// files (.efkmat) would need D3DCompile at load time. Effects that use one keep playing with their node invisible.
// ---------------------------------------------------------------------------------------------------------------------
namespace EffekseerRendererDX9
{
	MaterialLoader::MaterialLoader(const Backend::GraphicsDeviceRef graphicsDevice, ::Effekseer::FileInterfaceRef fileInterface)
		: graphicsDevice_(graphicsDevice), fileInterface_(fileInterface)
	{
	}
	MaterialLoader::~MaterialLoader() {}
	::Effekseer::MaterialRef MaterialLoader::Load(const char16_t *) { return nullptr; }
	::Effekseer::MaterialRef MaterialLoader::Load(const void *, int32_t, ::Effekseer::MaterialFileType) { return nullptr; }
	void MaterialLoader::Unload(::Effekseer::MaterialRef) {}
	::Effekseer::MaterialRef MaterialLoader::LoadAcutually(::Effekseer::MaterialFile &, ::Effekseer::CompiledMaterialBinary *) { return nullptr; }
}

namespace
{
	GXEffekseer::ReadFileFunc s_readFile = nullptr;
	IDirect3DDevice9 *s_device = nullptr;
	::Effekseer::ManagerRef s_manager;
	::EffekseerRendererDX9::RendererRef s_renderer;
	// A loaded effect and the emissive scale each of its nodes was authored with: the global intensity is applied by
	// rewriting that node setting (the stock shaders have no global colour multiplier), see setIntensity
	struct LoadedEffect
	{
		::Effekseer::EffectRef effect;
		std::vector<std::pair<::Effekseer::EffectNode *, float> > authoredEmissive;
	};
	std::map<std::string, LoadedEffect> s_effects;
	float s_intensity = 1.0f;
	std::vector<::Effekseer::Handle> s_handles;	// played, pruned in Get_Effect_Count
	bool s_lost = false;
	std::string s_error;

	// Effect-only random stream (never the game logic's, never libc's shared one)
	uint32_t s_rand = 0x2F6E2B1u;
	int effectRand()
	{
		s_rand = s_rand * 1664525u + 1013904223u;
		return (int)((s_rand >> 16) & 0x7FFF);
	}

	std::string toUtf8(const char16_t *path)
	{
		std::string out;
		for (; path && *path; ++path)
		{
			const unsigned c = *path;
			if (c < 0x80)
				out += (char)(c == '\\' ? '/' : c);
			else if (c < 0x800)
			{
				out += (char)(0xC0 | (c >> 6));
				out += (char)(0x80 | (c & 0x3F));
			}
			else
			{
				out += (char)(0xE0 | (c >> 12));
				out += (char)(0x80 | ((c >> 6) & 0x3F));
				out += (char)(0x80 | (c & 0x3F));
			}
		}
		return out;
	}

	std::u16string toUtf16(const std::string &s)	// paths are ASCII
	{
		std::u16string out;
		for (size_t i = 0; i < s.size(); ++i)
			out += (char16_t)(unsigned char)s[i];
		return out;
	}

	class MemoryReader : public ::Effekseer::FileReader
	{
	public:
		MemoryReader(void *data, size_t size) : m_data((unsigned char *)data), m_size(size), m_pos(0) {}
		~MemoryReader() override { free(m_data); }
		size_t Read(void *buffer, size_t size) override
		{
			if (size > m_size - m_pos)
				size = m_size - m_pos;
			memcpy(buffer, m_data + m_pos, size);
			m_pos += size;
			return size;
		}
		void Seek(int position) override { m_pos = position < 0 ? 0 : ((size_t)position > m_size ? m_size : (size_t)position); }
		int GetPosition() const override { return (int)m_pos; }
		size_t GetLength() const override { return m_size; }

	private:
		unsigned char *m_data;
		size_t m_size;
		size_t m_pos;
	};

	// Textures (and anything else an effect refers to) come through the game's file system, read-only
	class GameFileInterface : public ::Effekseer::FileInterface
	{
	public:
		::Effekseer::FileReaderRef OpenRead(const char16_t *path) override
		{
			void *data = nullptr;
			size_t size = 0;
			const std::string p = toUtf8(path);
			if (!s_readFile || !s_readFile(p.c_str(), &data, &size) || !data)
			{
				fprintf(stderr, "[GX_EFK] file not found: %s\n", p.c_str());
				return nullptr;
			}
			return ::Effekseer::MakeRefPtr<MemoryReader>(data, size);
		}
		::Effekseer::FileWriterRef OpenWrite(const char16_t *) override { return nullptr; }
	};

	void collectNodes(::Effekseer::EffectNode *node, LoadedEffect &loaded)
	{
		if (node == nullptr)
			return;
		loaded.authoredEmissive.push_back(std::make_pair(node, node->GetBasicRenderParameter().EmissiveScaling));
		for (int i = 0; i < node->GetChildrenCount(); ++i)
			collectNodes(node->GetChild(i), loaded);
	}

	void applyIntensity(LoadedEffect &loaded)
	{
		for (size_t i = 0; i < loaded.authoredEmissive.size(); ++i)
		{
			// The public SetBasicRenderParameter does not carry the emissive scale: write the node's own copies
			// (internal header of the pinned version; check on an Effekseer upgrade)
			::Effekseer::EffectNodeImplemented *node = static_cast<::Effekseer::EffectNodeImplemented *>(loaded.authoredEmissive[i].first);
			const float value = loaded.authoredEmissive[i].second * s_intensity;
			node->RendererCommon.EmissiveScaling = value;
			node->RendererCommon.BasicParameter.EmissiveScaling = value;
		}
	}

	void setIntensity(float intensity)
	{
		if (intensity <= 0.0f)
			intensity = 1.0f;
		if (intensity == s_intensity)
			return;
		s_intensity = intensity;
		for (std::map<std::string, LoadedEffect>::iterator it = s_effects.begin(); it != s_effects.end(); ++it)
			applyIntensity(it->second);
	}

	::Effekseer::Color toColor(const float *rgb)
	{
		int v[3];
		for (int i = 0; i < 3; ++i)
		{
			v[i] = (int)(rgb[i] * 255.0f + 0.5f);
			v[i] = v[i] < 0 ? 0 : (v[i] > 255 ? 255 : v[i]);
		}
		return ::Effekseer::Color((uint8_t)v[0], (uint8_t)v[1], (uint8_t)v[2], 255);
	}

	::Effekseer::Matrix44 toMatrix44(const float *m)
	{
		::Effekseer::Matrix44 out;
		for (int r = 0; r < 4; ++r)
			for (int c = 0; c < 4; ++c)
				out.Values[r][c] = m[r * 4 + c];
		return out;
	}
}

bool GXEffekseer::Init(void *device9, ReadFileFunc readFile)
{
	Shutdown();
	s_error.clear();
	if (!device9)
	{
		s_error = "no Direct3D 9 device";
		return false;
	}
	s_readFile = readFile;
	IDirect3DDevice9 *device = (IDirect3DDevice9 *)device9;

	// 4000 sprites per draw batch, 8000 particle instances in all: far above stage 1's needs, 1.4 MB of buffers
	s_renderer = ::EffekseerRendererDX9::Renderer::Create(device, 4000);
	if (s_renderer == nullptr)
	{
		s_error = "the Direct3D 9 renderer could not be created (shader model 3 needed)";
		return false;
	}
	s_renderer->SetRestorationOfStatesFlag(true);

	s_manager = ::Effekseer::Manager::Create(8000);
	if (s_manager == nullptr)
	{
		s_renderer.Reset();
		s_error = "the effect manager could not be created";
		return false;
	}
	// No LaunchWorkerThreads: updates run on the calling (render) thread
	s_manager->SetRandFunc(effectRand);
	s_manager->SetCoordinateSystem(::Effekseer::CoordinateSystem::RH);
	s_manager->SetSpriteRenderer(s_renderer->CreateSpriteRenderer());
	s_manager->SetRibbonRenderer(s_renderer->CreateRibbonRenderer());
	s_manager->SetRingRenderer(s_renderer->CreateRingRenderer());
	s_manager->SetTrackRenderer(s_renderer->CreateTrackRenderer());
	s_manager->SetModelRenderer(s_renderer->CreateModelRenderer());
	::Effekseer::FileInterfaceRef files = ::Effekseer::MakeRefPtr<GameFileInterface>();
	s_manager->SetTextureLoader(s_renderer->CreateTextureLoader(files));
	s_manager->SetModelLoader(s_renderer->CreateModelLoader(files));
	s_manager->SetMaterialLoader(s_renderer->CreateMaterialLoader(files));
	s_manager->SetCurveLoader(::Effekseer::MakeRefPtr<::Effekseer::CurveLoader>(files));

	s_device = device;
	s_lost = false;
	return true;
}

void GXEffekseer::Shutdown()
{
	if (s_manager != nullptr)
		s_manager->StopAllEffects();
	s_effects.clear();
	s_handles.clear();
	s_manager.Reset();
	s_renderer.Reset();
	s_device = nullptr;
	s_lost = false;
}

bool GXEffekseer::Is_Ready()
{
	return s_manager != nullptr && s_renderer != nullptr;
}

void *GXEffekseer::Get_Device()
{
	return s_device;
}

void GXEffekseer::On_Lost_Device()
{
	if (!Is_Ready() || s_lost)
		return;
	s_renderer->OnLostDevice();
	s_lost = true;
}

void GXEffekseer::On_Reset_Device()
{
	if (!Is_Ready() || !s_lost)
		return;
	s_renderer->OnResetDevice();
	s_lost = false;
}

int GXEffekseer::Play(const char *path, float x, float y, float z, float scale)
{
	if (!Is_Ready() || !path || !*path)
	{
		s_error = "not ready";
		return -1;
	}
	::Effekseer::EffectRef effect;
	const std::map<std::string, LoadedEffect>::iterator it = s_effects.find(path);
	if (it != s_effects.end())
		effect = it->second.effect;
	else
	{
		void *data = nullptr;
		size_t size = 0;
		if (!s_readFile || !s_readFile(path, &data, &size) || !data)
		{
			s_error = std::string("file not found: ") + path;
			return -1;
		}
		// Textures are looked up beside the effect file
		std::string dir = path;
		const size_t slash = dir.find_last_of('/');
		dir = slash == std::string::npos ? std::string() : dir.substr(0, slash);
		const std::u16string dir16 = toUtf16(dir);
		effect = ::Effekseer::Effect::Create(s_manager, data, (int32_t)size, 1.0f, dir16.c_str());
		free(data);
		if (effect == nullptr)
		{
			s_error = std::string("not an Effekseer effect (or a newer format): ") + path;
			return -1;
		}
		LoadedEffect &loaded = s_effects[path];
		loaded.effect = effect;
		collectNodes(effect->GetRoot(), loaded);
		applyIntensity(loaded);
	}
	const ::Effekseer::Handle handle = s_manager->Play(effect, 0.0f, 0.0f, 0.0f);
	if (handle < 0)
	{
		s_error = "no free effect slot";
		return -1;
	}
	// Effects are authored y-up (Effekseer's convention); the game world is z-up, both right-handed:
	// effect x -> world x, effect y -> world z, effect z -> world -y (a proper rotation, no mirroring).
	::Effekseer::Matrix43 m;
	m.Value[0][0] = scale; m.Value[0][1] = 0.0f;   m.Value[0][2] = 0.0f;
	m.Value[1][0] = 0.0f;  m.Value[1][1] = 0.0f;   m.Value[1][2] = scale;
	m.Value[2][0] = 0.0f;  m.Value[2][1] = -scale; m.Value[2][2] = 0.0f;
	m.Value[3][0] = x;     m.Value[3][1] = y;      m.Value[3][2] = z;
	s_manager->SetMatrix(handle, m);
	s_handles.push_back(handle);
	s_error.clear();
	return (int)handle;
}

void GXEffekseer::Set_Tint(int handle, float r, float g, float b)
{
	const float rgb[3] = { r, g, b };
	if (Is_Ready() && handle >= 0)
		s_manager->SetAllColor((::Effekseer::Handle)handle, toColor(rgb));
}

void GXEffekseer::Set_Shown(int handle, bool shown)
{
	if (Is_Ready() && handle >= 0)
		s_manager->SetShown((::Effekseer::Handle)handle, shown);
}

void GXEffekseer::Stop(int handle)
{
	if (Is_Ready() && handle >= 0)
		s_manager->StopEffect((::Effekseer::Handle)handle);
}

void GXEffekseer::Stop_All()
{
	if (Is_Ready())
		s_manager->StopAllEffects();
}

bool GXEffekseer::Exists(int handle)
{
	return Is_Ready() && handle >= 0 && s_manager->Exists((::Effekseer::Handle)handle);
}

void GXEffekseer::Forget_Effects()
{
	s_effects.clear();
}

void GXEffekseer::Update(float frames)
{
	if (!Is_Ready())
		return;
	if (frames < 0.0f)
		frames = 0.0f;
	if (frames > 30.0f)	// a long stall: do not simulate it step by step
		frames = 30.0f;
	::Effekseer::Manager::UpdateParameter up;
	up.DeltaFrame = frames;
	up.UpdateInterval = 1.0f;
	up.SyncUpdate = true;
	s_manager->Update(up);
}

void GXEffekseer::Draw(const DrawParams &params)
{
	if (!Is_Ready() || s_lost || !params.view || !params.projection)
		return;
	s_renderer->SetCameraMatrix(toMatrix44(params.view));
	s_renderer->SetProjectionMatrix(toMatrix44(params.projection));
	// Linear (HDR) target: with sRGB decoding on the texture samplers (set by the caller) the stock shaders multiply
	// texture and vertex colour in gamma space as authored and convert the result to linear light.
	s_renderer->SetMaintainGammaColorInLinearColorSpace(params.linearTarget);
	setIntensity(params.intensity);
	s_renderer->SetLightDirection(::Effekseer::Vector3D(params.sunDirection[0], params.sunDirection[1], params.sunDirection[2]));
	s_renderer->SetLightColor(toColor(params.sunColor));
	s_renderer->SetLightAmbientColor(toColor(params.ambientColor));
	::EffekseerRenderer::DepthReconstructionParameter depth;
	::Effekseer::Backend::TextureRef depthTexture;
	if (params.depthTexture != nullptr)
	{
		// the stock shaders turn z / w back into a distance: (z w - y) / (x - z zz) with (x, y, zz, w) = these four
		depth.ProjectionMatrix33 = params.projection[10];
		depth.ProjectionMatrix34 = params.projection[14];
		depth.ProjectionMatrix43 = -1.0f;
		depth.ProjectionMatrix44 = 0.0f;
		depthTexture = static_cast<::EffekseerRendererDX9::Backend::GraphicsDevice *>(s_renderer->GetGraphicsDevice().Get())->CreateTexture((IDirect3DTexture9 *)params.depthTexture, {}, {});
	}
	s_renderer->SetDepth(depthTexture, depth);
	if (s_renderer->BeginRendering())
	{
		s_manager->Draw();
		s_renderer->EndRendering();
	}
	s_renderer->SetDepth(nullptr, depth);	// the texture belongs to the game
}

int GXEffekseer::Get_Instance_Count()
{
	return Is_Ready() ? (int)s_manager->GetTotalInstanceCount() : 0;
}

int GXEffekseer::Get_Effect_Count()
{
	if (!Is_Ready())
		return 0;
	int count = 0;
	for (size_t i = 0; i < s_handles.size();)
	{
		if (s_manager->Exists(s_handles[i]))
		{
			++count;
			++i;
		}
		else
		{
			s_handles[i] = s_handles.back();
			s_handles.pop_back();
		}
	}
	return count;
}

const char *GXEffekseer::Get_Last_Error()
{
	return s_error.c_str();
}
