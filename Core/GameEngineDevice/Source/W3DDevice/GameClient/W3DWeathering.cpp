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

// GeneralsX @feature dhaap 10/12/2026 ModernWeathering (roadmap G4): buildings and props that are not painted boxes.
// One screen-space pass at the AO split (WeatheringPS, after ModernGroundBlend): edge wear / crease grime from the
// curvature of the depth + G-buffer normals, rain streaks below ledges, sills, roof edges and recesses (a short search up
// the wall in world z), a per-building grime level from low-frequency world noise. 2x modulate, so worn edges can
// lighten. Units, the terrain and the ground cover are left alone. Client only; off = the pass is not drawn.

#include "W3DDevice/GameClient/W3DPostProcess.h"
#include "W3DDevice/GameClient/W3DShaderBytecode.h"
#include "Common/GlobalData.h"
#include "Common/MapObject.h"
#include "WW3D2/dx8wrapper.h"
#include "WW3D2/scenedepth.h"

#include <stdio.h>
#include <stdlib.h>

namespace
{
struct WeatherTune { float wear, crease, streak, streakLen, variation; };

const WeatherTune &weatherTune()
{
	static WeatherTune t = { 0.16f, 1.00f, 1.00f, 16.0f, 0.9f };
	static bool read = false;
	if (!read)
	{
		read = true;
		// dev: GX_WEATHERING=wear,crease,streak,streakLength,variation
		if (const char *e = getenv("GX_WEATHERING"))
			sscanf(e, "%f,%f,%f,%f,%f", &t.wear, &t.crease, &t.streak, &t.streakLen, &t.variation);
	}
	return t;
}

void setCameraRowsW(LPDIRECT3DDEVICE8 pDev, int reg)
{
	const Matrix3D &cam = SceneDepthClass::Get_Camera_Transform();
	const float rows[12] = {
		cam[0][0], cam[0][1], cam[0][2], cam[0][3],
		cam[1][0], cam[1][1], cam[1][2], cam[1][3],
		cam[2][0], cam[2][1], cam[2][2], cam[2][3] };
	pDev->SetPixelShaderConstant(reg, rows, 3);
}
}

bool W3DPostProcess::wantWeathering() const
{
	return TheGlobalData && TheGlobalData->isModernWeathering() && m_psWeathering;
}

