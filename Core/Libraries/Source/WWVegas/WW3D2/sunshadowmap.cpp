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

// FILE: sunshadowmap.cpp /////////////////////////////////////////////////////
// GeneralsX @feature dhaap 27/11/2026 SM3 sun shadow map (Phase 2d), see sunshadowmap.h.
///////////////////////////////////////////////////////////////////////////////

#include "sunshadowmap.h"
#include "shaderprogram.h"
#include "camera.h"
#include "ww3d.h"	// GeneralsX @feature dhaap 08/12/2026 ModernSunShafts (frame stamp)
#include "d3d9bridge.h"	// GeneralsX @feature dhaap 08/12/2026 ModernCloudShadows (cloud texture on s8)
#include "WWMath/aabox.h"
#include "WWMath/sphere.h"
#include "W3DDevice/GameClient/W3DShaderBytecode.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>

// D3DFMT_R32F is a D3D9 format; the GeneralsX DXVK d3d8 path passes it through to d3d9.
#define GX_D3DFMT_R32F ((D3DFORMAT)114)

namespace
{
	enum
	{
		DEPTH_VS_LIGHT_WVP	= SM3_VS_WORLD_VIEW_PROJ,	// c0-3
		DEPTH_PS_ALPHA_TEST	= SM3_PS_FEATURE_BASE,		// c16
		TREE_VS_SWAY			= 8,								// c8-18 (TreeShadowDepthVS, layout of Trees.nvv)
		TREE_VS_MAX_SWAY		= 11,
		TREE_VS_WIND			= 20,								// c20-22 TreeWind.hlsli	// GeneralsX @feature dhaap 08/12/2026 ModernWind
	};

	// Tuning in shadow map texels / world units (the depth range is converted to [0,1] below).
	const float NORMAL_OFFSET_TEXELS	= 1.5f;	// receiver position pushed along its normal
	const float CONST_BIAS_TEXELS		= 0.75f;	// depth bias, in texel-sized world units
	const float CONST_BIAS_WORLD		= 0.5f;	// plus a fixed amount of world units
	const float SLOPE_BIAS_TEXELS		= 3.0f;	// extra depth bias at grazing sun angles
	const float EDGE_FADE_UV			= 0.04f;	// shadows fade out over this border of the box
	const float RADIUS_QUANTUM			= 32.0f;	// fitted radius is rounded up to this (stable texel size)
	const float DEPTH_MARGIN			= 250.0f;	// world units above the box towards the sun (tall casters)
	// GeneralsX @feature dhaap 11/12/2026 ModernShadowSoftness: effective sun size (tan of the angular radius, widened
	// from the real ~0.0047 so the softening reads at RTS distance) and the widest penumbra filter, in texels.
	const float SOFT_TAN_ANGLE			= 0.08f;
	const float SOFT_MAX_TEXELS		= 10.0f;
	// GeneralsX @feature dhaap 29/11/2026 0.9: most of the direct sun goes, a little warm bounce stays with the
	// (cooler, dimmer) sky light so shadows read as shade, not black. Was 1.0; with the brighter sun below, 0.9
	// still gives a slightly deeper shadow than before (flat ground ~32% of lit vs ~34%).
	const float SHADOW_STRENGTH		= 0.9f;	// share of the sun light removed in full shadow

	// GeneralsX @feature dhaap 29/11/2026 Sun/ambient balance at SunStrength = 1 (scaled linearly by SunStrength,
	// 0 = original lights). Tints are luminance-neutral: warm sun (slightly less blue), cool sky fill.
	const float SUN_GAIN				= 1.2f;
	const float AMBIENT_GAIN		= 0.8f;
	const Vector3 SUN_TINT(1.04f, 1.0f, 0.90f);
	const Vector3 AMBIENT_TINT(0.92f, 0.98f, 1.12f);

	SunShadowMapClass _TheSunShadowMap;

	int Debug_Mode()
	{
		static int mode = -1;
		if (mode < 0) {
			const char* env = getenv("GX_SUNSHADOW_DEBUG");
			mode = env ? atoi(env) : 0;
		}
		return mode;
	}
}

