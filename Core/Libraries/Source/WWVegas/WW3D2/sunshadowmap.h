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

// FILE: sunshadowmap.h ///////////////////////////////////////////////////////
// GeneralsX @feature dhaap 27/11/2026 SM3 sun shadow map (graphics modernization Phase 2d).
//
// One orthographic shadow map for the sun (global light 0), fitted every frame to the ground the view
// camera sees. Depth storage is an R32F colour render target (linear light depth in [0,1]) plus a
// private depth buffer; receivers (MeshLitShadowPS, TerrainSM3ShadowPS) sample it with a 4x4-tap PCF.
//
// Frame flow (RTS3DScene::renderSunShadowDepth, game side):
//   Begin_Depth_Pass(view camera, sun dir, map box)  -> casters draw (Is_Depth_Pass() hooks in mesh.cpp,
//   dx8renderer.cpp and HeightMap.cpp call Begin_Caster per draw) -> End_Depth_Pass() -> Is_Active() is
//   TRUE for the rest of that scene render (receivers call Apply_Receiver) -> Set_Inactive().
//
// Everything is inert unless the game calls Begin_Depth_Pass (option ModernSunShadows + SM3), so the legacy
// path (stencil shadow volumes) is unchanged with the option off.
///////////////////////////////////////////////////////////////////////////////

#pragma once

#include "WWLib/always.h"
#include "WWMath/vector3.h"
#include "WWMath/matrix4.h"
#include "dx8wrapper.h"
#include "shader.h"
#include "scenedepth.h"	// GeneralsX @feature dhaap 30/11/2026 camera depth prepass shares the caster hooks

class CameraClass;
class AABoxClass;
class SphereClass;
class ShaderProgramClass;

class SunShadowMapClass : public DX8_CleanupHook
{
public:
	enum { DEFAULT_SIZE = 2048 };

	// Renders nothing; sets up the target, the light camera and the matrices. False when the map cannot
	// be used (no SM3, resources failed): the caller keeps the legacy shadows for this frame.
	//   view        the scene camera (frustum corners give the fitted ground area)
	//   to_sun      direction towards the sun (world space, need not be normalized)
	//   world_box   box around all possible casters/receivers (map area, terrain height range + margin)
	//   max_dist    corner rays of the view frustum are clamped to this distance
	static bool Begin_Depth_Pass(const CameraClass& view, const Vector3& to_sun, const AABoxClass& world_box,
		float max_dist, int size);
	static void End_Depth_Pass();
	// GeneralsX @feature dhaap 30/11/2026 also TRUE during the ModernAO camera depth prepass (SceneDepthClass): the
	// caster hooks (meshes, terrain, trees, bridges) are shared and Begin_Caster/Begin_Tree_Caster forward there.
	static bool Is_Depth_Pass() { return DepthPass || SceneDepthClass::Is_Depth_Pass(); }
	// GeneralsX @bugfix dhaap 09/12/2026 only the sun pass (not the camera depth prepass)
	static bool Is_Sun_Depth_Pass() { return DepthPass; }
	// GeneralsX @bugfix dhaap 09/12/2026 while set, textured alpha-blended meshes cast like alpha-tested ones (props without
	// a shadow volume: awnings, carpets, laundry). Set around their own flush in RTS3DScene::renderSunShadowDepth.
	static void Set_Blend_Casters(bool onoff) { BlendCasters = onoff; }
	static bool Is_Blend_Casters() { return BlendCasters && DepthPass; }

	// TRUE between a successful End_Depth_Pass and Set_Inactive (receivers sample the map).
	static bool Is_Active() { return Active; }
	// GeneralsX @feature dhaap 08/12/2026 ModernSunShafts: the map rendered this frame stays readable after the scene (post chain shafts)
	static bool Is_Frame_Map();
	static IDirect3DTexture8* Peek_Texture() { return Texture; }
	static const Vector4* Get_Receiver_Consts() { return ReceiverConsts; }	// PS c2-c9 layout (ShadowCommon.hlsli)
	static void Set_Inactive();

	// The orthographic light camera of the current depth pass (for RenderInfoClass / mesh renderer).
	static CameraClass& Peek_Light_Camera();
	// Normalized direction towards the sun of the current/last depth pass.
	static const Vector3& Get_Sun_Direction() { return LightZ; }
	// Conservative caster cull against the light box (TRUE = outside, skip).
	static bool Cull_Sphere(const SphereClass& sphere);