void W3DPostProcess::renderWeathering(IDirect3DSurface8 *sceneTarget, IDirect3DSurface8 *sceneDepth)
{
	if (!wantWeathering() || !getGBufferTexture() || !m_opaqueTexture)
		return;
	static int s_debug = -1;
	if (s_debug < 0)
		s_debug = getenv("GX_WEATHERING_DEBUG") ? atoi(getenv("GX_WEATHERING_DEBUG")) : 0;
	const WeatherTune &t = weatherTune();
	LPDIRECT3DDEVICE8 pDev = DX8Wrapper::_Get_D3D_Device8();
	const Vector4 &recon = SceneDepthClass::Get_Reconstruct();
	const float zfar = SceneDepthClass::Get_Far();

	for (int stage = 0; stage < 3; ++stage)
	{
		DX8Wrapper::Set_DX8_Texture_Stage_State(stage, D3DTSS_ADDRESSU, D3DTADDRESS_CLAMP);
		DX8Wrapper::Set_DX8_Texture_Stage_State(stage, D3DTSS_ADDRESSV, D3DTADDRESS_CLAMP);
		DX8Wrapper::Set_DX8_Texture_Stage_State(stage, D3DTSS_MINFILTER, D3DTEXF_POINT);
		DX8Wrapper::Set_DX8_Texture_Stage_State(stage, D3DTSS_MAGFILTER, D3DTEXF_POINT);
		DX8Wrapper::Set_DX8_Texture_Stage_State(stage, D3DTSS_MIPFILTER, D3DTEXF_NONE);
	}
	pDev->SetRenderTarget(sceneTarget, sceneDepth);
	D3DVIEWPORT8 vp = { 0, 0, (DWORD)m_sceneWidth, (DWORD)m_sceneHeight, 0.0f, 1.0f };
	pDev->SetViewport(&vp);
	pDev->SetTexture(0, SceneDepthClass::Peek_Texture());
	// s1: water mask (linear: the shore edge stays smooth); without it every mesh pixel counts as dry
	float waterUV[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
	IDirect3DTexture8 *water = W3DPostProcess_WaterMask(waterUV);
	pDev->SetTexture(1, water);
	DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_MINFILTER, D3DTEXF_LINEAR);
	DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_MAGFILTER, D3DTEXF_LINEAR);
	bindGBufferStage(2);
	pDev->SetTexture(3, m_opaqueTexture);
	// s4: terrain height (vertical grime gradient by height above the ground)
	float terrUV[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
	IDirect3DTexture8 *terr = W3DPostProcess_TerrainHeight(terrUV);
	pDev->SetTexture(4, terr);
	DX8Wrapper::Set_DX8_Texture_Stage_State(4, D3DTSS_ADDRESSU, D3DTADDRESS_CLAMP);
	DX8Wrapper::Set_DX8_Texture_Stage_State(4, D3DTSS_ADDRESSV, D3DTADDRESS_CLAMP);
	DX8Wrapper::Set_DX8_Texture_Stage_State(4, D3DTSS_MINFILTER, D3DTEXF_LINEAR);
	DX8Wrapper::Set_DX8_Texture_Stage_State(4, D3DTSS_MAGFILTER, D3DTEXF_LINEAR);
	DX8Wrapper::Set_DX8_Texture_Stage_State(4, D3DTSS_MIPFILTER, D3DTEXF_NONE);
	DX8Wrapper::Set_DX8_Texture_Stage_State(3, D3DTSS_ADDRESSU, D3DTADDRESS_CLAMP);
	DX8Wrapper::Set_DX8_Texture_Stage_State(3, D3DTSS_ADDRESSV, D3DTADDRESS_CLAMP);
	DX8Wrapper::Set_DX8_Texture_Stage_State(3, D3DTSS_MINFILTER, D3DTEXF_POINT);
	DX8Wrapper::Set_DX8_Texture_Stage_State(3, D3DTSS_MAGFILTER, D3DTEXF_POINT);
	DX8Wrapper::Set_DX8_Texture_Stage_State(3, D3DTSS_MIPFILTER, D3DTEXF_NONE);
	const float c0[4] = { recon.X, recon.Y, recon.Z, recon.W };
	const float c1[4] = { zfar, 1.0f / (float)m_sceneWidth, 1.0f / (float)m_sceneHeight, s_debug ? 1.0f : 0.0f };
	const float c14[4] = { t.wear, t.crease, t.streak, t.streakLen };
	const float c15[4] = { t.variation, water ? 255.0f * MAP_HEIGHT_SCALE : 0.0f, 255.0f * MAP_HEIGHT_SCALE, 0.0f };
	pDev->SetPixelShaderConstant(0, c0, 1);
	pDev->SetPixelShaderConstant(1, c1, 1);
	setCameraRowsW(pDev, 10);
	float gp[4];
	getGBufferParams(gp);
	pDev->SetPixelShaderConstant(13, gp, 1);
	pDev->SetPixelShaderConstant(14, c14, 1);
	pDev->SetPixelShaderConstant(15, c15, 1);
	pDev->SetPixelShaderConstant(16, waterUV, 1);
	if (terr == nullptr)
		terrUV[0] = 0.0f;
	pDev->SetPixelShaderConstant(17, terrUV, 1);
	// 2x modulate: dst * src + src * dst = dst * 2 src (the shader returns factor / 2)
	DX8Wrapper::Set_DX8_Render_State(D3DRS_SRCBLEND, D3DBLEND_DESTCOLOR);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_DESTBLEND, D3DBLEND_SRCCOLOR);
	drawFullscreenSM3(m_psWeathering, m_sceneWidth, m_sceneHeight, s_debug == 0,
		D3DCOLORWRITEENABLE_RED | D3DCOLORWRITEENABLE_GREEN | D3DCOLORWRITEENABLE_BLUE);
	for (int stage = 0; stage < 5; ++stage)
		pDev->SetTexture(stage, nullptr);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_ALPHABLENDENABLE, FALSE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_SRCBLEND, D3DBLEND_ONE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_DESTBLEND, D3DBLEND_ZERO);
	static bool s_logged = false;
	if (!s_logged)
	{
		s_logged = true;
		fprintf(stderr, "[POST_PROCESS] ModernWeathering active\n");
	}
}