bool						SunShadowMapClass::DepthPass		= false;
bool						SunShadowMapClass::BlendCasters	= false;	// GeneralsX @bugfix dhaap 09/12/2026
bool						SunShadowMapClass::Active			= false;
bool						SunShadowMapClass::Failed			= false;
bool						SunShadowMapClass::HookAdded		= false;
int						SunShadowMapClass::Size				= 0;
IDirect3DTexture8*	SunShadowMapClass::Texture			= nullptr;
IDirect3DSurface8*	SunShadowMapClass::Surface			= nullptr;
IDirect3DSurface8*	SunShadowMapClass::DepthSurface	= nullptr;
IDirect3DSurface8*	SunShadowMapClass::SavedTarget	= nullptr;
IDirect3DSurface8*	SunShadowMapClass::SavedDepth		= nullptr;
D3DVIEWPORT8			SunShadowMapClass::SavedViewport;
DWORD						SunShadowMapClass::SavedStates[4];
ShaderProgramClass*	SunShadowMapClass::DepthProgram	= nullptr;
ShaderProgramClass*	SunShadowMapClass::CutDepthProgram	= nullptr;	// GeneralsX @feature dhaap 27/12/2026 ModernVoxelDestruction
bool						SunShadowMapClass::CutBound		= false;
ShaderProgramClass*	SunShadowMapClass::TreeDepthProgram	= nullptr;
ShaderProgramClass*	SunShadowMapClass::TreeWindDepthProgram = nullptr;	// GeneralsX @feature dhaap 08/12/2026 ModernWind
CameraClass*			SunShadowMapClass::LightCamera	= nullptr;
Matrix4x4				SunShadowMapClass::LightViewProj(true);
bool						SunShadowMapClass::Softness = false;	// GeneralsX @feature dhaap 11/12/2026 ModernShadowSoftness
unsigned int			SunShadowMapClass::FrameStamp = 0;	// GeneralsX @feature dhaap 08/12/2026 ModernSunShafts
Vector4					SunShadowMapClass::ReceiverConsts[8] = {
	Vector4(0.0f, 0.0f, 0.0f, 0.0f), Vector4(0.0f, 0.0f, 0.0f, 0.0f), Vector4(0.0f, 0.0f, 0.0f, 0.0f), Vector4(0.0f, 0.0f, 0.0f, 0.0f),
	Vector4(0.0f, 0.0f, 0.0f, 0.0f), Vector4(0.0f, 0.0f, 0.0f, 0.0f), Vector4(1.0f, 1.0f, 1.0f, 0.0f), Vector4(1.0f, 1.0f, 1.0f, 0.0f) };
Vector4					SunShadowMapClass::CloudConsts[3] = {	// GeneralsX @feature dhaap 08/12/2026 ModernCloudShadows
	Vector4(0.0f, 0.0f, 0.0f, 0.0f), Vector4(0.0f, 0.0f, 0.0f, 0.0f), Vector4(0.0f, 0.0f, 1.0f, 0.0f) };
float						SunShadowMapClass::SunStrength	= -1.0f;
float						SunShadowMapClass::Flash		= 0.0f;	// GeneralsX @feature dhaap 11/12/2026 ModernWeather lightning
float						SunShadowMapClass::Overcast		= 0.0f;	// GeneralsX @feature dhaap 10/12/2026 ModernWeather
Vector3					SunShadowMapClass::SunScale(1.0f, 1.0f, 1.0f);
Vector3					SunShadowMapClass::LightTint(1.0f, 1.0f, 1.0f);
Vector3					SunShadowMapClass::SkyTint(1.0f, 1.0f, 1.0f);
Vector3					SunShadowMapClass::ClearSunScale(1.0f, 1.0f, 1.0f);
Vector3					SunShadowMapClass::ClearAmbientScale(1.0f, 1.0f, 1.0f);
Vector3					SunShadowMapClass::AmbientScale(1.0f, 1.0f, 1.0f);
Vector3					SunShadowMapClass::LightX(1.0f, 0.0f, 0.0f);
Vector3					SunShadowMapClass::LightY(0.0f, 1.0f, 0.0f);
Vector3					SunShadowMapClass::LightZ(0.0f, 0.0f, 1.0f);
float						SunShadowMapClass::CenterX			= 0.0f;
float						SunShadowMapClass::CenterY			= 0.0f;
float						SunShadowMapClass::Radius			= 1.0f;

static const D3DRENDERSTATETYPE _SavedStateTypes[4] =
{
	D3DRS_COLORWRITEENABLE, D3DRS_STENCILENABLE, D3DRS_ZENABLE, D3DRS_FOGENABLE
};

bool SunShadowMapClass::Create_Resources(int size)
{
#if defined(SAGE_USE_WEBGPU)
	(void)size;
	Failed = true;
	return false;
#else
	if (Texture && Size == size) return true;
	if (Failed && Size == size) return false;
	Release_Resources();
	Failed = false;
	Size = size;

	IDirect3DDevice8* dev = DX8Wrapper::_Get_D3D_Device8();
	if (!dev) {
		Failed = true;
		return false;
	}

	HRESULT hr = dev->CreateTexture(size, size, 1, D3DUSAGE_RENDERTARGET, GX_D3DFMT_R32F, D3DPOOL_DEFAULT, &Texture);
	if (SUCCEEDED(hr)) {
		hr = Texture->GetSurfaceLevel(0, &Surface);
	}
	if (SUCCEEDED(hr)) {
		const D3DFORMAT depthFormats[] = { D3DFMT_D24X8, D3DFMT_D24S8, D3DFMT_D16 };
		hr = E_FAIL;
		for (unsigned i = 0; i < sizeof(depthFormats) / sizeof(depthFormats[0]) && FAILED(hr); ++i) {
			hr = dev->CreateDepthStencilSurface(size, size, depthFormats[i], D3DMULTISAMPLE_NONE, &DepthSurface);
		}
	}
	if (FAILED(hr)) {
		fprintf(stderr, "[WW3D] Sun shadow map %dx%d R32F unavailable (hr=0x%08x), keeping stencil shadows\n", size, size, (unsigned)hr);
		Release_Resources();
		Failed = true;
		return false;
	}
	fprintf(stderr, "[WW3D] Sun shadow map %dx%d R32F created\n", size, size);
	return true;
#endif
}

