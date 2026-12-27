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

// FILE: shaderprogram.h //////////////////////////////////////////////////////
// GeneralsX @feature dhaap 27/11/2026 WW3D2 Shader Model 3 program layer.
//
// A ShaderProgramClass pairs a vs_3_0 and a ps_3_0 (D3D9 bytecode created through the D3D8
// API; only the GeneralsX DXVK fork with d3d8.modernShaders=True accepts them). Device handles
// are created lazily: the vertex shader is created once per vertex buffer FVF (the D3D8 vertex
// declaration is derived from the FVF), unless a fixed declaration was supplied.
//
// Usage (feature code):
//   static ShaderProgramClass* prog = ShaderProgramClass::Create("Mesh", W3DShaderBytecode::MeshVS, W3DShaderBytecode::MeshPS);
//   { ShaderProgramScope scope(prog); if (scope.Active()) { ...set constants, draw... } else { ...fixed function... } }
//   at shutdown: REF_PTR_RELEASE(prog);
//
// Device reset: DX8Wrapper calls ShaderProgramClass::_Release_All(); handles are recreated lazily.
///////////////////////////////////////////////////////////////////////////////

#pragma once

#include "WWLib/always.h"
#include "WWLib/refcount.h"
#include "WWLib/wwstring.h"
#include <d3d8.h>

/*
** Fixed constant register layout shared by all SM3 programs.
** vs_3_0/ps_3_0 disable fixed-function fog: programs compute fog themselves from
** DX8Wrapper fog state (FogEnable, FogColor, D3DRS_FOGSTART/END) passed in c9 / PS c1.
*/
enum ShaderProgramVSRegisters
{
	SM3_VS_WORLD_VIEW_PROJ	= 0,		// c0-3   WorldViewProj (transposed, see DX8Wrapper::Set_VS_Matrix)
	SM3_VS_WORLD				= 4,		// c4-7   World
	SM3_VS_EYE_POSITION		= 8,		// c8     eye position (world space)
	SM3_VS_FOG_PARAMS			= 9,		// c9     fog parameters (start, end, 1/(end-start), enabled)
	SM3_VS_LIGHTS				= 16,		// c16-31 four lights x 4 registers
	SM3_VS_LIGHT_STRIDE		= 4,
	SM3_VS_MAX_LIGHTS			= 4,
	SM3_VS_SUN_SHADOW_MATRIX	= 32,		// c32-35 reserved (sun shadow receivers project in the PS, see SM3_PS_SHADOW_*)
	SM3_VS_FEATURE_BASE		= 36,		// c36+   per-feature
};

enum ShaderProgramPSRegisters
{
	SM3_PS_AMBIENT				= 0,		// c0     ambient color
	SM3_PS_FOG_COLOR			= 1,		// c1     fog color
	SM3_PS_SHADOW_PARAMS		= 2,		// c2     sun shadow: 1/N, constant bias, slope bias, strength
	// GeneralsX @feature dhaap 27/11/2026 sun shadow map receivers (SunShadowMapClass::Apply_Receiver,
	// ShadowCommon.hlsli). c2-c7 are free in every SM3 PS (MeshLitPS: c0,c1,c16-39; TerrainSM3PS: c0,c1,c16-24).
	SM3_PS_SHADOW_LIGHT		= 3,		// c3     direction to the sun xyz, w = normal offset (world units)
	SM3_PS_SHADOW_MATRIX		= 4,		// c4-6   shadow texture matrix rows (world -> u, v, light depth)
	SM3_PS_SHADOW_PARAMS2	= 7,		// c7     x = edge fade scale, y = N
	SM3_PS_SUN_BALANCE		= 8,		// c8-9   GeneralsX @feature dhaap 29/11/2026 sun / ambient multipliers (SunStrength)
	SM3_PS_ALPHA_COVERAGE	= 14,		// c14    GeneralsX @feature dhaap 30/11/2026 ModernFoliageAA (AlphaCoverage.hlsli): on, alpha ref
	SM3_PS_TONEMAP			= 15,		// c15    GeneralsX @feature dhaap 30/11/2026 ModernTonemap (Tonemap.hlsli): on, knee, white, hue keep
	SM3_PS_FEATURE_BASE		= 16,		// c16+   per-feature
	SM3_PS_CLOUD_SHADOW		= 60,		// c60-62 GeneralsX @feature dhaap 08/12/2026 ModernCloudShadows (CloudShadow.hlsli, above every per-feature range)
};

// GeneralsX @feature dhaap 27/11/2026 sampler of the sun shadow map (terrain SM3 uses s0-s4, MeshLit s0)
enum ShaderProgramSamplers
{
	SM3_SAMPLER_SUN_SHADOW	= 7,
	SM3_SAMPLER_CLOUD_SHADOW	= 8,		// GeneralsX @feature dhaap 08/12/2026 ModernCloudShadows: d3d9-only sampler (GXBridge), bound for the whole frame
};

class ShaderProgramClass : public RefCountClass
{
public:
	enum { MAX_FVF_VARIANTS = 8, MAX_DECL_TOKENS = 32 };

	// vs/ps must stay valid for the lifetime of the program (W3DShaderBytecode arrays are static).
	// fixedDecl is copied; nullptr means the vertex declaration is derived from the bound VB FVF.
	static ShaderProgramClass* Create(const char* name, const DWORD* vs, const DWORD* ps,
		const DWORD* fixedDecl = nullptr);

