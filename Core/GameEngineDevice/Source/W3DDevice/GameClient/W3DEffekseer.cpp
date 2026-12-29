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

// FILE: W3DEffekseer.cpp /////////////////////////////////////////////////////
// GeneralsX @feature dhaap 27/12/2026 ModernEffekseer stage 1 (see W3DEffekseer.h).
//
// State hygiene of the draw (the Effekseer renderer talks to the Direct3D 9 device directly, behind the d3d8 layer and
// behind DX8Wrapper's caches):
//   before: pending DX8Wrapper state is applied, so the device holds what the caches say
//   around: the renderer saves and restores what it changes itself (blend, depth, cull, samplers 0-7 filter / address,
//           shaders, declaration, streams, indices, textures 0-7, 256 float constants of each stage); the states it
//           sets without restoring or relies on without setting (depth function, alpha function, fog, stencil, colour
//           write mask, sRGB decode) are saved, set and restored here
//   after:  the d3d8 layer's early-out caches and every DX8Wrapper cache are invalidated (the next engine draw sends its
//           full state again), and the scene-global fog / ambient states are seeded back into the cache
// The render target and depth buffer are never touched: the effects go into the scene target that is bound, before
// bloom / exposure / tone mapping, depth-tested against the scene.
//////////////////////////////////////////////////////////////////////////////

#include "W3DDevice/GameClient/W3DEffekseer.h"

#ifdef GX_EFFEKSEER

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <vector>
#include "Common/File.h"
#include "Common/FileSystem.h"
#include "Common/GlobalData.h"
#include "Common/GraphicsMaster.h"
#include "Common/GameUtility.h"
#include "GameClient/View.h"
#include "GameLogic/PartitionManager.h"
#include "W3DDevice/GameClient/W3DPostProcess.h"
#include "WW3D2/camera.h"
#include "WW3D2/d3d9bridge.h"
#include "WW3D2/dx8wrapper.h"
#include "WW3D2/shader.h"
#include "WW3D2/ww3d.h"
#include "gxeffekseer.h"

namespace
{
	/// GeneralsX @feature dhaap 29/12/2026 stage 2: what the game has playing (hidden while its place is under the fog of war)
	struct Playing { Int handle; Coord3D pos; Bool shown, soft; };
	std::vector<Playing> s_playing;
	const size_t MAX_PLAYING = 40;

	Bool inSight(const Coord3D &pos)
	{
		return ThePartitionManager == nullptr
			|| ThePartitionManager->getShroudStatusForPlayer(rts::getObservedOrLocalPlayerIndex_Safe(), &pos) == CELLSHROUD_CLEAR;
	}

	bool s_failed = false;			// the renderer could not be created on this device: off until the device changes
	void *s_failedDevice = nullptr;
	bool s_hooked = false;
	bool s_haveTime = false;
	unsigned int s_lastSyncMs = 0;
	std::string s_error;

	// Effects are authored as on an 8-bit picture: colour 1 = white. In the HDR scene the tone curve puts display white at
	// a linear scene value well above 1 (W3DPostProcess HDRTune: exposure 0.45, white 2.6), so the same colours come out
	// about three times too dark. This multiplier (applied in the effect's gamma space, see gxeffekseer.h) lifts them back
	// so a mid grey looks the same with ModernHDR on and off. GX_EFK_HDR / dev "efk hdr <value>" override it (tuning).
	float s_hdrIntensity = 0.0f;
	float hdrIntensity()
	{
		if (s_hdrIntensity <= 0.0f)
		{
			s_hdrIntensity = 1.35f;
			const char *env = getenv("GX_EFK_HDR");
			if (env != nullptr && atof(env) > 0.0)
				s_hdrIntensity = (float)atof(env);
		}
		return s_hdrIntensity;
	}

	// Effect and texture files come from the game's file system (generalsx.big or loose files)
	bool readGameFile(const char *path, void **data, size_t *size)
	{
		if (TheFileSystem == nullptr || path == nullptr)
			return false;
		File *file = TheFileSystem->openFile(path, File::READ | File::BINARY);
		if (file == nullptr)
			return false;
		const Int length = file->size();
		char *bytes = length > 0 ? file->readEntireAndClose() : nullptr;	// closes (and deletes) the file object
		if (bytes == nullptr)
		{
			if (length <= 0)
				file->close();
			return false;
		}
		void *copy = malloc((size_t)length);
		if (copy != nullptr)
			memcpy(copy, bytes, (size_t)length);
		delete[] bytes;
		*data = copy;
		*size = (size_t)length;
		return copy != nullptr;
	}