void SunShadowMapClass::Release_Resources()
{
	Unbind();
	if (Surface) { Surface->Release(); Surface = nullptr; }
	if (Texture) { Texture->Release(); Texture = nullptr; }
	if (DepthSurface) { DepthSurface->Release(); DepthSurface = nullptr; }
	Active = false;
}

void SunShadowMapClass::ReleaseResources()
{
	Release_Resources();
	Failed = false;	// retry after the reset
}

void SunShadowMapClass::ReAcquireResources()
{
	// Lazily recreated by the next Begin_Depth_Pass.
}

void SunShadowMapClass::Shutdown()
{
	SceneDepthClass::Shutdown();	// GeneralsX @feature dhaap 30/11/2026 ModernAO depth prepass resources
	Release_Resources();
	REF_PTR_RELEASE(DepthProgram);
	REF_PTR_RELEASE(CutDepthProgram);
	REF_PTR_RELEASE(TreeDepthProgram);
	REF_PTR_RELEASE(TreeWindDepthProgram);	// GeneralsX @feature dhaap 08/12/2026 ModernWind
	REF_PTR_RELEASE(LightCamera);
}

CameraClass& SunShadowMapClass::Peek_Light_Camera()
{
	if (!LightCamera) {
		LightCamera = NEW_REF(CameraClass, ());
	}
	return *LightCamera;
}

void SunShadowMapClass::Unbind()
{
	if (DX8Wrapper::_Get_D3D_Device8()) {
		DX8Wrapper::Set_DX8_Texture(SM3_SAMPLER_SUN_SHADOW, nullptr);
	}
}

// GeneralsX @feature dhaap 08/12/2026 ModernSunShafts: true when this frame's main scene rendered the map (W3DPostProcess
// reads it after the scene, when Active is already false)
bool SunShadowMapClass::Is_Frame_Map()
{
	return Texture != nullptr && !Failed && FrameStamp == WW3D::Get_Frame_Count() + 1;
}

void SunShadowMapClass::Set_Inactive()
{
	if (Active) {
		Active = false;
		Unbind();
	}
}

bool SunShadowMapClass::Cull_Sphere(const SphereClass& sphere)
{
	const float x = Vector3::Dot_Product(sphere.Center, LightX) - CenterX;
	const float y = Vector3::Dot_Product(sphere.Center, LightY) - CenterY;
	const float lim = Radius + sphere.Radius;
	return fabsf(x) > lim || fabsf(y) > lim;
}

ShaderClass SunShadowMapClass::Make_Caster_Shader(const ShaderClass& src)
{
	ShaderClass s = src;
	s.Set_Src_Blend_Func(ShaderClass::SRCBLEND_ONE);
	s.Set_Dst_Blend_Func(ShaderClass::DSTBLEND_ZERO);
	s.Set_Depth_Mask(ShaderClass::DEPTH_WRITE_ENABLE);
	s.Set_Depth_Compare(ShaderClass::PASS_LEQUAL);
	s.Set_Color_Mask(ShaderClass::COLOR_WRITE_ENABLE);
	s.Set_Cull_Mode(ShaderClass::CULL_MODE_DISABLE);
	s.Set_Alpha_Test(ShaderClass::ALPHATEST_DISABLE);	// done in ShadowDepthPS
	s.Set_Fog_Func(ShaderClass::FOG_DISABLE);
	return s;
}