	// Caster draw: binds the depth program and uploads LightViewProj * world (VS c0-3) and the alpha test
	// (PS c16). False if the program is unusable (the caller skips the draw).
	// GeneralsX @feature dhaap 27/12/2026 ModernVoxelDestruction: voxel_tex / voxel_params (RenderObjClass::Get_Voxel_Cut) clip the carved volume
	static bool Begin_Caster(const Matrix4x4& world, bool alpha_test, float alpha_ref, void* voxel_tex = nullptr, const float* voxel_params = nullptr);
	// Batched trees with vs_1_1 sway (W3DTreeBuffer): TreeShadowDepth program, world-space vertices,
	// sway[0..count) uploaded to VS c8+ like Trees.nvv (sway[0] = no sway), alpha-tested.
	static bool Begin_Tree_Caster(const Vector4* sway, int count, float alpha_ref,
		const Vector4* wind = nullptr);	// GeneralsX @feature dhaap 08/12/2026 ModernWind: c20-22 wind constants -> the TreeWind depth program
	// Render state copy of a caster's shader for the depth pass: opaque, depth write, LEQUAL, no culling, no fog.
	static ShaderClass Make_Caster_Shader(const ShaderClass& src);

	// Receivers: PS c2-c7 and the map on s7 (call after the receiver program is bound / its constants set).
	static void Apply_Receiver();
	// GeneralsX @feature dhaap 08/12/2026 ModernCloudShadows: cloud shade constants for CloudShadow.hlsli (PS c60-62, sampler s8 through the
	// D3D9 bridge). c[0].w = strength, 0 = off (Apply_Receiver then writes zeros and unbinds the texture). Set once per frame.
	static void Set_Cloud_Shadow(const Vector4 c[3]);
	static void Clear_Cloud_Shadow();
	static const Vector4* Get_Cloud_Shadow() { return CloudConsts; }
	static bool Is_Cloud_Shadow() { return CloudConsts[0].W > 0.0f; }
	static void Apply_Cloud_Shadow();	// c60-62 + s8 only (post passes that do not take the rest of the receiver state)

	// GeneralsX @feature dhaap 29/11/2026 SunStrength (0..2, 1 = default, 0 = original balance): scales the
	// stronger/warmer sun and dimmer/cooler ambient applied by all shadow map receivers (PS c8/c9, MeshLit lights).
	static void Set_Sun_Strength(float strength);
	// GeneralsX @feature dhaap 10/12/2026 ModernWeather: overcast 0..1 (rain clouds) dims the direct sun and lifts the sky fill on top of SunStrength
	static void Set_Overcast(float overcast);
	// GeneralsX @feature dhaap 11/12/2026 ModernWeather (lightning): flash 0..1 lifts the sky fill (cool white) for a lightning stroke
	static void Set_Flash(float flash);
	// GeneralsX @feature dhaap 11/12/2026 ModernShadowSoftness: PCSS contact-hardening receiver filter (takes effect at the next depth pass)
	static void Set_Softness(bool onoff) { Softness = onoff; }
	static const Vector3& Get_Sun_Scale() { return SunScale; }
	static const Vector3& Get_Ambient_Scale() { return AmbientScale; }
	// GeneralsX @feature dhaap 25/12/2026 channel factors on both (W3DTimeOfDay::matchLightTint); Clear = without weather and tint
	static void Set_Light_Tint(const Vector3 &sun, const Vector3 &sky);
	static const Vector3& Get_Clear_Sun_Scale() { return ClearSunScale; }
	static const Vector3& Get_Clear_Ambient_Scale() { return ClearAmbientScale; }
	// Unbinds the map from s7 (it must never be bound while it is the render target).
	static void Unbind();

	// Debug (env GX_SUNSHADOW_DEBUG=1 tints shadowed receivers red, =2 also shows the map top-left, -1 disables the map).
	static void Debug_Blit();

	// Release device resources and programs (device shutdown).
	static void Shutdown();

	// DX8_CleanupHook
	virtual void ReleaseResources() override;
	virtual void ReAcquireResources() override;

private:
	static bool Create_Resources(int size);
	static void Release_Resources();

	static bool								DepthPass;
	static bool								BlendCasters;	// GeneralsX @bugfix dhaap 09/12/2026
	static bool								Active;
	static bool								Failed;
	static bool								HookAdded;
	static int								Size;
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
	static CameraClass*					LightCamera;

	static Matrix4x4						LightViewProj;		// world -> light clip (x,y in [-1,1], z = linear depth [0,1])
	static Vector4							ReceiverConsts[8];	// PS c2-c9
	static Vector4							CloudConsts[3];		// GeneralsX @feature dhaap 08/12/2026 ModernCloudShadows PS c60-62
	static float							SunStrength;
	static bool							Softness;	// GeneralsX @feature dhaap 11/12/2026 ModernShadowSoftness
	static float							Flash;	// GeneralsX @feature dhaap 11/12/2026 ModernWeather lightning
	static float							Overcast;	// GeneralsX @feature dhaap 10/12/2026 ModernWeather
	static void Update_Sun_Scales();
	static unsigned int					FrameStamp;	// GeneralsX @feature dhaap 08/12/2026 WW3D frame count + 1 of the last completed depth pass
	static Vector3							SunScale;
	static Vector3							LightTint, SkyTint, ClearSunScale, ClearAmbientScale;
	static Vector3							AmbientScale;
	static Vector3							LightX;
	static Vector3							LightY;
	static Vector3							LightZ;
	static float							CenterX;
	static float							CenterY;
	static float							Radius;
};