	// Device reset / release: Effekseer's buffers and textures are in the DEFAULT pool
	class EffekseerCleanupHook : public DX8_CleanupHook
	{
	public:
		virtual void ReleaseResources() override { GXEffekseer::On_Lost_Device(); }
		virtual void ReAcquireResources() override { GXEffekseer::On_Reset_Device(); }
	};
	EffekseerCleanupHook s_cleanupHook;

	// The d3d9 device is about to be released (or replaced): nothing of ours may hold on to it
	void onBridgeShutdown()
	{
		GXEffekseer::Shutdown();
		s_failed = false;
		s_failedDevice = nullptr;
	}

	// Creates the runtime on first use, and again after the device was replaced
	bool ensureReady()
	{
		void *device = GXBridge::Get_Device9();
		if (device == nullptr)
			return false;
		if (GXEffekseer::Is_Ready() && GXEffekseer::Get_Device() == device)
			return true;
		if (s_failed && s_failedDevice == device)
			return false;
		if (!s_hooked)
		{
			s_hooked = true;
			DX8Wrapper::AddCleanupHook(&s_cleanupHook);
			GXBridge::Add_Shutdown_Callback(onBridgeShutdown);
		}
		if (!GXEffekseer::Init(device, readGameFile))
		{
			s_failed = true;
			s_failedDevice = device;
			fprintf(stderr, "[GX_EFK] ModernEffekseer off: %s\n", GXEffekseer::Get_Last_Error());
			return false;
		}
		s_failed = false;
		fprintf(stderr, "[GX_EFK] ModernEffekseer: Effekseer runtime ready (Direct3D 9 renderer on the bridge)\n");
		return true;
	}
}

Bool W3DEffekseer::isAvailable()
{
	return TheGlobalData != nullptr && TheGlobalData->isModernEffekseer() && !TheGlobalData->m_headless && GXBridge::Is_Available();
}

Int W3DEffekseer::play(const char *name, const Coord3D &pos, Real scale)
{
	if (name == nullptr || name[0] == 0)
	{
		s_error = "no effect name";
		return -1;
	}
	if (!isAvailable())
	{
		s_error = "ModernEffekseer is off (needs ModernRenderer and the D3D9 bridge)";
		return -1;
	}
	if (!ensureReady())
	{
		s_error = GXEffekseer::Get_Last_Error();
		return -1;
	}
	std::string path = name;
	if (path.find('.') == std::string::npos)
		path = "Data/Effekseer/" + path + ".efkefc";
	const Int handle = GXEffekseer::Play(path.c_str(), pos.x, pos.y, pos.z, scale);
	s_error = handle < 0 ? GXEffekseer::Get_Last_Error() : "";
	return handle;
}

// GeneralsX @feature dhaap 29/12/2026 stage 2: an effect of the game.
void W3DEffekseer::burst(Look look, const Coord3D &pos, Real scale, const RGBColor *tint)
{
	static const char *const names[] = { "gx_streaks", "gx_chips", "gx_ring", "gx_emp" }	/* make_effekseer_effects.py */;
	if (!isAvailable() || GraphicsMaster::isClassic() || s_playing.size() >= MAX_PLAYING || !inSight(pos))
		return;
	Playing p;
	p.handle = play(names[look], pos, scale);
	if (p.handle < 0)
		return;
	p.pos = pos;
	p.shown = TRUE;
	p.soft = look != LOOK_CHIPS;
	if (tint != nullptr)
		GXEffekseer::Set_Tint(p.handle, tint->red, tint->green, tint->blue);
	s_playing.push_back(p);
}

// behind the loading screen: files, textures and shaders are used once, far too small to be seen
void W3DEffekseer::warm()
{
	if (!isAvailable() || TheTacticalView == nullptr)
		return;
	const Coord2D look = TheTacticalView->getPosition2D();
	const Coord3D at = { look.x, look.y, 0.0f };
	play("gx_streaks", at, 0.001f);
	play("gx_chips", at, 0.001f);
	play("gx_ring", at, 0.001f);
	play("gx_emp", at, 0.001f);
	GXEffekseer::Update(3.0f);
}

void W3DEffekseer::stop(Int handle)
{
	GXEffekseer::Stop(handle);
}

void W3DEffekseer::stopAll()
{
	GXEffekseer::Stop_All();
}

void W3DEffekseer::reset()
{
	GXEffekseer::Stop_All();
	GXEffekseer::Forget_Effects();
	s_playing.clear();
	s_haveTime = false;
}

Int W3DEffekseer::effectCount()
{
	return GXEffekseer::Get_Effect_Count();
}

Int W3DEffekseer::instanceCount()
{
	return GXEffekseer::Get_Instance_Count();
}

const char *W3DEffekseer::lastError()
{
	return s_error.c_str();
}

void W3DEffekseer::devAdvance(Real frames)
{
	if (GXEffekseer::Is_Ready() && frames > 0.0f)
	{
		// in steps the runtime accepts (it caps one update at 30 frames)
		for (Real left = frames; left > 0.0f; left -= 20.0f)
			GXEffekseer::Update(left < 20.0f ? left : 20.0f);
	}
}