bool SunShadowMapClass::Begin_Depth_Pass(const CameraClass& view, const Vector3& to_sun, const AABoxClass& world_box,
	float max_dist, int size)
{
	Active = false;
	if (Is_Depth_Pass() || !DX8Wrapper::Supports_SM3() || Debug_Mode() < 0) return false;	// GX_SUNSHADOW_DEBUG=-1: A/B off

	// ---- program and resources ----
	if (!DepthProgram) {
		DepthProgram = ShaderProgramClass::Create("ShadowDepth", W3DShaderBytecode::ShadowDepthVS, W3DShaderBytecode::ShadowDepthPS);
	}
	if (!DepthProgram || DepthProgram->Has_Failed() || DepthProgram->Get_PS_Handle() == 0) return false;
	if (!Create_Resources(size)) return false;
	if (!HookAdded) {
		DX8Wrapper::AddCleanupHook(&_TheSunShadowMap);
		HookAdded = true;
	}

	// ---- light basis: camera Z towards the sun, X/Y stable (only depend on the sun direction) ----
	Vector3 lz = to_sun;
	if (lz.Length2() < 1e-8f) return false;
	lz.Normalize();
	const Vector3 helper = (fabsf(lz.Z) < 0.99f) ? Vector3(0.0f, 0.0f, 1.0f) : Vector3(1.0f, 0.0f, 0.0f);
	Vector3 lx;
	Vector3::Cross_Product(helper, lz, &lx);
	lx.Normalize();
	Vector3 ly;
	Vector3::Cross_Product(lz, lx, &ly);

	// ---- ground area seen by the view: frustum corner rays hit the low and high terrain planes ----
	const Matrix3D& camTm = view.Get_Transform();
	const Vector3 eye = camTm.Get_Translation();
	Vector2 vpMin, vpMax;
	view.Get_View_Plane(vpMin, vpMax);
	const float zLow = world_box.Center.Z - world_box.Extent.Z;
	const float zHigh = world_box.Center.Z + world_box.Extent.Z;
	const float boxMinX = world_box.Center.X - world_box.Extent.X, boxMaxX = world_box.Center.X + world_box.Extent.X;
	const float boxMinY = world_box.Center.Y - world_box.Extent.Y, boxMaxY = world_box.Center.Y + world_box.Extent.Y;

	Vector3 pts[8];
	int n = 0;
	for (int c = 0; c < 4; ++c) {
		const Vector3 dirCam((c & 1) ? vpMax.X : vpMin.X, (c & 2) ? vpMax.Y : vpMin.Y, -1.0f);
		Vector3 dir = camTm.Rotate_Vector(dirCam);
		dir.Normalize();
		for (int h = 0; h < 2; ++h) {
			const float z = h ? zHigh : zLow;
			float t = max_dist;
			if (dir.Z < -1e-4f) {
				t = (z - eye.Z) / dir.Z;
				if (t < 0.0f) t = 0.0f;
				if (t > max_dist) t = max_dist;
			}
			Vector3 p = eye + dir * t;
			p.X = WWMath::Clamp(p.X, boxMinX, boxMaxX);
			p.Y = WWMath::Clamp(p.Y, boxMinY, boxMaxY);
			p.Z = WWMath::Clamp(p.Z, zLow, zHigh);
			pts[n++] = p;
		}
	}

	// Bounding sphere (radius barely changes when the camera rotates), radius quantized, centre snapped to texels.
	Vector3 centre(0.0f, 0.0f, 0.0f);
	for (int i = 0; i < n; ++i) centre += pts[i];
	centre /= (float)n;
	float r = 0.0f;
	for (int i = 0; i < n; ++i) r = WWMath::Max(r, (pts[i] - centre).Length());
	r = ceilf((r + 1.0f) / RADIUS_QUANTUM) * RADIUS_QUANTUM;
	const float wpt = 2.0f * r / (float)size;
	const float cx = floorf(Vector3::Dot_Product(centre, lx) / wpt) * wpt;
	const float cy = floorf(Vector3::Dot_Product(centre, ly) / wpt) * wpt;

	// Depth range: the whole box projected on the light direction (casters anywhere on the map).
	float dMin = 1e30f, dMax = -1e30f;
	for (int c = 0; c < 8; ++c) {
		const Vector3 corner(
			world_box.Center.X + ((c & 1) ? world_box.Extent.X : -world_box.Extent.X),
			world_box.Center.Y + ((c & 2) ? world_box.Extent.Y : -world_box.Extent.Y),
			world_box.Center.Z + ((c & 4) ? world_box.Extent.Z : -world_box.Extent.Z));
		const float d = Vector3::Dot_Product(corner, lz);
		dMin = WWMath::Min(dMin, d);
		dMax = WWMath::Max(dMax, d);
	}
	dMax += DEPTH_MARGIN;
	const float range = WWMath::Max(dMax - dMin, 1.0f);

	LightX = lx;
	LightY = ly;
	LightZ = lz;
	CenterX = cx;
	CenterY = cy;
	Radius = r;

	// world -> light clip (Westwood column-vector convention)
	LightViewProj[0].Set(lx.X / r, lx.Y / r, lx.Z / r, -cx / r);
	LightViewProj[1].Set(ly.X / r, ly.Y / r, ly.Z / r, -cy / r);
	LightViewProj[2].Set(-lz.X / range, -lz.Y / range, -lz.Z / range, dMax / range);
	LightViewProj[3].Set(0.0f, 0.0f, 0.0f, 1.0f);

	// Receiver constants (see ShadowCommon.hlsli). D3D9 pixel i covers u = i/N: + half a texel to its centre.
	const float N = (float)size;
	const float half = 0.5f + 0.5f / N;
	ReceiverConsts[0].Set(1.0f / N, (CONST_BIAS_TEXELS * wpt + CONST_BIAS_WORLD) / range, SLOPE_BIAS_TEXELS * wpt / range, SHADOW_STRENGTH);
	ReceiverConsts[1].Set(lz.X, lz.Y, lz.Z, NORMAL_OFFSET_TEXELS * wpt);
	ReceiverConsts[2] = LightViewProj[0] * 0.5f;
	ReceiverConsts[2].W += half;
	ReceiverConsts[3] = LightViewProj[1] * -0.5f;
	ReceiverConsts[3].W += half;
	ReceiverConsts[4] = LightViewProj[2];
	ReceiverConsts[5].Set(1.0f / EDGE_FADE_UV, N, Debug_Mode() > 0 ? 0.6f : 0.0f, 0.0f);
	// GeneralsX @feature dhaap 11/12/2026 ModernShadowSoftness: PCSS receiver constants (ShadowCommon.hlsli SunShadowSoft).
	// c7.w = per-frame noise offset (TAA resolves the rotated kernel), c8.w = filter radius in texels per unit of
	// normalized blocker-receiver depth (range * tan(light angle) / texel size), c9.w = max radius in texels (0 = off).
	if (Softness)
	{
		float tanA = SOFT_TAN_ANGLE, maxR = SOFT_MAX_TEXELS;
		if (const char* env = getenv("GX_SHADOWSOFT")) sscanf(env, "%f,%f", &tanA, &maxR);
		ReceiverConsts[5].W = (float)(WW3D::Get_Frame_Count() & 15) * 5.588238f;
		ReceiverConsts[6].W = range * tanA / wpt;
		ReceiverConsts[7].W = maxR;
	}
	else
	{
		ReceiverConsts[6].W = 0.0f;
		ReceiverConsts[7].W = 0.0f;
	}

	// Light camera for the caster render info (aligned meshes, renderer camera); frustum culling of the
	// depth pass is done with Cull_Sphere since CameraClass frustums are perspective only.
	CameraClass& cam = Peek_Light_Camera();
	Matrix3D lightTm(true);
	const Vector3 pos = lx * cx + ly * cy + lz * dMax;
	lightTm[0].Set(lx.X, ly.X, lz.X, pos.X);
	lightTm[1].Set(lx.Y, ly.Y, lz.Y, pos.Y);
	lightTm[2].Set(lx.Z, ly.Z, lz.Z, pos.Z);
	cam.Set_Transform(lightTm);
	cam.Set_Projection_Type(CameraClass::ORTHO);
	cam.Set_View_Plane(Vector2(-r, -r), Vector2(r, r));
	cam.Set_Clip_Planes(1.0f, range + 1.0f);

	// ---- switch to the shadow target ----
	IDirect3DDevice8* dev = DX8Wrapper::_Get_D3D_Device8();
	Unbind();
	DX8Wrapper::Clear_Program();
	if (FAILED(dev->GetRenderTarget(&SavedTarget))) SavedTarget = nullptr;
	if (FAILED(dev->GetDepthStencilSurface(&SavedDepth))) SavedDepth = nullptr;
	dev->GetViewport(&SavedViewport);
	if (!SavedTarget || FAILED(dev->SetRenderTarget(Surface, DepthSurface))) {
		if (SavedTarget) { SavedTarget->Release(); SavedTarget = nullptr; }
		if (SavedDepth) { SavedDepth->Release(); SavedDepth = nullptr; }
		return false;
	}
	D3DVIEWPORT8 vp = { 0, 0, (DWORD)size, (DWORD)size, 0.0f, 1.0f };
	dev->SetViewport(&vp);

	for (int i = 0; i < 4; ++i) {
		DWORD v = 0;
		dev->GetRenderState(_SavedStateTypes[i], &v);
		SavedStates[i] = v;
	}
	DX8Wrapper::Set_DX8_Render_State(D3DRS_COLORWRITEENABLE, D3DCOLORWRITEENABLE_RED);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_STENCILENABLE, FALSE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_ZENABLE, TRUE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_FOGENABLE, FALSE);

	dev->Clear(0, nullptr, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER, 0xFFFFFFFF, 1.0f, 0);
	DepthPass = true;
	return true;
}


