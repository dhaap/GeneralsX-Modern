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

// FILE: shaderprogram.cpp ////////////////////////////////////////////////////
// GeneralsX @feature dhaap 27/11/2026 WW3D2 Shader Model 3 program layer (see shaderprogram.h).
///////////////////////////////////////////////////////////////////////////////

#include "shaderprogram.h"
#include "dx8wrapper.h"
#include "dx8fvf.h"
#include "W3DDevice/GameClient/W3DShaderBytecode.h"
#include <cstdio>
#include <cstring>
#include <cstdlib>	// GeneralsX @feature dhaap 30/11/2026 getenv (GX_TONEMAP)
#include "gxdevshaders.h"	// GeneralsX @feature dhaap 08/12/2026 GXDevControl

ShaderProgramClass* ShaderProgramClass::ListHead = nullptr;

static void Log_Program_Error(const char* text)
{
	WWDEBUG_SAY(("%s", text));
	fprintf(stderr, "%s\n", text);
}

ShaderProgramClass* ShaderProgramClass::Create(const char* name, const DWORD* vs, const DWORD* ps,
	const DWORD* fixedDecl)
{
	WWASSERT(vs != nullptr && ps != nullptr);
	if (vs == nullptr || ps == nullptr) {
		return nullptr;
	}
	return new ShaderProgramClass(name, vs, ps, fixedDecl);
}

ShaderProgramClass::ShaderProgramClass(const char* name, const DWORD* vs, const DWORD* ps, const DWORD* fixedDecl)
	: Name(name ? name : "unnamed"),
	  VSCode(vs),
	  PSCode(ps),
	  HasFixedDecl(false),
	  VariantCount(0),
	  PS(0),
	  PSCreated(false),
	  Failed(false),
	  LoggedFVFOverflow(false),
	  SRGBMask(0),	// GeneralsX @feature dhaap 07/12/2026 ModernHDR
	  GBufferWriter(false),	// GeneralsX @feature dhaap 07/12/2026 ModernGBuffer
	  Next(nullptr),
	  Prev(nullptr)
{
	memset(FixedDecl, 0, sizeof(FixedDecl));
	memset(VariantFVF, 0, sizeof(VariantFVF));
	memset(VariantVS, 0, sizeof(VariantVS));

	if (fixedDecl) {
		int n = 0;
		for (; n < MAX_DECL_TOKENS - 1 && fixedDecl[n] != D3DVSD_END(); ++n) {
			FixedDecl[n] = fixedDecl[n];
		}
		WWASSERT(fixedDecl[n] == D3DVSD_END());
		FixedDecl[n] = D3DVSD_END();
		HasFixedDecl = true;
	}

	// Link into the registry
	Next = ListHead;
	if (ListHead) ListHead->Prev = this;
	ListHead = this;
}

ShaderProgramClass::~ShaderProgramClass()
{
	if (DX8Wrapper::Get_Program() == this) {
		DX8Wrapper::Clear_Program();
	}
	Release_Handles();

	if (Prev) Prev->Next = Next;
	else ListHead = Next;
	if (Next) Next->Prev = Prev;
	Next = Prev = nullptr;
}

void ShaderProgramClass::Release_Handles()
{
	IDirect3DDevice8* dev = DX8Wrapper::_Get_D3D_Device8();
	for (int i = 0; i < VariantCount; ++i) {
		if (VariantVS[i] && dev) {
			dev->DeleteVertexShader(VariantVS[i]);
		}
		VariantVS[i] = 0;
		VariantFVF[i] = 0;
	}
	VariantCount = 0;
	if (PS && dev) {
		dev->DeletePixelShader(PS);
	}
	PS = 0;
	PSCreated = false;
}

void ShaderProgramClass::_Release_All()
{
	for (ShaderProgramClass* p = ListHead; p; p = p->Next) {
		p->Release_Handles();
		p->Failed = false;
		p->LoggedFVFOverflow = false;
	}
}