void W3DEffekseer::devSetHdrIntensity(Real value)
{
	if (value > 0.0f)
		s_hdrIntensity = value;
}

void W3DEffekseer::update()
{
	if (!GXEffekseer::Is_Ready())
		return;
	if (!isAvailable())
	{
		// switched off at run time: nothing may keep playing unseen
		if (GXEffekseer::Get_Effect_Count() > 0)
			GXEffekseer::Stop_All();
		s_haveTime = false;
		return;
	}
	// The sync time is the clock of the engine's own client effects: it stands still while the game is paused or
	// frozen and runs with the game speed. Effekseer counts in frames of 1/60 s.
	const unsigned int nowMs = WW3D::Get_Sync_Time();
	Real dt = s_haveTime ? (Real)(Int)(nowMs - s_lastSyncMs) * 0.001f : 0.0f;
	s_lastSyncMs = nowMs;
	s_haveTime = true;
	if (dt < 0.0f || dt > 0.5f)
		dt = 0.0f;
	if (GXEffekseer::Get_Effect_Count() == 0)
		return;
	GXEffekseer::Update(dt * 60.0f);
	for (size_t i = 0; i < s_playing.size();)
	{
		Playing &p = s_playing[i];
		if (!GXEffekseer::Exists(p.handle))
		{
			p = s_playing.back();
			s_playing.pop_back();
			continue;
		}
		const Bool seen = inSight(p.pos);
		if (seen != p.shown)
		{
			p.shown = seen;
			GXEffekseer::Set_Shown(p.handle, seen);
		}
		++i;
	}
}