// GeneralsX @feature dhaap 27/12/2026 ModernVoxelDestruction: the carve atlas and its constants for the cut depth programs
// (ShadowDepthCutVS c5-7 = world -> grid rows times the caster's world matrix, ShadowDepthCutPS c17 / c18, s6)
static void Depth_Apply_Voxel_Cut(const Matrix4x4& world, void* voxel_tex, const float* p)
{
	Vector4 rows[3];
	for (int r = 0; r < 3; ++r) {
		const float* q = p + r * 4;
		rows[r].Set(
			q[0] * world[0][0] + q[1] * world[1][0] + q[2] * world[2][0] + q[3] * world[3][0],
			q[0] * world[0][1] + q[1] * world[1][1] + q[2] * world[2][1] + q[3] * world[3][1],
			q[0] * world[0][2] + q[1] * world[1][2] + q[2] * world[2][2] + q[3] * world[3][2],
			q[0] * world[0][3] + q[1] * world[1][3] + q[2] * world[2][3] + q[3] * world[3][3]);
	}
	DX8Wrapper::Set_VS_Constants(5, rows, 3);
	const Vector4 c[2] = { Vector4(p[12], p[13], p[14], 0.0f), Vector4(p[16], p[17], 0.0f, 0.0f) };
	DX8Wrapper::Set_PS_Constants(SM3_PS_FEATURE_BASE + 1, c, 2);
	DX8Wrapper::Set_DX8_Texture(6, (IDirect3DBaseTexture8*)voxel_tex);
	DX8Wrapper::Set_DX8_Texture_Stage_State(6, D3DTSS_ADDRESSU, D3DTADDRESS_CLAMP);
	DX8Wrapper::Set_DX8_Texture_Stage_State(6, D3DTSS_ADDRESSV, D3DTADDRESS_CLAMP);
	DX8Wrapper::Set_DX8_Texture_Stage_State(6, D3DTSS_MINFILTER, D3DTEXF_LINEAR);
	DX8Wrapper::Set_DX8_Texture_Stage_State(6, D3DTSS_MAGFILTER, D3DTEXF_LINEAR);
	DX8Wrapper::Set_DX8_Texture_Stage_State(6, D3DTSS_MIPFILTER, D3DTEXF_NONE);
}