DWORD ShaderProgramClass::Get_VS_Handle(unsigned fvf)
{
	if (Failed) return 0;
	IDirect3DDevice8* dev = DX8Wrapper::_Get_D3D_Device8();
	if (!dev) return 0;

	// GeneralsX @bugfix dhaap 27/11/2026 no FVF vertex buffer bound (fvf 0): not an error, do not burn a variant slot
	if (!HasFixedDecl && fvf == 0) return 0;

	// A fixed declaration ignores the FVF: one variant only
	const unsigned key = HasFixedDecl ? 0xFFFFFFFFu : fvf;
	for (int i = 0; i < VariantCount; ++i) {
		if (VariantFVF[i] == key) return VariantVS[i];
	}

	if (VariantCount >= MAX_FVF_VARIANTS) {
		if (!LoggedFVFOverflow) {
			LoggedFVFOverflow = true;
			char buf[256];
			snprintf(buf, sizeof(buf), "[WW3D] SM3 program '%s': more than %d vertex formats, FVF 0x%x not supported",
				Name.str(), (int)MAX_FVF_VARIANTS, fvf);
			Log_Program_Error(buf);
		}
		return 0;
	}

	DWORD built[MAX_DECL_TOKENS];
	const DWORD* decl = FixedDecl;
	if (!HasFixedDecl) {
		if (!Build_FVF_Declaration(fvf, built, MAX_DECL_TOKENS)) {
			// Unsupported vertex format: remember it (handle 0) so we do not retry every draw
			char buf[256];
			snprintf(buf, sizeof(buf), "[WW3D] SM3 program '%s': unsupported FVF 0x%x", Name.str(), fvf);
			Log_Program_Error(buf);
			VariantFVF[VariantCount] = key;
			VariantVS[VariantCount] = 0;
			++VariantCount;
			return 0;
		}
		decl = built;
	}

	DWORD handle = 0;
	HRESULT hr = dev->CreateVertexShader(decl, GXDevShaders::Resolve(VSCode), &handle, 0);	// GeneralsX @feature dhaap 08/12/2026 GXDevControl hot reload
	if (FAILED(hr)) {
		char buf[256];
		snprintf(buf, sizeof(buf), "[WW3D] SM3 program '%s': CreateVertexShader failed (hr=0x%08x, FVF 0x%x)",
			Name.str(), (unsigned)hr, fvf);
		Log_Program_Error(buf);
		Failed = true;
		return 0;
	}

	VariantFVF[VariantCount] = key;
	VariantVS[VariantCount] = handle;
	++VariantCount;
	return handle;
}

DWORD ShaderProgramClass::Get_PS_Handle()
{
	if (Failed) return 0;
	if (PSCreated) return PS;
	IDirect3DDevice8* dev = DX8Wrapper::_Get_D3D_Device8();
	if (!dev) return 0;

	DWORD handle = 0;
	HRESULT hr = dev->CreatePixelShader(GXDevShaders::Resolve(PSCode), &handle);	// GeneralsX @feature dhaap 08/12/2026 GXDevControl hot reload
	if (FAILED(hr)) {
		char buf[256];
		snprintf(buf, sizeof(buf), "[WW3D] SM3 program '%s': CreatePixelShader failed (hr=0x%08x)",
			Name.str(), (unsigned)hr);
		Log_Program_Error(buf);
		Failed = true;
		return 0;
	}
	PS = handle;
	PSCreated = true;
	return PS;
}

