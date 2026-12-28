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

// FILE: scenedepth.cpp ///////////////////////////////////////////////////////
// GeneralsX @feature dhaap 30/11/2026 Camera depth prepass for ModernAO, see scenedepth.h.
///////////////////////////////////////////////////////////////////////////////

#include "scenedepth.h"
#include "shaderprogram.h"
#include "camera.h"
#include "shader.h"
#include "softparticles.h"	// GeneralsX @feature dhaap 30/11/2026 ModernSoftParticles
#include "W3DDevice/GameClient/W3DShaderBytecode.h"
#include <cstdio>

// D3DFMT_R32F is a D3D9 format; the GeneralsX DXVK d3d8 path passes it through to d3d9.
#define GX_D3DFMT_R32F ((D3DFORMAT)114)

namespace
{
	enum
	{
		DEPTH_VS_WVP			= SM3_VS_WORLD_VIEW_PROJ,	// c0-3
		DEPTH_VS_DEPTH_ROW	= 4,								// c4 world -> linear depth / zfar
		DEPTH_PS_ALPHA_TEST	= SM3_PS_FEATURE_BASE,		// c16 (ShadowDepthPS)
		TREE_VS_SWAY			= 8,								// c8-18 (layout of Trees.nvv)
		TREE_VS_MAX_SWAY		= 11,
		TREE_VS_WIND			= 20,								// c20-22 TreeWind.hlsli	// GeneralsX @feature dhaap 08/12/2026 ModernWind
	};

	SceneDepthClass _TheSceneDepth;
}

bool						SceneDepthClass::DepthPass		= false;
bool						SceneDepthClass::Valid			= false;
bool						SceneDepthClass::Failed			= false;
bool						SceneDepthClass::HookAdded		= false;
int						SceneDepthClass::Width			= 0;
int						SceneDepthClass::Height			= 0;
IDirect3DTexture8*	SceneDepthClass::Texture		= nullptr;
IDirect3DSurface8*	SceneDepthClass::Surface		= nullptr;
IDirect3DSurface8*	SceneDepthClass::DepthSurface	= nullptr;
IDirect3DSurface8*	SceneDepthClass::SavedTarget	= nullptr;
IDirect3DSurface8*	SceneDepthClass::SavedDepth	= nullptr;
D3DVIEWPORT8			SceneDepthClass::SavedViewport;
DWORD						SceneDepthClass::SavedStates[4];
ShaderProgramClass*	SceneDepthClass::DepthProgram	= nullptr;
ShaderProgramClass*	SceneDepthClass::CutDepthProgram	= nullptr;	// GeneralsX @feature dhaap 27/12/2026 ModernVoxelDestruction
bool						SceneDepthClass::CutBound		= false;
ShaderProgramClass*	SceneDepthClass::TreeDepthProgram = nullptr;
ShaderProgramClass*	SceneDepthClass::TreeWindDepthProgram = nullptr;	// GeneralsX @feature dhaap 08/12/2026 ModernWind
Matrix4x4				SceneDepthClass::ViewProj(true);
Vector4					SceneDepthClass::DepthRow(0.0f, 0.0f, 0.0f, 0.0f);
Vector4					SceneDepthClass::Reconstruct(1.0f, 0.0f, 1.0f, 0.0f);
float						SceneDepthClass::ZFar			= 1.0f;
Matrix3D					SceneDepthClass::CameraTransform(true);	// GeneralsX @feature dhaap 30/11/2026

static const D3DRENDERSTATETYPE _SavedStateTypes[4] =
{
	D3DRS_COLORWRITEENABLE, D3DRS_STENCILENABLE, D3DRS_ZENABLE, D3DRS_FOGENABLE
};

bool SceneDepthClass::Create_Resources(int width, int height)
{
#if defined(SAGE_USE_WEBGPU)
	(void)width; (void)height;
	Failed = true;
	return false;
#else
	if (Texture && Width == width && Height == height) return true;
	if (Failed && Width == width && Height == height) return false;
	Release_Resources();
	Failed = false;
	Width = width;
	Height = height;

	IDirect3DDevice8* dev = DX8Wrapper::_Get_D3D_Device8();
	if (!dev) {
		Failed = true;
		return false;
	}

	HRESULT hr = dev->CreateTexture(width, height, 1, D3DUSAGE_RENDERTARGET, GX_D3DFMT_R32F, D3DPOOL_DEFAULT, &Texture);
	if (SUCCEEDED(hr)) {
		hr = Texture->GetSurfaceLevel(0, &Surface);
	}
	if (SUCCEEDED(hr)) {
		const D3DFORMAT depthFormats[] = { D3DFMT_D24X8, D3DFMT_D24S8, D3DFMT_D16 };
		hr = E_FAIL;
		for (unsigned i = 0; i < sizeof(depthFormats) / sizeof(depthFormats[0]) && FAILED(hr); ++i) {
			hr = dev->CreateDepthStencilSurface(width, height, depthFormats[i], D3DMULTISAMPLE_NONE, &DepthSurface);
		}
	}
	if (FAILED(hr)) {
		fprintf(stderr, "[WW3D] Scene depth %dx%d R32F unavailable (hr=0x%08x), ModernAO off\n", width, height, (unsigned)hr);
		Release_Resources();
		Failed = true;
		return false;
	}
	fprintf(stderr, "[WW3D] Scene depth %dx%d R32F created\n", width, height);
	return true;
#endif
}