bool SunShadowMapClass::Begin_Caster(const Matrix4x4& world, bool alpha_test, float alpha_ref, void* voxel_tex, const float* voxel_params)
{
	// GeneralsX @feature dhaap 30/11/2026 ModernAO camera depth prepass uses the same caster hooks
	if (SceneDepthClass::Is_Depth_Pass()) return SceneDepthClass::Begin_Caster(world, alpha_test, alpha_ref, voxel_tex, voxel_params);
	if (!DepthPass) return false;
	// GeneralsX @feature dhaap 27/12/2026 ModernVoxelDestruction: carved buildings cast the shadow of what is left of them
	bool cut = false;
	if (voxel_tex != nullptr && voxel_params != nullptr) {
		if (!CutDepthProgram) {
			CutDepthProgram = ShaderProgramClass::Create("ShadowDepthCut", W3DShaderBytecode::ShadowDepthCutVS, W3DShaderBytecode::ShadowDepthCutPS);
		}
		cut = CutDepthProgram && !CutDepthProgram->Has_Failed() && DX8Wrapper::Set_Program(CutDepthProgram);
		if (cut) {
			Depth_Apply_Voxel_Cut(world, voxel_tex, voxel_params);
			CutBound = true;
		}
	}
	if (!cut && !DX8Wrapper::Set_Program(DepthProgram)) return false;
	const Matrix4x4 wvp = LightViewProj * world;
	DX8Wrapper::Set_VS_Matrix(DEPTH_VS_LIGHT_WVP, wvp);
	const Vector4 at(alpha_test ? 1.0f : 0.0f, alpha_ref, 0.0f, 0.0f);
	DX8Wrapper::Set_PS_Constants(DEPTH_PS_ALPHA_TEST, &at, 1);
	return true;
}

bool SunShadowMapClass::Begin_Tree_Caster(const Vector4* sway, int count, float alpha_ref, const Vector4* wind)
{
	// GeneralsX @feature dhaap 30/11/2026 ModernAO camera depth prepass uses the same caster hooks
	if (SceneDepthClass::Is_Depth_Pass()) return SceneDepthClass::Begin_Tree_Caster(sway, count, alpha_ref, wind);
	if (!DepthPass) return false;
	if (!TreeDepthProgram) {
		TreeDepthProgram = ShaderProgramClass::Create("TreeShadowDepth", W3DShaderBytecode::TreeShadowDepthVS, W3DShaderBytecode::ShadowDepthPS);
	}
	// GeneralsX @feature dhaap 08/12/2026 ModernWind: the wind program when asked for (falls back to the classic sway program)
	bool windOn = false;
	if (wind != nullptr) {
		if (!TreeWindDepthProgram) {
			TreeWindDepthProgram = ShaderProgramClass::Create("TreeShadowWindDepth", W3DShaderBytecode::TreeWindShadowDepthVS, W3DShaderBytecode::ShadowDepthPS);
		}
		windOn = DX8Wrapper::Set_Program(TreeWindDepthProgram);
	}
	if (!windOn && !DX8Wrapper::Set_Program(TreeDepthProgram)) return false;
	if (windOn) DX8Wrapper::Set_VS_Constants(TREE_VS_WIND, wind, 3);

	DX8Wrapper::Set_VS_Matrix(DEPTH_VS_LIGHT_WVP, LightViewProj);
	Vector4 waves[TREE_VS_MAX_SWAY];
	for (int i = 0; i < TREE_VS_MAX_SWAY; ++i) {
		waves[i] = (i < count) ? sway[i] : Vector4(0.0f, 0.0f, 0.0f, 0.0f);
	}
	DX8Wrapper::Set_VS_Constants(TREE_VS_SWAY, waves, TREE_VS_MAX_SWAY);
	const Vector4 at(1.0f, alpha_ref, 0.0f, 0.0f);
	DX8Wrapper::Set_PS_Constants(DEPTH_PS_ALPHA_TEST, &at, 1);
	return true;
}

void SunShadowMapClass::End_Depth_Pass()
{
	if (!DepthPass) return;
	DepthPass = false;
	DX8Wrapper::Clear_Program();
	if (CutBound) {	// GeneralsX @feature dhaap 27/12/2026 ModernVoxelDestruction
		DX8Wrapper::Set_DX8_Texture(6, nullptr);
		CutBound = false;
	}

	for (int i = 0; i < 4; ++i) {
		DX8Wrapper::Set_DX8_Render_State(_SavedStateTypes[i], SavedStates[i]);
	}
	// GeneralsX @bugfix dhaap 27/11/2026 ShaderClass still caches the caster shader (fog off, no culling) while
	// D3DRS_FOGENABLE was just restored behind its back: force the next Set_Shader to apply every state.
	ShaderClass::Invalidate();

	IDirect3DDevice8* dev = DX8Wrapper::_Get_D3D_Device8();
	dev->SetRenderTarget(SavedTarget, SavedDepth);
	dev->SetViewport(&SavedViewport);
	if (SavedTarget) { SavedTarget->Release(); SavedTarget = nullptr; }
	if (SavedDepth) { SavedDepth->Release(); SavedDepth = nullptr; }

	Active = true;
	FrameStamp = WW3D::Get_Frame_Count() + 1;	// GeneralsX @feature dhaap 08/12/2026 ModernSunShafts
	static bool _logged = false;
	if (!_logged) {
		_logged = true;
		fprintf(stderr, "[WW3D] Sun shadow map active (radius %.0f, %d texels)\n", Radius, Size);
	}
}

