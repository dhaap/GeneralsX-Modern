/*
**	Command & Conquer Generals Zero Hour(tm)
**	Copyright 2025 Electronic Arts Inc.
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


// FILE: softparticles.cpp ////////////////////////////////////////////////////
// GeneralsX @feature dhaap 30/11/2026 ModernSoftParticles, see softparticles.h.
///////////////////////////////////////////////////////////////////////////////

#include "softparticles.h"
#include "scenedepth.h"
#include "sunshadowmap.h"	// GeneralsX @feature dhaap 07/12/2026 ModernLitParticles
#include "shaderprogram.h"
#include "shader.h"
#include "firelight.h"	// GeneralsX @bugfix dhaap 26/12/2026 
#include "dx8wrapper.h"
#include "assetmgr.h"	// GeneralsX @feature dhaap 28/12/2026 light vector sprites
#include "texture.h"
#include "W3DDevice/GameClient/W3DShaderBytecode.h"
#include <algorithm>
#include <bit>
#include <cstdlib>
#include <cmath>
#include <cstdio>

namespace
{
	enum
	{
		SOFT_VS_FOG			= SM3_VS_FOG_PARAMS,			// c9
		SOFT_VS_WORLD_VIEW	= SM3_VS_FEATURE_BASE,		// c36-39
		SOFT_VS_PROJECTION	= SM3_VS_FEATURE_BASE + 4,	// c40-43
		SOFT_VS_DEPTH		= SM3_VS_FEATURE_BASE + 8,	// c44
		SOFT_PS_FOG_COLOR	= SM3_PS_FOG_COLOR,			// c1
		SOFT_PS_COMBINE		= SM3_PS_FEATURE_BASE,		// c16
		SOFT_PS_FADE		= SM3_PS_FEATURE_BASE + 1,	// c17
		SOFT_PS_SCREEN		= SM3_PS_FEATURE_BASE + 2,	// c18
		SOFT_PS_PARAMS		= SM3_PS_FEATURE_BASE + 3,	// c19
		SOFT_SAMPLER_DEPTH	= 6,								// s6 (s7 = sun shadow map)
		// GeneralsX @feature dhaap 07/12/2026 ModernLitParticles (SoftParticleLitVS/PS)
		LIT_VS_VIEW_TO_WORLD	= SM3_VS_FEATURE_BASE + 9,	// c45-48
		LIT_PS_BASE			= SM3_PS_FEATURE_BASE + 4,	// c20-c35
		LIT_PS_COUNT		= 16,
	};

	// GeneralsX @feature dhaap 07/12/2026 ModernLitParticles tuning (dev override GX_LITP=strength,wrap,pointGain,bulge,
	// hemi,nightRef,cap,emissive)
	const float LIT_STRENGTH		= 0.7f;		// 0 = unlit, 1 = fully relit (0.85 made dust in building shadows near black-brown)
	const float LIT_WRAP			= 0.6f;		// sun wrap (light through thin smoke)
	const float LIT_POINT_GAIN		= 0.45f;	// explosion / fire light gain (1.0 painted the dust around a blast flat yellow)
	const float LIT_BULGE			= 0.85f;	// billboard offset -> sphere normal scale (< 1: softer limb)
	const float LIT_HEMI			= 0.25f;	// sky (up) vs ground (down) ambient
	const float LIT_NIGHT_REF		= 0.55f;	// average light below this darkens the smoke (night / dusk maps)
	const float LIT_CAP_GAMMA		= 2.0f;		// light multiplier cap, gamma path
	const float LIT_CAP_HDR			= 2.5f;		// light multiplier cap, ModernHDR (linear)
	const float LIT_SUN_AVERAGE		= 0.75f;	// mean wrapped N.L of the visible half (camera above, sun high; 0.55 = whole sphere brightened dust ~20%)

	float			_LitTune[8] = { LIT_STRENGTH, LIT_WRAP, LIT_POINT_GAIN, LIT_BULGE, LIT_HEMI, LIT_NIGHT_REF, 0.0f, 1.0f };
	bool			_LitTuneRead = false;
	SoftParticleLightingStruct	_Lighting;
	Vector4		_LitPS[LIT_PS_COUNT];
	Matrix4x4	_LitViewToWorld(true);
	bool			_LitShadow = false;

	float Srgb_To_Linear(float c)
	{
		c = std::max(c, 0.0f);
		return (c <= 0.04045f) ? c * (1.0f / 12.92f) : powf((c + 0.055f) * (1.0f / 1.055f), 2.4f);
	}
	Vector3 Srgb_To_Linear(const Vector3& c)
	{
		return Vector3(Srgb_To_Linear(c.X), Srgb_To_Linear(c.Y), Srgb_To_Linear(c.Z));
	}
	float Luminance(const Vector3& c)
	{
		return 0.2126f * c.X + 0.7152f * c.Y + 0.0722f * c.Z;
	}

	// World units over which a particle fades out in front of the opaque world. Explosion billboards are ~20-80 units.
	const float SOFT_FADE_DISTANCE = 14.0f;
	// GeneralsX @bugfix dhaap 09/12/2026 additive (fire / flash) billboards: a fireball card is centred in the vehicle /
	// ground it engulfs, so 14 units of fade hollowed out its whole middle (explosions read smaller than stock). A short
	// fade still hides the hard cut line where the card meets the ground. Dev override GX_SOFT_FADE_ADDITIVE.
	const float SOFT_FADE_DISTANCE_ADDITIVE = 4.0f;
	// GeneralsX @bugfix dhaap 03/12/2026 ModernBloom: particle brightness below this marks no emissive mask.
	const float SOFT_BLOOM_MASK_FLOOR = 0.65f;	// GeneralsX @bugfix dhaap 08/12/2026 0.35 -> 0.65: big fireballs bloomed into a haze over the vehicle

	// GeneralsX @bugfix dhaap 09/12/2026 ModernHDR: additive ONE / ONE particles (fire, flashes) scale their hot texels by
	// 1 + this so explosion cores reach the tonemap white like the clipped 8-bit path (SoftParticlePS c19.w).
	// Dev override GX_PARTICLE_HDRGAIN.
	const float SOFT_HDR_EMISSIVE_GAIN = 2.5f;

	// GeneralsX @feature dhaap 28/12/2026 light vector sprites (SoftParticleLitPS c39, s4): the smoke flipbook GXSmokeFB has a
	// companion GXSmokeLM (make_flipbooks.py) that says how each texel answers to light from a direction. Dev override
	// GX_SMOKELM=sunGain,skyGain,pointGain.
	enum { LIGHTVEC_PS = 39, LIGHTVEC_SAMPLER = 4 };
	const char* const LIGHTVEC_BASE_NAME = "GXSmokeFB.tga";
	const char* const LIGHTVEC_NAME = "GXSmokeLM.tga";
	float			_LightVecTune[3] = { 0.85f, 0.84f, 2.2f };	// front lit = the plain picture (mean 0.74 x tint, as before)
	bool			_LightVecTuneRead = false;
	TextureClass*	_LightVecTex = nullptr;
	const TextureBaseClass*	_LightVecBase = nullptr;	// the smoke flipbook, once seen (compared by pointer from then on)
	bool			_LightVecBound = false;

	Matrix4x4	_Projection(true);
	Vector4		_ScreenMap(0.5f, -0.5f, 0.5f, 0.5f);
	bool			_DepthBound = false;
}

bool						SoftParticlesClass::Enabled		= false;
bool						SoftParticlesClass::Marking		= false;
float						SoftParticlesClass::MarkSize	= 0.0f;	// GeneralsX @bugfix dhaap 09/12/2026
bool						SoftParticlesClass::ShortFade	= false;	// GeneralsX @feature dhaap 10/12/2026 ModernJetVapor
bool						SoftParticlesClass::BatchOk		= false;
bool						SoftParticlesClass::LastBatchOk	= false;
bool						SoftParticlesClass::BatchChecked	= false;
bool						SoftParticlesClass::Bound			= false;
ShaderProgramClass*	SoftParticlesClass::Program		= nullptr;
bool						SoftParticlesClass::LightVectors	= false;	// GeneralsX @feature dhaap 28/12/2026
bool						SoftParticlesClass::LitOn			= false;	// GeneralsX @feature dhaap 07/12/2026 ModernLitParticles
ShaderProgramClass*	SoftParticlesClass::LitProgram	= nullptr;
ShaderProgramClass*	SoftParticlesClass::LitVecProgram	= nullptr;	// GeneralsX @feature dhaap 28/12/2026

void SoftParticlesClass::Begin_Batch()
{
	BatchChecked = false;
	BatchOk = false;
}

void SoftParticlesClass::End_Batch()
{
	End();
	BatchChecked = false;
	BatchOk = false;
}

static bool Check_Batch(ShaderProgramClass*& program)
{
	if (!DX8Wrapper::Supports_SM3() || !SceneDepthClass::Is_Valid() || SceneDepthClass::Is_Depth_Pass()) return false;

	if (!program) {
		program = ShaderProgramClass::Create("SoftParticle", W3DShaderBytecode::SoftParticleVS, W3DShaderBytecode::SoftParticlePS);
	}
	if (!program || program->Has_Failed()) return false;

	// The depth target must match the render target the particles go to (same size, same camera viewport).
	IDirect3DDevice8* dev = DX8Wrapper::_Get_D3D_Device8();
	if (!dev) return false;
	IDirect3DSurface8* target = nullptr;
	if (FAILED(dev->GetRenderTarget(&target)) || !target) return false;
	D3DSURFACE_DESC desc;
	const bool sizeOk = SUCCEEDED(target->GetDesc(&desc)) &&
		(int)desc.Width == SceneDepthClass::Get_Width() && (int)desc.Height == SceneDepthClass::Get_Height();
	target->Release();
	if (!sizeOk) return false;

	D3DVIEWPORT8 vp;
	if (FAILED(dev->GetViewport(&vp))) return false;
	const float w = (float)SceneDepthClass::Get_Width(), h = (float)SceneDepthClass::Get_Height();
	// ndc -> target uv (+ half a texel: the depth is point sampled at the texel centre of this pixel)
	_ScreenMap.Set(0.5f * (float)vp.Width / w, -0.5f * (float)vp.Height / h,
		((float)vp.X + 0.5f * (float)vp.Width + 0.5f) / w, ((float)vp.Y + 0.5f * (float)vp.Height + 0.5f) / h);
	DX8Wrapper::Get_Transform(D3DTS_PROJECTION, _Projection);
	return true;
}

// Fade toward the neutral value of the blend: (rgb fade, rgb neutral, alpha fade, alpha neutral). False = no fade possible.
static bool Fade_For_Blend(const ShaderClass& shader, Vector4& fade)
{
	const ShaderClass::SrcBlendFuncType src = shader.Get_Src_Blend_Func();
	const ShaderClass::DstBlendFuncType dst = shader.Get_Dst_Blend_Func();
	switch (dst) {
	case ShaderClass::DSTBLEND_ONE:
	case ShaderClass::DSTBLEND_ONE_MINUS_SRC_COLOR:
		if (src == ShaderClass::SRCBLEND_ONE || src == ShaderClass::SRCBLEND_SRC_ALPHA) {	// additive / screen
			fade.Set(1.0f, 0.0f, 0.0f, 0.0f);
			return true;
		}
		return false;
	case ShaderClass::DSTBLEND_ONE_MINUS_SRC_ALPHA:
		if (src == ShaderClass::SRCBLEND_SRC_ALPHA) {	// alpha blend
			fade.Set(0.0f, 0.0f, 1.0f, 0.0f);
			return true;
		}
		if (src == ShaderClass::SRCBLEND_ONE) {	// premultiplied alpha
			fade.Set(1.0f, 0.0f, 1.0f, 0.0f);
			return true;
		}
		return false;
	case ShaderClass::DSTBLEND_SRC_COLOR:
		if (src == ShaderClass::SRCBLEND_ZERO) {	// multiplicative: dst * src.rgb, neutral white
			fade.Set(1.0f, 1.0f, 0.0f, 0.0f);
			return true;
		}
		return false;
	case ShaderClass::DSTBLEND_SRC_ALPHA:
		if (src == ShaderClass::SRCBLEND_ZERO) {	// dst * src.a, neutral alpha 1
			fade.Set(0.0f, 0.0f, 1.0f, 1.0f);
			return true;
		}
		return false;
	default:
		return false;	// opaque (writes depth) or unusual blends
	}
}

static Vector4 Color_From_D3D(DWORD c)
{
	return Vector4(((c >> 16) & 0xff) / 255.0f, ((c >> 8) & 0xff) / 255.0f, (c & 0xff) / 255.0f, ((c >> 24) & 0xff) / 255.0f);
}

// GeneralsX @feature dhaap 07/12/2026 ModernLitParticles: per-flush lighting constants (SoftParticleLitPS c20-c35).
void SoftParticlesClass::Set_Lighting(const SoftParticleLightingStruct* lighting)
{
	LitOn = false;
	if (!lighting || !DX8Wrapper::Supports_SM3()) return;
	if (!_LitTuneRead) {
		_LitTuneRead = true;
		if (const char* env = getenv("GX_LITP")) {
			float v[8];
			const int n = sscanf(env, "%f,%f,%f,%f,%f,%f,%f,%f", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &v[6], &v[7]);
			for (int i = 0; i < n; ++i) _LitTune[i] = v[i];
		}
	}
	_Lighting = *lighting;
	const bool hdr = ShaderProgramClass::Is_HDR_Linear();
	_LitShadow = SunShadowMapClass::Is_Active();

	// Same sun / sky balance as the shadowed terrain and meshes (SunStrength), only with an active shadow map.
	Vector3 sun = _Lighting.Sun;
	Vector3 amb = _Lighting.Ambient;
	if (_LitShadow) {
		const Vector3& ss = SunShadowMapClass::Get_Sun_Scale();
		const Vector3& as = SunShadowMapClass::Get_Ambient_Scale();
		sun.Set(sun.X * ss.X, sun.Y * ss.Y, sun.Z * ss.Z);
		amb.Set(amb.X * as.X, amb.Y * as.Y, amb.Z * as.Z);
	}
	if (hdr) {
		sun = Srgb_To_Linear(sun);
		amb = Srgb_To_Linear(amb);
	}
	// Normalisation: the average unshadowed light of the map maps to 1 (authored brightness); darker maps (night) stay
	// darker below the reference (in the encoding of the path).
	const float night_ref = hdr ? Srgb_To_Linear(_LitTune[5]) : _LitTune[5];
	const float avg = Luminance(amb + sun * LIT_SUN_AVERAGE);
	const float inv_norm = 1.0f / std::max(avg, std::max(night_ref, 1e-3f));

	const Matrix3D& m = _Lighting.ViewToWorld;
	_LitViewToWorld.Init(m);
	Vector3 to_sun = _Lighting.ToSun;
	to_sun.Normalize();

	const float cap = _LitTune[6] > 0.0f ? _LitTune[6] : (hdr ? LIT_CAP_HDR : LIT_CAP_GAMMA);
	_LitPS[0].Set(amb.X, amb.Y, amb.Z, _LitTune[0]);
	_LitPS[1].Set(sun.X, sun.Y, sun.Z, _LitTune[1]);
	_LitPS[2].Set(to_sun.X, to_sun.Y, to_sun.Z, inv_norm);
	_LitPS[3].Set(m[0][0], m[0][1], m[0][2], 0.0f);
	_LitPS[4].Set(m[1][0], m[1][1], m[1][2], 0.0f);
	_LitPS[5].Set(m[2][0], m[2][1], m[2][2], 0.0f);
	_LitPS[6].Set(hdr ? 1.0f : 0.0f, _LitShadow ? 1.0f : 0.0f, _LitTune[2], _LitTune[7]);
	const int points = std::clamp(_Lighting.PointCount, 0, (int)SoftParticleLightingStruct::MAX_POINTS);
	_LitPS[7].Set((float)points, _LitTune[3], _LitTune[4], cap);
	for (int i = 0; i < SoftParticleLightingStruct::MAX_POINTS; ++i) {
		Vector4 pos(0.0f, 0.0f, 0.0f, 1.0f);
		Vector4 col(0.0f, 0.0f, 0.0f, 1.0f);
		if (i < points) {
			pos = _Lighting.PointPos[i];
			Vector3 c(_Lighting.PointColor[i].X, _Lighting.PointColor[i].Y, _Lighting.PointColor[i].Z);
			if (hdr) c = FireLight::Linear_Color(c);	// GeneralsX @bugfix dhaap 26/12/2026 less saturated, same strength
			col.Set(c.X, c.Y, c.Z, 1.0f / std::max(pos.W, 1.0f));
		}
		_LitPS[8 + 2 * i] = pos;
		_LitPS[9 + 2 * i] = col;
	}
	LitOn = true;

	static bool _logged = false;
	if (!_logged) {
		_logged = true;
		fprintf(stderr, "[WW3D] Lit particles: sun (%.2f %.2f %.2f) amb (%.2f %.2f %.2f) avg %.3f norm %.2f hdr %d shadow %d\n",
			sun.X, sun.Y, sun.Z, amb.X, amb.Y, amb.Z, avg, inv_norm, hdr ? 1 : 0, _LitShadow ? 1 : 0);
	}
}

static bool Is_Alpha_Blend(const ShaderClass& shader)
{
	return shader.Get_Src_Blend_Func() == ShaderClass::SRCBLEND_SRC_ALPHA &&
		shader.Get_Dst_Blend_Func() == ShaderClass::DSTBLEND_ONE_MINUS_SRC_ALPHA;
}

// GeneralsX @feature dhaap 08/12/2026 ModernUnitReveal (UnitReveal.hlsli: c36-c37, s5)
namespace
{
	enum { REVEAL_PS = 36, REVEAL_SAMPLER = 5 };
	const float REVEAL_STRENGTH = 0.7f;	// share of the particle removed over a unit (dev override GX_UNIT_REVEAL=strength[,tapPx])
	const float REVEAL_TAP_PX = 2.5f;
	IDirect3DTexture8*	_RevealTex = nullptr;
	Vector4			_RevealPS[2];
	bool				_RevealBound = false;
}

void SoftParticlesClass::Set_Unit_Mask(IDirect3DTexture8* gbuffer, unsigned width, unsigned height, float depth_tol, float rel_tol)
{
	static float s_strength = -1.0f, s_tap = REVEAL_TAP_PX;
	if (s_strength < 0.0f) {
		s_strength = REVEAL_STRENGTH;
		if (const char* env = getenv("GX_UNIT_REVEAL")) {
			float v[2] = { REVEAL_STRENGTH, REVEAL_TAP_PX };
			const int n = sscanf(env, "%f,%f", &v[0], &v[1]);
			if (n >= 1) s_strength = std::clamp(v[0], 0.0f, 1.0f);
			if (n >= 2) s_tap = std::clamp(v[1], 0.0f, 16.0f);
		}
	}
	_RevealTex = (gbuffer != nullptr && width > 0 && height > 0 && s_strength > 0.0f) ? gbuffer : nullptr;
	if (_RevealTex) {
		_RevealPS[0].Set(s_strength, depth_tol, rel_tol, 0.0f);
		_RevealPS[1].Set(s_tap / (float)width, s_tap / (float)height, 0.0f, 0.0f);
		static bool _logged = false;
		if (!_logged) {
			_logged = true;
			fprintf(stderr, "[WW3D] Unit reveal active (strength %.2f, taps %.1f px, %ux%u)\n", s_strength, s_tap, width, height);
		}
	} else {
		_RevealPS[0].Set(0.0f, 0.0f, 0.0f, 0.0f);
		_RevealPS[1].Set(0.0f, 0.0f, 0.0f, 0.0f);
	}
}

// GeneralsX @bugfix dhaap 26/12/2026 haze in front of the particles (ParticleAir.hlsli)
namespace
{
	enum { AIR_VS = 49, AIR_VS_COUNT = 9, AIR_PS = 38 };
	Vector4	_Air[AIR_VS_COUNT];
	bool		_AirOn = false;
}

void SoftParticlesClass::Set_Air(const Vector4* air)
{
	_AirOn = air != nullptr;
	for (int i = 0; i < AIR_VS_COUNT; ++i) {
		if (air) _Air[i] = air[i];
		else _Air[i].Set(0.0f, 1.0f, 0.0f, 0.0f);	// no division by zero in the unused formulas
	}
	if (!air) _Air[8].Set(0.0f, 0.0f, 0.0f, 0.0f);
}

bool SoftParticlesClass::Begin(const ShaderClass& shader, const Matrix4x4& world_view, float size, const TextureBaseClass* texture)
{
	if (!Enabled) {
		End();
		return false;
	}
	if (!BatchChecked) {
		BatchChecked = true;
		BatchOk = LastBatchOk = Check_Batch(Program);
	}
	Vector4 fade;
	if (!BatchOk ||
		shader.Get_Secondary_Gradient() != ShaderClass::SECONDARY_GRADIENT_DISABLE ||
		shader.Get_Post_Detail_Color_Func() != ShaderClass::DETAILCOLOR_DISABLE ||
		shader.Get_Post_Detail_Alpha_Func() != ShaderClass::DETAILALPHA_DISABLE ||
		(shader.Get_Primary_Gradient() != ShaderClass::GRADIENT_DISABLE && shader.Get_Primary_Gradient() != ShaderClass::GRADIENT_MODULATE) ||
		!Fade_For_Blend(shader, fade)) {
		End();
		return false;
	}

	// GeneralsX @feature dhaap 07/12/2026 ModernLitParticles: alpha-blended billboards (smoke, dust) use the lit program
	ShaderProgramClass* program = Program;
	if (LitOn && Is_Alpha_Blend(shader)) {
		if (!LitProgram) {
			LitProgram = ShaderProgramClass::Create("SoftParticleLit", W3DShaderBytecode::SoftParticleLitVS, W3DShaderBytecode::SoftParticleLitPS);
		}
		if (LitProgram && !LitProgram->Has_Failed()) program = LitProgram;
		// GeneralsX @feature dhaap 28/12/2026 light vector sprites: the smoke flipbook is lit from its companion texture,
		// by a program of its own (the branch in the common one cost every lit particle)
		if (program == LitProgram && LightVectors && texture != nullptr) {
			if (_LightVecBase == nullptr && texture->Get_Texture_Name().Compare_No_Case(LIGHTVEC_BASE_NAME) == 0) {
				_LightVecBase = texture;
			}
			if (texture == _LightVecBase) {
				if (_LightVecTex == nullptr && WW3DAssetManager::Get_Instance() != nullptr) {
					_LightVecTex = WW3DAssetManager::Get_Instance()->Get_Texture(LIGHTVEC_NAME);
				}
				if (_LightVecTex != nullptr && !_LightVecTex->Is_Initialized()) {
					_LightVecTex->Init();
				}
				if (_LightVecTex != nullptr && _LightVecTex->Is_Initialized() && _LightVecTex->Peek_D3D_Base_Texture() != nullptr && !_LightVecTex->Is_Missing_Texture()) {
					if (!LitVecProgram) {
						LitVecProgram = ShaderProgramClass::Create("SoftParticleLitVec", W3DShaderBytecode::SoftParticleLitVS, W3DShaderBytecode::SoftParticleLitVecPS);
					}
					if (LitVecProgram && !LitVecProgram->Has_Failed()) program = LitVecProgram;
				}
			}
		}
	}
	if (!DX8Wrapper::Set_Program(program)) {
		Bound = false;
		return false;
	}
	// Apply now: the shader's fog state (ShaderClass::Apply) is what the PS has to reproduce, and the program bind may
	// fall back to fixed function.
	DX8Wrapper::Apply_Render_State_Changes();
	if (DX8Wrapper::Get_Program() != program) {
		Bound = false;
		return false;
	}
	Bound = true;

	// Fog as set up by ShaderClass for this blend (FOG_SCALE_FRAGMENT = black, FOG_WHITE = white).
	const bool fog_on = DX8Wrapper::Get_DX8_Render_State(D3DRS_FOGENABLE) != 0;
	const float fog_start = std::bit_cast<float>((unsigned)DX8Wrapper::Get_DX8_Render_State(D3DRS_FOGSTART));
	const float fog_end = std::bit_cast<float>((unsigned)DX8Wrapper::Get_DX8_Render_State(D3DRS_FOGEND));
	const float fog_range = fog_end - fog_start;
	const Vector4 fog_params(fog_start, fog_end, (fabsf(fog_range) > 1e-6f) ? 1.0f / fog_range : 0.0f, fog_on ? 1.0f : 0.0f);
	const float zfar = SceneDepthClass::Get_Far();
	const Vector4 depth_params(1.0f / zfar, DX8Wrapper::Get_DX8_Render_State(D3DRS_RANGEFOGENABLE) ? 1.0f : 0.0f, 0.0f, 0.0f);

	DX8Wrapper::Set_VS_Constants(SOFT_VS_FOG, &fog_params, 1);
	DX8Wrapper::Set_VS_Matrix(SOFT_VS_WORLD_VIEW, world_view);
	DX8Wrapper::Set_VS_Matrix(SOFT_VS_PROJECTION, _Projection);
	DX8Wrapper::Set_VS_Constants(SOFT_VS_DEPTH, &depth_params, 1);

	Vector4 ps[5];
	ps[0] = Color_From_D3D(DX8Wrapper::Get_DX8_Render_State(D3DRS_FOGCOLOR));
	ps[0].W = fog_on ? 1.0f : 0.0f;
	const bool textured = shader.Get_Texturing() == ShaderClass::TEXTURING_ENABLE;
	const bool diffuse = shader.Get_Primary_Gradient() == ShaderClass::GRADIENT_MODULATE;
	// GeneralsX @feature dhaap 26/12/2026 a marked premultiplied billboard is burning gas (heat + density sprite, SoftParticlePS)
	const bool blast = shader.Get_Src_Blend_Func() == ShaderClass::SRCBLEND_ONE && shader.Get_Dst_Blend_Func() == ShaderClass::DSTBLEND_ONE_MINUS_SRC_ALPHA;
	ps[1].Set(textured ? 1.0f : 0.0f, (diffuse || !textured) ? 1.0f : 0.0f, blast ? 1.0f : 0.0f, 0.0f);
	ps[2] = fade;
	ps[3] = _ScreenMap;
	// GeneralsX @feature dhaap 30/11/2026 ModernBloom: additive ONE/ONE particles write their brightness as the emissive mask
	const bool emissive = ShaderClass::Is_Emissive_Capture() && shader.Get_Src_Blend_Func() == ShaderClass::SRCBLEND_ONE &&
		shader.Get_Dst_Blend_Func() == ShaderClass::DSTBLEND_ONE && shader.Get_Alpha_Test() == ShaderClass::ALPHATEST_DISABLE;
	// GeneralsX @bugfix dhaap 03/12/2026 ModernBloom mask floor (SoftParticlePS c19.z), dev override GX_BLOOM_MASKFLOOR
	static float s_maskFloor = -1.0f;
	if (s_maskFloor < 0.0f) {
		const char* env = getenv("GX_BLOOM_MASKFLOOR");
		s_maskFloor = env ? std::clamp((float)atof(env), 0.0f, 0.95f) : SOFT_BLOOM_MASK_FLOOR;
	}
	// GeneralsX @bugfix dhaap 09/12/2026 ModernHDR emissive gain (additive ONE / ONE only, HDR scene only)
	static float s_hdrGain = -1.0f;
	if (s_hdrGain < 0.0f) {
		const char* env = getenv("GX_PARTICLE_HDRGAIN");
		s_hdrGain = env ? std::clamp((float)atof(env), 0.0f, 8.0f) : SOFT_HDR_EMISSIVE_GAIN;
	}
	const bool additive = shader.Get_Src_Blend_Func() == ShaderClass::SRCBLEND_ONE &&
		shader.Get_Dst_Blend_Func() == ShaderClass::DSTBLEND_ONE;
	const float hdr_gain = ((additive || blast) && ShaderProgramClass::Is_HDR_Linear()) ? s_hdrGain : 0.0f;
	static float s_fadeAdd = -1.0f;
	if (s_fadeAdd < 0.0f) {
		const char* env = getenv("GX_SOFT_FADE_ADDITIVE");
		s_fadeAdd = env ? std::clamp((float)atof(env), 0.5f, 50.0f) : SOFT_FADE_DISTANCE_ADDITIVE;
	}
	const bool additive_any = blast || shader.Get_Dst_Blend_Func() == ShaderClass::DSTBLEND_ONE;	// additive / screen
	// a tenth of the billboard width, at most s_fadeAdd: a 10-unit mine glint fades over 1 unit, a fireball over 4
	// GeneralsX @feature dhaap 10/12/2026 ModernJetVapor: a negative size asks for a short fade (a quarter of the size, 0.5..4 units)
	const bool short_fade = size < 0.0f;
	if (short_fade) size = -size;
	const float fade_add = (size > 0.0f) ? std::clamp(0.1f * size, 0.5f, s_fadeAdd) : s_fadeAdd;
	const float fade_dist = short_fade ? std::clamp(0.25f * size, 0.5f, 4.0f) : (additive_any ? fade_add : SOFT_FADE_DISTANCE);
	ps[4].Set(zfar / fade_dist, emissive ? 1.0f : 0.0f, s_maskFloor, hdr_gain);
	DX8Wrapper::Set_PS_Constants(SOFT_PS_FOG_COLOR, &ps[0], 1);
	DX8Wrapper::Set_PS_Constants(SOFT_PS_COMBINE, &ps[1], 4);
	if (program == LitProgram || program == LitVecProgram) {
		DX8Wrapper::Set_VS_Matrix(LIT_VS_VIEW_TO_WORLD, _LitViewToWorld);
		DX8Wrapper::Set_PS_Constants(LIT_PS_BASE, _LitPS, LIT_PS_COUNT);
		if (_LitShadow) {
			SunShadowMapClass::Apply_Receiver();	// c2-c9 + s7
		}
		if (program == LitVecProgram) {	// GeneralsX @feature dhaap 28/12/2026 light vector sprites
			DX8Wrapper::Set_Texture(LIGHTVEC_SAMPLER, _LightVecTex);
			_LightVecBound = true;
			if (!_LightVecTuneRead) {
				_LightVecTuneRead = true;
				if (const char* env = getenv("GX_SMOKELM")) {
					float v[3];
					const int n = sscanf(env, "%f,%f,%f", &v[0], &v[1], &v[2]);
					for (int i = 0; i < n; ++i) _LightVecTune[i] = v[i];
				}
			}
			const Vector4 lv(1.0f, _LightVecTune[0], _LightVecTune[1], _LightVecTune[2]);
			DX8Wrapper::Set_PS_Constants(LIGHTVEC_PS, &lv, 1);
		}
	}

	// Every node (all cached, cheap): the node's Apply_Render_State may have re-applied stage textures in between.
	{
		DX8Wrapper::Set_DX8_Texture(SOFT_SAMPLER_DEPTH, SceneDepthClass::Peek_Texture());
		DX8Wrapper::Set_DX8_Texture_Stage_State(SOFT_SAMPLER_DEPTH, D3DTSS_ADDRESSU, D3DTADDRESS_CLAMP);
		DX8Wrapper::Set_DX8_Texture_Stage_State(SOFT_SAMPLER_DEPTH, D3DTSS_ADDRESSV, D3DTADDRESS_CLAMP);
		DX8Wrapper::Set_DX8_Texture_Stage_State(SOFT_SAMPLER_DEPTH, D3DTSS_MINFILTER, D3DTEXF_POINT);
		DX8Wrapper::Set_DX8_Texture_Stage_State(SOFT_SAMPLER_DEPTH, D3DTSS_MAGFILTER, D3DTEXF_POINT);
		DX8Wrapper::Set_DX8_Texture_Stage_State(SOFT_SAMPLER_DEPTH, D3DTSS_MIPFILTER, D3DTEXF_NONE);
		_DepthBound = true;
	}
	// GeneralsX @bugfix dhaap 26/12/2026 the air's light covers what the particle covers: all of an alpha blend, the alpha of a
	// premultiplied one, nothing of an additive one (that only gets dimmer). Multiplying blends stay as they are.
	{
		const bool premultiplied = shader.Get_Src_Blend_Func() == ShaderClass::SRCBLEND_ONE && shader.Get_Dst_Blend_Func() == ShaderClass::DSTBLEND_ONE_MINUS_SRC_ALPHA;
		const bool multiply = shader.Get_Src_Blend_Func() == ShaderClass::SRCBLEND_ZERO;
		const Vector4 blend(Is_Alpha_Blend(shader) ? 1.0f : 0.0f, premultiplied ? 1.0f : 0.0f, (_AirOn && !multiply) ? 1.0f : 0.0f, 0.0f);
		DX8Wrapper::Set_VS_Constants(AIR_VS, _Air, AIR_VS_COUNT);
		DX8Wrapper::Set_PS_Constants(AIR_PS, &blend, 1);
	}
	// GeneralsX @feature dhaap 08/12/2026 ModernUnitReveal: constants always (c36.x = 0 = off), mask texture when on
	DX8Wrapper::Set_PS_Constants(REVEAL_PS, _RevealPS, 2);
	if (_RevealTex) {
		DX8Wrapper::Set_DX8_Texture(REVEAL_SAMPLER, _RevealTex);
		DX8Wrapper::Set_DX8_Texture_Stage_State(REVEAL_SAMPLER, D3DTSS_ADDRESSU, D3DTADDRESS_CLAMP);
		DX8Wrapper::Set_DX8_Texture_Stage_State(REVEAL_SAMPLER, D3DTSS_ADDRESSV, D3DTADDRESS_CLAMP);
		DX8Wrapper::Set_DX8_Texture_Stage_State(REVEAL_SAMPLER, D3DTSS_MINFILTER, D3DTEXF_POINT);
		DX8Wrapper::Set_DX8_Texture_Stage_State(REVEAL_SAMPLER, D3DTSS_MAGFILTER, D3DTEXF_POINT);
		DX8Wrapper::Set_DX8_Texture_Stage_State(REVEAL_SAMPLER, D3DTSS_MIPFILTER, D3DTEXF_NONE);
		_RevealBound = true;
	}

	static bool _logged = false;
	if (!_logged) {
		_logged = true;
		fprintf(stderr, "[WW3D] Soft particles active (fade %.0f units, depth %dx%d)\n", SOFT_FADE_DISTANCE,
			SceneDepthClass::Get_Width(), SceneDepthClass::Get_Height());
	}
	return true;
}

void SoftParticlesClass::End()
{
	if (Bound) {
		Bound = false;
		if (DX8Wrapper::Get_Program() == Program || (LitProgram && DX8Wrapper::Get_Program() == LitProgram) || (LitVecProgram && DX8Wrapper::Get_Program() == LitVecProgram)) {
			DX8Wrapper::Clear_Program();
		}
	}
	if (_DepthBound) {
		_DepthBound = false;
		if (DX8Wrapper::_Get_D3D_Device8()) {
			DX8Wrapper::Set_DX8_Texture(SOFT_SAMPLER_DEPTH, nullptr);
		}
	}
	if (_RevealBound) {	// GeneralsX @feature dhaap 08/12/2026 ModernUnitReveal
		_RevealBound = false;
		if (DX8Wrapper::_Get_D3D_Device8()) {
			DX8Wrapper::Set_DX8_Texture(REVEAL_SAMPLER, nullptr);
		}
	}
	if (_LightVecBound) {	// GeneralsX @feature dhaap 28/12/2026 light vector sprites
		_LightVecBound = false;
		if (DX8Wrapper::_Get_D3D_Device8()) {
			DX8Wrapper::Set_Texture(LIGHTVEC_SAMPLER, nullptr);
		}
	}
}

void SoftParticlesClass::Shutdown()
{
	Bound = false;
	_DepthBound = false;
	_RevealBound = false;	// GeneralsX @feature dhaap 08/12/2026 ModernUnitReveal
	_RevealTex = nullptr;
	REF_PTR_RELEASE(Program);
	REF_PTR_RELEASE(LitProgram);	// GeneralsX @feature dhaap 07/12/2026 ModernLitParticles
	REF_PTR_RELEASE(LitVecProgram);	// GeneralsX @feature dhaap 28/12/2026
	LitOn = false;
	REF_PTR_RELEASE(_LightVecTex);	// GeneralsX @feature dhaap 28/12/2026 light vector sprites
	_LightVecBase = nullptr;
	_LightVecBound = false;
}
