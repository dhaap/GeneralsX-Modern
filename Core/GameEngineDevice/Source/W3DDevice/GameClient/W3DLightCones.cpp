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


// FILE: W3DLightCones.cpp ////////////////////////////////////////////////////
// GeneralsX @feature dhaap 11/12/2026 ModernLightCones: cone list (see W3DLightCones.h) and the
// W3DPostProcess pass that draws it (LightConesPS).

#include "W3DDevice/GameClient/W3DLightCones.h"
#include "W3DDevice/GameClient/W3DPostProcess.h"
#include "W3DDevice/GameClient/W3DShaderBytecode.h"
#include "W3DDevice/GameClient/W3DWeather.h"
#include "Common/GlobalData.h"
#include "WW3D2/dx8wrapper.h"
#include "WW3D2/scenedepth.h"
#include "WWMath/vector3.h"

#include <stdio.h>
#include <stdlib.h>

namespace
{
	void setConeCameraRows(LPDIRECT3DDEVICE8 pDev, int reg)
	{
		const Matrix3D &cam = SceneDepthClass::Get_Camera_Transform();
		const float rows[12] = {
			cam[0][0], cam[0][1], cam[0][2], cam[0][3],
			cam[1][0], cam[1][1], cam[1][2], cam[1][3],
			cam[2][0], cam[2][1], cam[2][2], cam[2][3] };
		pDev->SetPixelShaderConstant(reg, rows, 3);
	}

	struct Tune { float scatter, pool, head, search; };
	Tune s_tune = { 0.075f, 2.1f, 1.0f, 1.0f };
	int s_debug = -1;
	int s_log = 0;
	void readEnv()
	{
		if (s_debug >= 0)
			return;
		const char *d = getenv("GX_LIGHTCONES_DEBUG");
		s_debug = d ? atoi(d) : 0;
		const char *l = getenv("GX_LIGHTCONES_LOG");
		s_log = l ? atoi(l) : 0;
		if (const char *e = getenv("GX_LIGHTCONES"))
			sscanf(e, "%f,%f,%f,%f", &s_tune.scatter, &s_tune.pool, &s_tune.head, &s_tune.search);
	}

	float s_consts[W3DLightCones::MAX_CONES * 3][4];
	int s_count = 0;
	int s_numSearch = 0;
}

void W3DLightCones::add(Kind kind, const Vector3 &apex, const Vector3 &axis, float range, float tanHalf, float lampRadius,
	const Vector3 &colour)
{
	readEnv();
	if (!TheGlobalData || !TheGlobalData->isModernLightCones() || range <= 1.0f)
		return;
	if (colour.X + colour.Y + colour.Z <= 0.001f)
		return;
	// searchlights keep up to 6 slots; headlights take the rest (the list is rebuilt every frame)
	if (s_count >= MAX_CONES)
		return;
	if (kind == KIND_HEADLIGHT && s_count - s_numSearch >= MAX_CONES - 6)
		return;
	float *c = s_consts[s_count * 3];
	c[0] = apex.X; c[1] = apex.Y; c[2] = apex.Z; c[3] = range;
	c[4] = axis.X; c[5] = axis.Y; c[6] = axis.Z; c[7] = tanHalf;
	c[8] = colour.X; c[9] = colour.Y; c[10] = colour.Z; c[11] = lampRadius;
	++s_count;
	if (kind == KIND_SEARCHLIGHT)
		++s_numSearch;
}

int W3DLightCones::count() { return s_count; }
void W3DLightCones::clear() { s_count = 0; s_numSearch = 0; }
float W3DLightCones::headIntensity() { readEnv(); return s_tune.head; }
float W3DLightCones::searchIntensity() { readEnv(); return s_tune.search; }

bool W3DPostProcess::applyLightCones(IDirect3DSurface8 *target)
{
	readEnv();
	const int n = s_count;
	const int numSearch = s_numSearch;
	W3DLightCones::clear();
	if (n <= 0 || !target || !m_vsFullscreenSM3 || !m_psLightCones || !TheGlobalData || !TheGlobalData->isModernLightCones())
		return false;
	if (!SceneDepthClass::Is_Valid() || SceneDepthClass::Get_Width() != m_sceneWidth || SceneDepthClass::Get_Height() != m_sceneHeight)
		return false;
	LPDIRECT3DDEVICE8 pDev = DX8Wrapper::_Get_D3D_Device8();
	const Vector4 &recon = SceneDepthClass::Get_Reconstruct();
	const float zfar = SceneDepthClass::Get_Far();

	DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_ADDRESSU, D3DTADDRESS_CLAMP);
	DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_ADDRESSV, D3DTADDRESS_CLAMP);
	DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_MINFILTER, D3DTEXF_POINT);
	DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_MAGFILTER, D3DTEXF_POINT);
	DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_MIPFILTER, D3DTEXF_NONE);
	pDev->SetRenderTarget(target, nullptr);
	D3DVIEWPORT8 vp = { 0, 0, (DWORD)m_sceneWidth, (DWORD)m_sceneHeight, 0.0f, 1.0f };
	pDev->SetViewport(&vp);
	pDev->SetTexture(0, SceneDepthClass::Peek_Texture());
	// wet / dusty air scatters more
	const float air = 1.0f + 1.5f * W3DWeather::rain() + 2.0f * W3DWeather::sand() + 0.8f * W3DWeather::snowFall();
	const bool hdr = m_sceneHDR;	// (m_isSceneActive is already false in the post chain)
	const float c0[4] = { recon.X, recon.Y, recon.Z, recon.W };
	const float c1[4] = { zfar, s_tune.scatter * air, s_tune.pool, s_debug > 0 ? 1.0f : 0.0f };
	const float c5[4] = { (float)n, hdr ? 0.0f : 0.12f, 0.0f, 0.0f };
	pDev->SetPixelShaderConstant(0, c0, 1);
	pDev->SetPixelShaderConstant(1, c1, 1);
	setConeCameraRows(pDev, 2);
	pDev->SetPixelShaderConstant(5, c5, 1);
	pDev->SetPixelShaderConstant(6, s_consts[0], n * 3);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_SRCBLEND, D3DBLEND_ONE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_DESTBLEND, s_debug > 0 ? D3DBLEND_ZERO : D3DBLEND_SRCALPHA);
	drawFullscreenSM3(m_psLightCones, m_sceneWidth, m_sceneHeight, true);
	pDev->SetTexture(0, nullptr);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_ALPHABLENDENABLE, FALSE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_COLORWRITEENABLE, 0xF);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_SRCBLEND, D3DBLEND_ONE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_DESTBLEND, D3DBLEND_ZERO);
	static unsigned s_lastLog = 0;
	static bool s_logged = false;
	if (!s_logged)
	{
		s_logged = true;
		fprintf(stderr, "[POST_PROCESS] ModernLightCones: active (%d cones, HDR %d)\n", n, hdr ? 1 : 0);
	}
	if (s_log > 0 && ++s_lastLog % 120 == 0)
		fprintf(stderr, "[LIGHT_CONES] %d cones (%d searchlights)\n", n, numSearch);
	return true;
}