void SunShadowMapClass::Debug_Blit()
{
	if (Debug_Mode() < 2 || !Active || !Texture) return;
	IDirect3DDevice8* dev = DX8Wrapper::_Get_D3D_Device8();
	DX8Wrapper::Clear_Program();
	struct BlitVertex { float x, y, z, rhw, u, v; };
	const float s = 384.0f;
	const BlitVertex quad[4] = {
		{ -0.5f, -0.5f, 0.0f, 1.0f, 0.0f, 0.0f }, { s - 0.5f, -0.5f, 0.0f, 1.0f, 1.0f, 0.0f },
		{ -0.5f, s - 0.5f, 0.0f, 1.0f, 0.0f, 1.0f }, { s - 0.5f, s - 0.5f, 0.0f, 1.0f, 1.0f, 1.0f } };
	DX8Wrapper::Set_DX8_Texture(0, Texture);
	DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
	DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
	DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_ALPHAOP, D3DTOP_DISABLE);
	DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_MINFILTER, D3DTEXF_POINT);
	DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_MAGFILTER, D3DTEXF_POINT);
	DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_MIPFILTER, D3DTEXF_NONE);
	DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_COLOROP, D3DTOP_DISABLE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_ZENABLE, FALSE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_ALPHABLENDENABLE, FALSE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_ALPHATESTENABLE, FALSE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_STENCILENABLE, FALSE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_FOGENABLE, FALSE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_LIGHTING, FALSE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_CULLMODE, D3DCULL_NONE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_COLORWRITEENABLE, 0xF);
	DX8Wrapper::Set_Vertex_Shader(D3DFVF_XYZRHW | D3DFVF_TEX1);
	DX8Wrapper::Set_Pixel_Shader(0);
	dev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, quad, sizeof(BlitVertex));
	DX8Wrapper::Set_DX8_Texture(0, nullptr);
	DX8Wrapper::Invalidate_Cached_Render_States();
	ShaderClass::Invalidate();
}

// GeneralsX @feature dhaap 29/11/2026 SunStrength -> sun/ambient multipliers (PS c8/c9 and MeshLit lights)
void SunShadowMapClass::Set_Sun_Strength(float strength)
{
	strength = WWMath::Clamp(strength, 0.0f, 2.0f);
	if (strength == SunStrength) return;
	SunStrength = strength;
	Update_Sun_Scales();
}

// GeneralsX @feature dhaap 10/12/2026 ModernWeather: under a rain overcast the sun is mostly blocked (direct light down to 35 %, neutral instead of warm)
// and the bright cloud deck lights everything from above (sky fill up to x1.85), so shadows fade out.
void SunShadowMapClass::Set_Overcast(float overcast)
{
	overcast = WWMath::Clamp(overcast, 0.0f, 1.0f);
	if (fabsf(overcast - Overcast) < 0.002f && !(overcast == 0.0f && Overcast != 0.0f)) return;
	Overcast = overcast;
	if (SunStrength >= 0.0f)
		Update_Sun_Scales();
}

// GeneralsX @feature dhaap 11/12/2026 ModernWeather (lightning): a stroke lights the whole cloud deck, so the flash is
// diffuse sky light from above (ambient / sky fill), cool white, up to x(1 + FLASH_GAIN) at a near stroke.
void SunShadowMapClass::Set_Flash(float flash)
{
	flash = WWMath::Clamp(flash, 0.0f, 1.0f);
	if (fabsf(flash - Flash) < 0.002f && !(flash == 0.0f && Flash != 0.0f)) return;
	Flash = flash;
	if (SunStrength >= 0.0f)
		Update_Sun_Scales();
}

void SunShadowMapClass::Set_Light_Tint(const Vector3 &sun, const Vector3 &sky)
{
	if ((sun - LightTint).Length2() + (sky - SkyTint).Length2() < 1e-8f) return;
	LightTint = sun;
	SkyTint = sky;
	if (SunStrength >= 0.0f)
		Update_Sun_Scales();
}