void SceneDepthClass::Release_Resources()
{
	if (Surface) { Surface->Release(); Surface = nullptr; }
	if (Texture) { Texture->Release(); Texture = nullptr; }
	if (DepthSurface) { DepthSurface->Release(); DepthSurface = nullptr; }
	Valid = false;
}

void SceneDepthClass::ReleaseResources()
{
	Release_Resources();
	Failed = false;	// retry after the reset
}

void SceneDepthClass::ReAcquireResources()
{
	// Lazily recreated by the next Begin_Depth_Pass.
}

void SceneDepthClass::Shutdown()
{
	Release_Resources();
	REF_PTR_RELEASE(DepthProgram);
	REF_PTR_RELEASE(CutDepthProgram);
	REF_PTR_RELEASE(TreeDepthProgram);
	REF_PTR_RELEASE(TreeWindDepthProgram);	// GeneralsX @feature dhaap 08/12/2026 ModernWind
	SoftParticlesClass::Shutdown();	// GeneralsX @feature dhaap 30/11/2026 ModernSoftParticles reads this depth
}

bool SceneDepthClass::Begin_Depth_Pass(CameraClass& camera)
{
	Valid = false;
	if (DepthPass || !DX8Wrapper::Supports_SM3()) return false;

	if (!DepthProgram) {
		DepthProgram = ShaderProgramClass::Create("CameraDepth", W3DShaderBytecode::CameraDepthVS, W3DShaderBytecode::ShadowDepthPS);
	}
	if (!DepthProgram || DepthProgram->Has_Failed() || DepthProgram->Get_PS_Handle() == 0) return false;

	IDirect3DDevice8* dev = DX8Wrapper::_Get_D3D_Device8();
	if (!dev) return false;
	if (FAILED(dev->GetRenderTarget(&SavedTarget))) SavedTarget = nullptr;
	if (!SavedTarget) return false;
	D3DSURFACE_DESC desc;
	if (FAILED(SavedTarget->GetDesc(&desc)) || !Create_Resources((int)desc.Width, (int)desc.Height)) {
		SavedTarget->Release();
		SavedTarget = nullptr;
		return false;
	}
	if (!HookAdded) {
		DX8Wrapper::AddCleanupHook(&_TheSceneDepth);
		HookAdded = true;
	}

	DX8Wrapper::Clear_Program();
	if (FAILED(dev->GetDepthStencilSurface(&SavedDepth))) SavedDepth = nullptr;
	dev->GetViewport(&SavedViewport);
	if (FAILED(dev->SetRenderTarget(Surface, DepthSurface))) {
		SavedTarget->Release(); SavedTarget = nullptr;
		if (SavedDepth) { SavedDepth->Release(); SavedDepth = nullptr; }
		return false;
	}
	D3DVIEWPORT8 full = { 0, 0, (DWORD)Width, (DWORD)Height, 0.0f, 1.0f };
	dev->SetViewport(&full);
	dev->Clear(0, nullptr, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER, 0xFFFFFFFF, 1.0f, 0);	// 1.0 = nothing (far)

	// Camera viewport, view and projection (the same as the scene render; Apply recomputes them).
	camera.Apply();
	D3DVIEWPORT8 vp;
	dev->GetViewport(&vp);
	Matrix4x4 view, proj;
	DX8Wrapper::Get_Transform(D3DTS_VIEW, view);
	DX8Wrapper::Get_Transform(D3DTS_PROJECTION, proj);
	ViewProj = proj * view;

	float znear, zfar;
	camera.Get_Clip_Planes(znear, zfar);
	CameraTransform = camera.Get_Transform();	// GeneralsX @feature dhaap 30/11/2026 ModernAtmosphere
	ZFar = WWMath::Max(zfar, 1.0f);
	DepthRow = view[2] * (-1.0f / ZFar);

	// target uv -> view plane (x/-z, y/-z), see scenedepth.h
	Vector2 vpMin, vpMax;
	camera.Get_View_Plane(vpMin, vpMax);
	const float vw = WWMath::Max((float)vp.Width, 1.0f), vh = WWMath::Max((float)vp.Height, 1.0f);
	const float sx = (vpMax.X - vpMin.X) / vw, sy = (vpMax.Y - vpMin.Y) / vh;
	Reconstruct.Set((float)Width * sx, vpMin.X - (float)vp.X * sx, -(float)Height * sy, vpMax.Y + (float)vp.Y * sy);

	for (int i = 0; i < 4; ++i) {
		DWORD v = 0;
		dev->GetRenderState(_SavedStateTypes[i], &v);
		SavedStates[i] = v;
	}
	DX8Wrapper::Set_DX8_Render_State(D3DRS_COLORWRITEENABLE, D3DCOLORWRITEENABLE_RED);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_STENCILENABLE, FALSE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_ZENABLE, TRUE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_FOGENABLE, FALSE);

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