	DWORD Get_VS_Handle(unsigned fvf);	// lazy, per-FVF cache (max 8), 0 on failure
	DWORD Get_PS_Handle();					// lazy, 0 on failure
	bool  Has_Failed() const { return Failed; }	// sticky until _Release_All
	bool  Has_Fixed_Declaration() const { return HasFixedDecl; }
	const char* Get_Name() const { return Name.str(); }

	// Delete every device handle of every program (device reset / device shutdown).
	static void _Release_All();

	// Build a D3D8 vertex declaration (D3DVSD_* tokens) matching an FVF's memory layout.
	static bool Build_FVF_Declaration(unsigned fvf, DWORD* out, int max);

	// Run once after a successful SM3 probe; false on any failure.
	static bool _Self_Test();

	// GeneralsX @feature dhaap 30/11/2026 ModernTonemap: writes c15 (SM3_PS_TONEMAP) for every SM3 lighting shader.
	// Called once per frame before the scene renders (RTS3DScene::Render); no-op without SM3.
	static void Set_Tonemap(bool on);
	static bool Is_Tonemap() { return TonemapOn; }
	// ColorGrade soft shoulder / rebalance while the tonemap is on: exposure, contrast, knee, white point.
	static void Get_Tonemap_Grade(float& exposure, float& contrast, float& knee, float& white);

	// GeneralsX @feature dhaap 07/12/2026 ModernHDR: true while the 3D scene renders into the linear-light RGBA16F target
	// (set by W3DPostProcess::beginScene, cleared by endSceneAndApply). The mesh / terrain renderers then pick their
	// *HDR program variants (HDR_LINEAR shaders); nothing else changes. Needs SM3 and the D3D9 bridge.
	static void Set_HDR_Linear(bool on) { HDRLinear = on; }
	static bool Is_HDR_Linear() { return HDRLinear; }
	// Sampler stages (bit per stage 0-7) whose colour textures this program reads with sRGB -> linear decode
	// (D3DSAMP_SRGBTEXTURE through the D3D9 bridge, set by DX8Wrapper for this program's draws only). 0 = none.
	void Set_SRGB_Mask(unsigned mask) { SRGBMask = mask; }
	unsigned Get_SRGB_Mask() const { return SRGBMask; }
	// GeneralsX @feature dhaap 07/12/2026 ModernGBuffer: true while W3DPostProcess has the G-buffer normal
	// target bound as render target 1 (opaque world of the main scene). The mesh / terrain renderers then pick their *GBuf
	// program twins (GBUF_OUT shaders, COLOR1 = normal / depth / class); DX8Wrapper sends the depth row (c13) and the RT1
	// colour write mask (off for blended draws) for those programs' draws.
	static void Set_GBuffer(bool on) { GBufferOn = on; }
	static bool Is_GBuffer() { return GBufferOn; }
	static void Set_GBuffer_Depth_Row(const float row[4]) { for (int i = 0; i < 4; ++i) GBufferDepthRow[i] = row[i]; }
	static const float* Get_GBuffer_Depth_Row() { return GBufferDepthRow; }
	void Set_GBuffer_Writer(bool on) { GBufferWriter = on; }
	bool Is_GBuffer_Writer() const { return GBufferWriter; }

protected:
	ShaderProgramClass(const char* name, const DWORD* vs, const DWORD* ps, const DWORD* fixedDecl);
	virtual ~ShaderProgramClass();

	void Release_Handles();

	StringClass		Name;
	const DWORD*	VSCode;
	const DWORD*	PSCode;
	DWORD				FixedDecl[MAX_DECL_TOKENS];
	bool				HasFixedDecl;

	unsigned			VariantFVF[MAX_FVF_VARIANTS];
	DWORD				VariantVS[MAX_FVF_VARIANTS];
	int				VariantCount;
	DWORD				PS;
	bool				PSCreated;
	bool				Failed;
	bool				LoggedFVFOverflow;
	unsigned			SRGBMask;	// GeneralsX @feature dhaap 07/12/2026 ModernHDR
	bool				GBufferWriter;	// GeneralsX @feature dhaap 07/12/2026 ModernGBuffer

	// Intrusive registry of live programs
	ShaderProgramClass*			Next;
	ShaderProgramClass*			Prev;
	static ShaderProgramClass*	ListHead;
	static bool						TonemapOn;
	static bool						HDRLinear;	// GeneralsX @feature dhaap 07/12/2026 ModernHDR
	static bool						GBufferOn;	// GeneralsX @feature dhaap 07/12/2026 ModernGBuffer
	static float					GBufferDepthRow[4];
};

/*
** RAII helper: binds a program for a scope and restores fixed function on exit.
** Active() is false when SM3 is unavailable/disabled or the program failed: take the
** fixed-function path in that case.
*/
class ShaderProgramScope
{
public:
	explicit ShaderProgramScope(ShaderProgramClass* program);
	~ShaderProgramScope();
	bool Active() const { return IsActive; }
private:
	ShaderProgramScope(const ShaderProgramScope&);
	ShaderProgramScope& operator=(const ShaderProgramScope&);
	bool IsActive;
};