void SunShadowMapClass::Update_Sun_Scales()
{
	const float strength = SunStrength;
	SunScale.Set(
		WWMath::Max(0.0f, 1.0f + strength * (SUN_GAIN * SUN_TINT.X - 1.0f)),
		WWMath::Max(0.0f, 1.0f + strength * (SUN_GAIN * SUN_TINT.Y - 1.0f)),
		WWMath::Max(0.0f, 1.0f + strength * (SUN_GAIN * SUN_TINT.Z - 1.0f)));
	AmbientScale.Set(
		WWMath::Max(0.0f, 1.0f + strength * (AMBIENT_GAIN * AMBIENT_TINT.X - 1.0f)),
		WWMath::Max(0.0f, 1.0f + strength * (AMBIENT_GAIN * AMBIENT_TINT.Y - 1.0f)),
		WWMath::Max(0.0f, 1.0f + strength * (AMBIENT_GAIN * AMBIENT_TINT.Z - 1.0f)));
	ClearSunScale = SunScale;
	ClearAmbientScale = AmbientScale;
	if (Overcast > 0.0f)
	{
		const float lum = (SunScale.X + SunScale.Y + SunScale.Z) * (1.0f / 3.0f);
		const float sunK = 1.0f - 0.65f * Overcast;
		SunScale.Set((SunScale.X + (lum - SunScale.X) * Overcast) * sunK, (SunScale.Y + (lum - SunScale.Y) * Overcast) * sunK,
			(SunScale.Z + (lum - SunScale.Z) * Overcast) * sunK);
		AmbientScale *= 1.0f + 0.85f * Overcast;
	}
	if (Flash > 0.0f)
	{
		// mostly through the direct light (keeps shadow contrast, review: an ambient-only flash read as a milky veil),
		// a smaller lift of the sky fill
		const float SUN_FLASH = 2.9f, AMB_FLASH = 0.9f;
		SunScale.Set(SunScale.X * (1.0f + SUN_FLASH * 0.80f * Flash), SunScale.Y * (1.0f + SUN_FLASH * 0.90f * Flash),
			SunScale.Z * (1.0f + SUN_FLASH * Flash));
		AmbientScale.Set(AmbientScale.X * (1.0f + AMB_FLASH * 0.92f * Flash), AmbientScale.Y * (1.0f + AMB_FLASH * 0.95f * Flash),
			AmbientScale.Z * (1.0f + AMB_FLASH * Flash));
	}
	SunScale.Set(SunScale.X * LightTint.X, SunScale.Y * LightTint.Y, SunScale.Z * LightTint.Z);
	AmbientScale.Set(AmbientScale.X * SkyTint.X, AmbientScale.Y * SkyTint.Y, AmbientScale.Z * SkyTint.Z);
	ReceiverConsts[6].Set(SunScale.X, SunScale.Y, SunScale.Z, ReceiverConsts[6].W);	// .w: ModernShadowSoftness
	ReceiverConsts[7].Set(AmbientScale.X, AmbientScale.Y, AmbientScale.Z, ReceiverConsts[7].W);
}

void SunShadowMapClass::Set_Cloud_Shadow(const Vector4 c[3])
{
	CloudConsts[0] = c[0];
	CloudConsts[1] = c[1];
	CloudConsts[2] = c[2];
	if (!GXBridge::Has_Cloud_Texture()) CloudConsts[0].W = 0.0f;
}

void SunShadowMapClass::Clear_Cloud_Shadow()
{
	CloudConsts[0].Set(0.0f, 0.0f, 0.0f, 0.0f);
	GXBridge::Unbind_Cloud_Texture();
}

void SunShadowMapClass::Apply_Cloud_Shadow()
{
	if (!DX8Wrapper::_Get_D3D_Device8()) return;
	DX8Wrapper::Set_PS_Constants(SM3_PS_CLOUD_SHADOW, CloudConsts, 3);
	if (CloudConsts[0].W > 0.0f)
		GXBridge::Bind_Cloud_Texture(SM3_SAMPLER_CLOUD_SHADOW);
}

void SunShadowMapClass::Apply_Receiver()
{
	if (!Active || !Texture) return;
	DX8Wrapper::Set_PS_Constants(SM3_PS_SHADOW_PARAMS, ReceiverConsts, 8);	// GeneralsX @feature dhaap 29/11/2026 + c8/c9 balance
	Apply_Cloud_Shadow();	// GeneralsX @feature dhaap 08/12/2026 ModernCloudShadows: part of the sun visibility (ShadowCommon.hlsli SunShadow)
	DX8Wrapper::Set_DX8_Texture(SM3_SAMPLER_SUN_SHADOW, Texture);
	DX8Wrapper::Set_DX8_Texture_Stage_State(SM3_SAMPLER_SUN_SHADOW, D3DTSS_ADDRESSU, D3DTADDRESS_CLAMP);
	DX8Wrapper::Set_DX8_Texture_Stage_State(SM3_SAMPLER_SUN_SHADOW, D3DTSS_ADDRESSV, D3DTADDRESS_CLAMP);
	DX8Wrapper::Set_DX8_Texture_Stage_State(SM3_SAMPLER_SUN_SHADOW, D3DTSS_MINFILTER, D3DTEXF_POINT);
	DX8Wrapper::Set_DX8_Texture_Stage_State(SM3_SAMPLER_SUN_SHADOW, D3DTSS_MAGFILTER, D3DTEXF_POINT);
	DX8Wrapper::Set_DX8_Texture_Stage_State(SM3_SAMPLER_SUN_SHADOW, D3DTSS_MIPFILTER, D3DTEXF_NONE);
}
