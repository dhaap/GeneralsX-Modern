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

// FILE: scenedepth.h /////////////////////////////////////////////////////////
// GeneralsX @feature dhaap 30/11/2026 Camera depth prepass (ModernAO, screen-space AO + cavity).
//
// Linear view depth of the main camera (view-space distance along the view axis / zfar, 1 = nothing) in a
// non-multisampled R32F target the size of the scene render target, plus a private depth buffer. Readers
// (W3DPostProcess SSAO/cavity) sample it as a texture once the opaque world is drawn; Is_Valid() is TRUE from
// End_Depth_Pass until Invalidate() (start of the next frame's scene).
//
// The pass reuses the sun shadow map caster hooks: while Is_Depth_Pass() is TRUE, SunShadowMapClass::Is_Depth_Pass()
// is TRUE too and SunShadowMapClass::Begin_Caster / Begin_Tree_Caster forward here, so meshes (mesh.cpp,
// dx8renderer.cpp), terrain, trees and bridge decks draw depth-only exactly like in the sun pass, but with the
// camera matrices (CameraDepthVS / CameraTreeDepthVS + ShadowDepthPS, alpha-tested casters clip).
//
// Frame flow (RTS3DScene::renderSceneDepth, game side, from RTS3DScene::Flush after the opaque world and before
// water/translucent/particles; GeneralsX @feature dhaap 30/11/2026 moved there so the AO is applied before them):
//   Begin_Depth_Pass(camera) -> terrain + visible meshes -> End_Depth_Pass() -> W3DPostProcess::applySceneAOInScene().
// Nothing happens unless the game calls Begin_Depth_Pass (option ModernAO + SM3).
///////////////////////////////////////////////////////////////////////////////

#pragma once

#include "WWLib/always.h"
#include "WWMath/vector2.h"
#include "WWMath/vector4.h"
#include "WWMath/matrix4.h"
#include "WWMath/matrix3d.h"	// GeneralsX @feature dhaap 30/11/2026 camera transform (ModernAtmosphere)
#include "dx8wrapper.h"

class CameraClass;
class ShaderProgramClass;

class SceneDepthClass : public DX8_CleanupHook
{
public:
	// Switches to the depth target (same size as the current render target) and sets up the camera matrices.
	// False when unavailable (no SM3, resources failed, called inside another depth pass).
	static bool Begin_Depth_Pass(CameraClass& camera);
	static void End_Depth_Pass();
	static bool Is_Depth_Pass() { return DepthPass; }

	// Caster draws (called through SunShadowMapClass::Begin_Caster / Begin_Tree_Caster during the pass).
	// GeneralsX @feature dhaap 27/12/2026 ModernVoxelDestruction: voxel_tex / voxel_params (RenderObjClass::Get_Voxel_Cut) clip the carved volume
	static bool Begin_Caster(const Matrix4x4& world, bool alpha_test, float alpha_ref, void* voxel_tex = nullptr, const float* voxel_params = nullptr);
	static bool Begin_Tree_Caster(const Vector4* sway, int count, float alpha_ref,
		const Vector4* wind = nullptr);	// GeneralsX @feature dhaap 08/12/2026 ModernWind: c20-22 wind constants -> the TreeWind depth program

	// Depth of the current frame is ready for readers.
	static bool Is_Valid() { return Valid && Texture != nullptr; }
	static void Invalidate() { Valid = false; }
	static IDirect3DTexture8* Peek_Texture() { return Texture; }
	static int Get_Width() { return Width; }
	static int Get_Height() { return Height; }

	// Reconstruction of a view-space position from a target uv (0..1) and the stored depth s (0..1):
	//   d = s * zfar;  P = ((uv.x * R.x + R.y) * d, (uv.y * R.z + R.w) * d, -d)   (Westwood view space, looks down -Z)
	static const Vector4& Get_Reconstruct() { return Reconstruct; }
	static float Get_Far() { return ZFar; }
	// GeneralsX @feature dhaap 30/11/2026 camera -> world transform of the pass (ModernAtmosphere: world height and sun direction of a view ray)
	static const Matrix3D& Get_Camera_Transform() { return CameraTransform; }
	// GeneralsX @feature dhaap 30/11/2026 ModernSSR: world -> camera clip, and world -> stored depth (linear view depth / zfar)
	static const Matrix4x4& Get_View_Proj() { return ViewProj; }
	static const Vector4& Get_Depth_Row() { return DepthRow; }

	static void Shutdown();

	// DX8_CleanupHook
	virtual void ReleaseResources() override;
	virtual void ReAcquireResources() override;

private:
	static bool Create_Resources(int width, int height);
	static void Release_Resources();

	static bool								DepthPass;
	static bool								Valid;
	static bool								Failed;
	static bool								HookAdded;
	static int								Width;
	static int								Height;
	static IDirect3DTexture8*			Texture;
	static IDirect3DSurface8*			Surface;
	static IDirect3DSurface8*			DepthSurface;
	static IDirect3DSurface8*			SavedTarget;
	static IDirect3DSurface8*			SavedDepth;
	static D3DVIEWPORT8					SavedViewport;
	static DWORD							SavedStates[4];
	static ShaderProgramClass*			DepthProgram;
	static ShaderProgramClass*			CutDepthProgram;	// GeneralsX @feature dhaap 27/12/2026 ModernVoxelDestruction
	static bool								CutBound;
	static ShaderProgramClass*			TreeDepthProgram;
	static ShaderProgramClass*			TreeWindDepthProgram;	// GeneralsX @feature dhaap 08/12/2026 ModernWind

	static Matrix4x4						ViewProj;		// world -> camera clip
	static Vector4							DepthRow;		// world -> linear depth / zfar
	static Vector4							Reconstruct;
	static float							ZFar;
	static Matrix3D						CameraTransform;	// GeneralsX @feature dhaap 30/11/2026
};