void W3DEffekseer::render(CameraClass &camera)
{
	if (!GXEffekseer::Is_Ready() || !isAvailable() || GraphicsMaster::isClassic())
		return;
	if (GXEffekseer::Get_Effect_Count() == 0)
		return;
	// Not in the mirrored water reflection pass (stage 1: the main view only)
	if (ShaderClass::Is_Backface_Culling_Inverted())
		return;
	LPDIRECT3DDEVICE8 pDev = DX8Wrapper::_Get_D3D_Device8();
	if (pDev == nullptr || GXBridge::Get_Device9() != GXEffekseer::Get_Device())
		return;
	GXEffekseer::On_Reset_Device();	// no-op unless a device reset released the buffers

	// W3D matrices are column-vector; Direct3D (and Effekseer) want the transposes. View space is right-handed (the
	// camera looks down -z) and the D3D projection carries the flip, which is exactly a right-handed Direct3D camera:
	// the runtime is set to a right-handed coordinate system to match.
	Matrix3D view3;
	camera.Get_View_Matrix(&view3);
	Matrix4x4 proj;
	camera.Get_D3D_Projection_Matrix(&proj);
	const Matrix4x4 viewT = Matrix4x4(view3).Transpose();
	const Matrix4x4 projT = proj.Transpose();

	// GeneralsX @feature dhaap 29/12/2026 stage 2: soft edges need the scene depth as z / w (only while such an effect is on screen)
	void *depth9 = nullptr;
	for (const Playing &p : s_playing)
		if (p.soft && p.shown && TheW3DPostProcess != nullptr)
		{
			depth9 = GXBridge::Peek_Texture9(TheW3DPostProcess->effekseerDepth(-projT[2][2], projT[3][2]));
			break;
		}

	DX8Wrapper::Apply_Render_State_Changes();

	static const D3DRENDERSTATETYPE s_states[] = {
		D3DRS_ZFUNC, D3DRS_ALPHAFUNC, D3DRS_FOGENABLE, D3DRS_STENCILENABLE, D3DRS_COLORWRITEENABLE,
		// restored by the renderer too; kept here so the result does not depend on its list
		D3DRS_ZENABLE, D3DRS_ZWRITEENABLE, D3DRS_ALPHABLENDENABLE, D3DRS_ALPHATESTENABLE, D3DRS_ALPHAREF, D3DRS_CULLMODE,
		D3DRS_SRCBLEND, D3DRS_DESTBLEND, D3DRS_BLENDOP, D3DRS_LIGHTING, D3DRS_SHADEMODE };
	const int numStates = (int)(sizeof(s_states) / sizeof(s_states[0]));
	DWORD saved[sizeof(s_states) / sizeof(s_states[0])];
	for (int i = 0; i < numStates; ++i)
	{
		saved[i] = 0;
		pDev->GetRenderState(s_states[i], &saved[i]);
	}
	const unsigned savedSrgb = GXBridge::Get_SRGB_Mask();

	// The scene target holds linear light when ModernHDR runs (RGBA16F): effect textures are then decoded from sRGB by
	// the sampler and the stock shaders convert the finished colour to linear. The 8-bit target takes the colours as
	// authored. Only sampler 0 is decoded: it is the colour texture in every stock shader, the others carry data (normal
	// map of the lit material, depth, distortion).
	const bool linear = TheW3DPostProcess != nullptr && TheW3DPostProcess->isHDRScene();
	GXBridge::Set_SRGB_Mask(linear ? 0x1u : 0u);
	pDev->SetRenderState(D3DRS_ZFUNC, D3DCMP_LESSEQUAL);
	pDev->SetRenderState(D3DRS_ALPHAFUNC, D3DCMP_GREATER);	// the renderer enables the alpha test with reference 0
	pDev->SetRenderState(D3DRS_FOGENABLE, FALSE);
	pDev->SetRenderState(D3DRS_STENCILENABLE, FALSE);
	// Colour only: the scene alpha is the bloom's emissive mask in the 8-bit path (W3DPostProcess, ModernBloom)
	pDev->SetRenderState(D3DRS_COLORWRITEENABLE, D3DCOLORWRITEENABLE_RED | D3DCOLORWRITEENABLE_GREEN | D3DCOLORWRITEENABLE_BLUE);

	GXEffekseer::DrawParams params;
	params.view = &viewT[0][0];
	params.projection = &projT[0][0];
	params.depthTexture = depth9;
	params.linearTarget = linear;
	params.intensity = linear ? hdrIntensity() : 1.0f;
	// Smoke and dust (nodes with the "Lighting" material) take the map's sun and ambient light, so they follow the time
	// of day instead of glowing at night. Stage 1: the first global light only, no point lights, no shadows.
	{
		const GlobalData::TerrainLighting &light = TheGlobalData->m_terrainObjectsLighting[TheGlobalData->m_timeOfDay][0];
		const RGBColor &sun = light.diffuse;
		const RGBColor &ambient = light.ambient;
		const Coord3D &travel = light.lightPos;	// the direction the light travels
		Real length = sqrtf(travel.x * travel.x + travel.y * travel.y + travel.z * travel.z);
		if (length < 1.0e-4f)
			length = 1.0f;
		params.sunDirection[0] = -travel.x / length;
		params.sunDirection[1] = -travel.y / length;
		params.sunDirection[2] = -travel.z / length;
		params.sunColor[0] = sun.red; params.sunColor[1] = sun.green; params.sunColor[2] = sun.blue;
		params.ambientColor[0] = ambient.red; params.ambientColor[1] = ambient.green; params.ambientColor[2] = ambient.blue;
	}
	GXEffekseer::Draw(params);

	for (int i = 0; i < numStates; ++i)
		pDev->SetRenderState(s_states[i], saved[i]);
	GXBridge::Set_SRGB_Mask(savedSrgb);
	GXBridge::Invalidate_D3D8_Caches();
	DX8Wrapper::Invalidate_Cached_Render_States();
	// Invalidate_Cached_Render_States leaves "unknown" in the cache and the scene-global states are only sent once per
	// scene: seed them back from the device for the draws that follow (as W3DPostProcess does after its in-scene passes)
	static const D3DRENDERSTATETYPE s_globalStates[] = {
		D3DRS_FOGSTART, D3DRS_FOGEND, D3DRS_FOGCOLOR, D3DRS_FOGTABLEMODE, D3DRS_FOGVERTEXMODE, D3DRS_RANGEFOGENABLE, D3DRS_AMBIENT };
	for (size_t i = 0; i < sizeof(s_globalStates) / sizeof(s_globalStates[0]); ++i)
	{
		DWORD value = 0;
		if (SUCCEEDED(pDev->GetRenderState(s_globalStates[i], &value)))
			DX8Wrapper::Set_DX8_Render_State(s_globalStates[i], value);
	}
}

#else	// !GX_EFFEKSEER: the library is not part of this build (WebGPU)

Bool W3DEffekseer::isAvailable() { return FALSE; }
Int W3DEffekseer::play(const char *, const Coord3D &, Real) { return -1; }
void W3DEffekseer::burst(Look, const Coord3D &, Real, const RGBColor *) {}
void W3DEffekseer::warm() {}
void W3DEffekseer::stop(Int) {}
void W3DEffekseer::stopAll() {}
void W3DEffekseer::update() {}
void W3DEffekseer::render(CameraClass &) {}
void W3DEffekseer::reset() {}
Int W3DEffekseer::effectCount() { return 0; }
Int W3DEffekseer::instanceCount() { return 0; }
const char *W3DEffekseer::lastError() { return "Effekseer is not part of this build"; }
void W3DEffekseer::devSetHdrIntensity(Real) {}
void W3DEffekseer::devAdvance(Real) {}

#endif