bool SceneDepthClass::Begin_Caster(const Matrix4x4& world, bool alpha_test, float alpha_ref, void* voxel_tex, const float* voxel_params)
{
	if (!DepthPass) return false;
	// GeneralsX @feature dhaap 27/12/2026 ModernVoxelDestruction: the prepass depth of a carved building has the opening too
	bool cut = false;
	if (voxel_tex != nullptr && voxel_params != nullptr) {
		if (!CutDepthProgram) {
			CutDepthProgram = ShaderProgramClass::Create("CameraDepthCut", W3DShaderBytecode::CameraDepthCutVS, W3DShaderBytecode::ShadowDepthCutPS);
		}
		cut = CutDepthProgram && !CutDepthProgram->Has_Failed() && DX8Wrapper::Set_Program(CutDepthProgram);
		if (cut) {
			Depth_Apply_Voxel_Cut(world, voxel_tex, voxel_params);
			CutBound = true;
		}
	}
	if (!cut && !DX8Wrapper::Set_Program(DepthProgram)) return false;
	DX8Wrapper::Set_VS_Matrix(DEPTH_VS_WVP, ViewProj * world);
	const Vector4 row(
		DepthRow.X * world[0][0] + DepthRow.Y * world[1][0] + DepthRow.Z * world[2][0] + DepthRow.W * world[3][0],
		DepthRow.X * world[0][1] + DepthRow.Y * world[1][1] + DepthRow.Z * world[2][1] + DepthRow.W * world[3][1],
		DepthRow.X * world[0][2] + DepthRow.Y * world[1][2] + DepthRow.Z * world[2][2] + DepthRow.W * world[3][2],
		DepthRow.X * world[0][3] + DepthRow.Y * world[1][3] + DepthRow.Z * world[2][3] + DepthRow.W * world[3][3]);
	DX8Wrapper::Set_VS_Constants(DEPTH_VS_DEPTH_ROW, &row, 1);
	const Vector4 at(alpha_test ? 1.0f : 0.0f, alpha_ref, 0.0f, 0.0f);
	DX8Wrapper::Set_PS_Constants(DEPTH_PS_ALPHA_TEST, &at, 1);
	return true;
}

bool SceneDepthClass::Begin_Tree_Caster(const Vector4* sway, int count, float alpha_ref, const Vector4* wind)
{
	if (!DepthPass) return false;
	if (!TreeDepthProgram) {
		TreeDepthProgram = ShaderProgramClass::Create("CameraTreeDepth", W3DShaderBytecode::CameraTreeDepthVS, W3DShaderBytecode::ShadowDepthPS);
	}
	// GeneralsX @feature dhaap 08/12/2026 ModernWind: the wind program when asked for (falls back to the classic sway program)
	bool windOn = false;
	if (wind != nullptr) {
		if (!TreeWindDepthProgram) {
			TreeWindDepthProgram = ShaderProgramClass::Create("CameraTreeWindDepth", W3DShaderBytecode::CameraTreeWindDepthVS, W3DShaderBytecode::ShadowDepthPS);
		}
		windOn = DX8Wrapper::Set_Program(TreeWindDepthProgram);
	}
	if (!windOn && !DX8Wrapper::Set_Program(TreeDepthProgram)) return false;
	if (windOn) DX8Wrapper::Set_VS_Constants(TREE_VS_WIND, wind, 3);

	DX8Wrapper::Set_VS_Matrix(DEPTH_VS_WVP, ViewProj);
	DX8Wrapper::Set_VS_Constants(DEPTH_VS_DEPTH_ROW, &DepthRow, 1);
	Vector4 waves[TREE_VS_MAX_SWAY];
	for (int i = 0; i < TREE_VS_MAX_SWAY; ++i) {
		waves[i] = (i < count) ? sway[i] : Vector4(0.0f, 0.0f, 0.0f, 0.0f);
	}
	DX8Wrapper::Set_VS_Constants(TREE_VS_SWAY, waves, TREE_VS_MAX_SWAY);
	const Vector4 at(1.0f, alpha_ref, 0.0f, 0.0f);
	DX8Wrapper::Set_PS_Constants(DEPTH_PS_ALPHA_TEST, &at, 1);
	return true;
}

void SceneDepthClass::End_Depth_Pass()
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
	// ShaderClass still caches the caster shader (fog off, no culling): force the next Set_Shader to apply everything.
	ShaderClass::Invalidate();

	IDirect3DDevice8* dev = DX8Wrapper::_Get_D3D_Device8();
	dev->SetRenderTarget(SavedTarget, SavedDepth);
	dev->SetViewport(&SavedViewport);
	if (SavedTarget) { SavedTarget->Release(); SavedTarget = nullptr; }
	if (SavedDepth) { SavedDepth->Release(); SavedDepth = nullptr; }

	Valid = true;
	static bool _logged = false;
	if (!_logged) {
		_logged = true;
		fprintf(stderr, "[WW3D] Scene depth prepass active (%dx%d, zfar %.0f)\n", Width, Height, ZFar);
	}
}