bool ShaderProgramClass::Build_FVF_Declaration(unsigned fvf, DWORD* out, int max)
{
	// Worst case: STREAM + POSITION + NORMAL + PSIZE + DIFFUSE + SPECULAR + 8 TEXCOORD + END = 15
	if (out == nullptr || max < 15) return false;
	if (fvf & D3DFVF_LASTBETA_UBYTE4) return false;

	int n = 0;
	unsigned size = 0;
	out[n++] = D3DVSD_STREAM(0);

	switch (fvf & D3DFVF_POSITION_MASK) {
	case D3DFVF_XYZ:
		out[n++] = D3DVSD_REG(D3DVSDE_POSITION, D3DVSDT_FLOAT3);
		size += 3 * sizeof(float);
		break;
	case D3DFVF_XYZRHW:
		out[n++] = D3DVSD_REG(D3DVSDE_POSITION, D3DVSDT_FLOAT4);
		size += 4 * sizeof(float);
		break;
	default:
		// No position or skinned (XYZB*) formats are not supported
		return false;
	}

	if (fvf & D3DFVF_NORMAL) {
		out[n++] = D3DVSD_REG(D3DVSDE_NORMAL, D3DVSDT_FLOAT3);
		size += 3 * sizeof(float);
	}
	if (fvf & D3DFVF_PSIZE) {
		out[n++] = D3DVSD_REG(D3DVSDE_PSIZE, D3DVSDT_FLOAT1);
		size += sizeof(float);
	}
	if (fvf & D3DFVF_DIFFUSE) {
		out[n++] = D3DVSD_REG(D3DVSDE_DIFFUSE, D3DVSDT_D3DCOLOR);
		size += sizeof(DWORD);
	}
	if (fvf & D3DFVF_SPECULAR) {
		out[n++] = D3DVSD_REG(D3DVSDE_SPECULAR, D3DVSDT_D3DCOLOR);
		size += sizeof(DWORD);
	}

	const unsigned texCount = (fvf & D3DFVF_TEXCOUNT_MASK) >> D3DFVF_TEXCOUNT_SHIFT;
	if (texCount > 8) return false;
	for (unsigned i = 0; i < texCount; ++i) {
		DWORD type;
		switch ((fvf >> (16 + 2 * i)) & 3) {
		case 1:  type = D3DVSDT_FLOAT3; size += 3 * sizeof(float); break;	// D3DFVF_TEXCOORDSIZE3
		case 2:  type = D3DVSDT_FLOAT4; size += 4 * sizeof(float); break;	// D3DFVF_TEXCOORDSIZE4
		case 3:  type = D3DVSDT_FLOAT1; size += sizeof(float); break;		// D3DFVF_TEXCOORDSIZE1
		default: type = D3DVSDT_FLOAT2; size += 2 * sizeof(float); break;	// D3DFVF_TEXCOORDSIZE2
		}
		out[n++] = D3DVSD_REG(D3DVSDE_TEXCOORD0 + i, type);
	}
	out[n++] = D3DVSD_END();

	// DXVK maps D3DVSDE_* registers to D3D9 usages, which the HLSL input semantics match.
	const unsigned expected = FVFInfoClass::Get_FVF_Vertex_Size(fvf);
	WWASSERT(size == expected);
	return size == expected;
}

bool ShaderProgramClass::_Self_Test()
{
	static const unsigned fvfs[] = {
		DX8_FVF_XYZ, DX8_FVF_XYZN, DX8_FVF_XYZNUV1, DX8_FVF_XYZNUV2, DX8_FVF_XYZNDUV1, DX8_FVF_XYZNDUV2,
		DX8_FVF_XYZDUV1, DX8_FVF_XYZDUV2, DX8_FVF_XYZUV1, DX8_FVF_XYZUV2, DX8_FVF_XYZNDUV1TG3,
		DX8_FVF_XYZNUV2DMAP, DX8_FVF_XYZNDCUBEMAP,
		D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1,
		D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX2,
	};

	DWORD decl[MAX_DECL_TOKENS];
	for (unsigned i = 0; i < sizeof(fvfs) / sizeof(fvfs[0]); ++i) {
		if (!Build_FVF_Declaration(fvfs[i], decl, MAX_DECL_TOKENS)) {
			char buf[160];
			snprintf(buf, sizeof(buf), "[WW3D] SM3 self-test: declaration/stride mismatch for FVF 0x%x", fvfs[i]);
			Log_Program_Error(buf);
			return false;
		}
	}

	// Create a real program through the FVF path. Unused declaration elements are fine:
	// DXVK matches shader inputs by semantic.
	ShaderProgramClass* program = Create("SM3SelfTest", W3DShaderBytecode::FullscreenQuad, W3DShaderBytecode::ColorGrade);
	bool ok = false;
	if (program) {
		ok = program->Get_VS_Handle(DX8_FVF_XYZNDUV2) != 0 && program->Get_PS_Handle() != 0;
		if (!ok) {
			char buf[160];
			snprintf(buf, sizeof(buf), "[WW3D] SM3 self-test: program creation failed for FVF 0x%x", (unsigned)DX8_FVF_XYZNDUV2);
			Log_Program_Error(buf);
		}
		program->Release_Ref();
	}
	return ok;
}

// ----------------------------------------------------------------------------

ShaderProgramScope::ShaderProgramScope(ShaderProgramClass* program)
	: IsActive(DX8Wrapper::Set_Program(program))
{
}

ShaderProgramScope::~ShaderProgramScope()
{
	DX8Wrapper::Clear_Program();
}

// GeneralsX @feature dhaap 30/11/2026 ModernTonemap ---------------------------------------------------------------
// Curve (Tonemap.hlsli): identity below the knee, extended-Reinhard shoulder that reaches 1 at the white point.
// GX_TONEMAP="knee,white,hue[,gradeExposure,gradeContrast,gradeKnee,gradeWhite]" overrides the defaults (tuning).
bool ShaderProgramClass::TonemapOn = false;
bool ShaderProgramClass::HDRLinear = false;	// GeneralsX @feature dhaap 07/12/2026 ModernHDR
bool ShaderProgramClass::GBufferOn = false;	// GeneralsX @feature dhaap 07/12/2026 ModernGBuffer
float ShaderProgramClass::GBufferDepthRow[4] = { 0.0f, 0.0f, 0.0f, 0.0f };

namespace
{
	float TonemapTune[7] = {
		0.70f,	// knee: below it the image is unchanged
		1.80f,	// white point: lighting this far over 1 reaches white
		0.50f,	// hue keep (0 per channel, 1 max channel)
		1.04f,	// ColorGrade exposure while on (gives back the mid-highlight level the shoulder takes)
		1.07f,	// ColorGrade contrast while on (was 1.06; the shoulder flattens the top end slightly)
		0.85f,	// ColorGrade shoulder knee
		1.20f,	// ColorGrade shoulder white point
	};
	bool TonemapTuneRead = false;

	void Read_Tonemap_Tune()
	{
		if (TonemapTuneRead) return;
		TonemapTuneRead = true;
		const char* env = getenv("GX_TONEMAP");
		if (env == nullptr) return;
		float v[7];
		const int n = sscanf(env, "%f,%f,%f,%f,%f,%f,%f", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &v[6]);
		for (int i = 0; i < n && i < 7; ++i) TonemapTune[i] = v[i];
		if (TonemapTune[0] < 0.0f) TonemapTune[0] = 0.0f;
		if (TonemapTune[0] > 0.95f) TonemapTune[0] = 0.95f;
		if (TonemapTune[1] < TonemapTune[0] + 0.05f) TonemapTune[1] = TonemapTune[0] + 0.05f;
		if (TonemapTune[5] > 0.95f) TonemapTune[5] = 0.95f;
		if (TonemapTune[6] < TonemapTune[5] + 0.05f) TonemapTune[6] = TonemapTune[5] + 0.05f;
	}
}

void ShaderProgramClass::Set_Tonemap(bool on)
{
	if (!DX8Wrapper::Supports_SM3()) {
		TonemapOn = false;
		return;
	}
	Read_Tonemap_Tune();
	TonemapOn = on;
	const Vector4 c(on ? 1.0f : 0.0f, TonemapTune[0], TonemapTune[1], TonemapTune[2]);
	DX8Wrapper::Set_PS_Constants(SM3_PS_TONEMAP, &c, 1);
}

void ShaderProgramClass::Get_Tonemap_Grade(float& exposure, float& contrast, float& knee, float& white)
{
	Read_Tonemap_Tune();
	exposure = TonemapTune[3];
	contrast = TonemapTune[4];
	knee = TonemapTune[5];
	white = TonemapTune[6];
}
