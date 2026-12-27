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

// GeneralsX @feature dhaap 10/12/2026 ModernGroundBlend (roadmap G2): objects sit in the terrain instead of on it.
// A screen-space pass at the AO split (GroundBlendPS) blends the base of every mesh (buildings, props, trees, units)
// into the ground colour by its height above the terrain, plus a contact darkening at the ground line. The pass reads a
// per-map terrain texture built here once per map: one texel per height-map vertex, a = the vertex height byte (the
// render mesh interpolates the same values), rgb = the ground colour of the cell (tile quadrant average, the same source
// as ModernGroundCover). Client only, no logic effect; off = the pass is not drawn.

#include "W3DDevice/GameClient/W3DPostProcess.h"
#include "W3DDevice/GameClient/W3DShaderBytecode.h"
#include "W3DDevice/GameClient/BaseHeightMap.h"
#include "W3DDevice/GameClient/WorldHeightMap.h"
#include "W3DDevice/GameClient/TileData.h"
#include "Common/GlobalData.h"
#include "Common/MapObject.h"
#include "GameLogic/TerrainLogic.h"
#include "WW3D2/dx8wrapper.h"
#include "WW3D2/scenedepth.h"
#include "WW3D2/sunshadowmap.h"

#include <stdio.h>
#include <stdlib.h>
#include <vector>

namespace
{
struct BlendTune { float strength, contact, unitFactor, bandProps, bandUnits, noiseScale; };

const BlendTune &blendTune()
{
	static BlendTune t = { 0.90f, 0.65f, 0.65f, 13.5f, 3.5f, 9.0f };
	static bool read = false;
	if (!read)
	{
		read = true;
		// dev: GX_GROUNDBLEND=strength,contact,unitFactor,bandProps,bandUnits,noiseScale
		if (const char *e = getenv("GX_GROUNDBLEND"))
			sscanf(e, "%f,%f,%f,%f,%f,%f", &t.strength, &t.contact, &t.unitFactor, &t.bandProps, &t.bandUnits, &t.noiseScale);
	}
	return t;
}

int debugMode()
{
	static int d = -1;
	if (d < 0)
		d = getenv("GX_GROUNDBLEND_DEBUG") ? atoi(getenv("GX_GROUNDBLEND_DEBUG")) : 0;
	return d;
}

void setCameraRows(LPDIRECT3DDEVICE8 pDev, int reg)
{
	const Matrix3D &cam = SceneDepthClass::Get_Camera_Transform();
	const float rows[12] = {
		cam[0][0], cam[0][1], cam[0][2], cam[0][3],
		cam[1][0], cam[1][1], cam[1][2], cam[1][3],
		cam[2][0], cam[2][1], cam[2][2], cam[2][3] };
	pDev->SetPixelShaderConstant(reg, rows, 3);
}

IDirect3DTexture8 *s_terrTex = nullptr;
WorldHeightMap *s_terrMap = nullptr;
int s_terrW = 0, s_terrH = 0, s_terrBorder = 0;
bool s_terrFailed = false;

void releaseTerrainTexture()
{
	if (s_terrTex)
		s_terrTex->Release();
	s_terrTex = nullptr;
	s_terrMap = nullptr;
}

// (Re)build the terrain texture when the map changes. Returns the texture or null.
IDirect3DTexture8 *terrainTexture()
{
	WorldHeightMap *map = TheTerrainRenderObject ? TheTerrainRenderObject->getMap() : nullptr;
	if (map == nullptr)
	{
		releaseTerrainTexture();
		return nullptr;
	}
	if (s_terrTex && s_terrMap == map && s_terrW == map->getXExtent() && s_terrH == map->getYExtent())
		return s_terrTex;
	releaseTerrainTexture();
	if (s_terrFailed)
		return nullptr;
	const int w = map->getXExtent(), h = map->getYExtent();
	if (w < 2 || h < 2)
		return nullptr;
	LPDIRECT3DDEVICE8 pDev = DX8Wrapper::_Get_D3D_Device8();
	if (FAILED(pDev->CreateTexture(w, h, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &s_terrTex)) || s_terrTex == nullptr)
	{
		fprintf(stderr, "[ModernGroundBlend] terrain texture %dx%d failed: off\n", w, h);
		s_terrTex = nullptr;
		s_terrFailed = true;
		return nullptr;
	}
	D3DLOCKED_RECT lr;
	if (FAILED(s_terrTex->LockRect(0, &lr, nullptr, 0)))
	{
		releaseTerrainTexture();
		s_terrFailed = true;
		return nullptr;
	}
	for (int j = 0; j < h; ++j)
	{
		DWORD *row = (DWORD *)((BYTE *)lr.pBits + (size_t)j * lr.Pitch);
		for (int i = 0; i < w; ++i)
		{
			// colour of the cell this vertex starts (the last row / column reuse their neighbour's)
			const int ci = i < w - 1 ? i : w - 2, cj = j < h - 1 ? j : h - 2;
			DWORD rgb = 0x00808080u;
			const Int t = map->getTileNdxGX(ci, cj);
			if (t >= 0)
			{
				if (TileData *td = map->getSourceTileGX((UnsignedInt)(t >> 2)))
				{
					const UnsignedByte *px = td->getRGBDataForWidth(2);	// 2x2, BGRA, row 0 = bottom
					if (px)
					{
						const int qd = ((t >> 1) & 1) * 2 + (t & 1);
						rgb = ((DWORD)px[qd * 4 + 2] << 16) | ((DWORD)px[qd * 4 + 1] << 8) | (DWORD)px[qd * 4 + 0];
					}
				}
			}
			row[i] = ((DWORD)map->getHeight(i, j) << 24) | rgb;
		}
	}
	s_terrTex->UnlockRect(0);
	s_terrMap = map;
	s_terrW = w;
	s_terrH = h;
	s_terrBorder = map->getBorderSizeInline();
	fprintf(stderr, "[ModernGroundBlend] terrain texture %dx%d (border %d)\n", w, h, s_terrBorder);
	return s_terrTex;
}
}

// GeneralsX @feature dhaap 10/12/2026 ModernWeathering: per-map water mask (one texel per height-map vertex, A = water
// surface height byte in the units of the terrain texture, 0 = dry), so screen-space passes can skip meshes seen through
// water (pond / river beds modelled as meshes): changing them shows through the water surface drawn later.
namespace
{
IDirect3DTexture8 *s_waterTex = nullptr;
WorldHeightMap *s_waterMap = nullptr;
bool s_waterFailed = false;

void releaseWaterTexture()
{
	if (s_waterTex)
		s_waterTex->Release();
	s_waterTex = nullptr;
	s_waterMap = nullptr;
}
}

IDirect3DTexture8 *W3DPostProcess_WaterMask(float mapUV[4])
{
	WorldHeightMap *map = TheTerrainRenderObject ? TheTerrainRenderObject->getMap() : nullptr;
	if (map == nullptr || TheTerrainLogic == nullptr)
		return nullptr;
	const int w = map->getXExtent(), h = map->getYExtent();
	const int border = map->getBorderSizeInline();
	mapUV[0] = 1.0f / (MAP_XY_FACTOR * w);
	mapUV[1] = 1.0f / (MAP_XY_FACTOR * h);
	mapUV[2] = (border + 0.5f) / w;
	mapUV[3] = (border + 0.5f) / h;
	if (s_waterTex && s_waterMap == map)
		return s_waterTex;
	releaseWaterTexture();
	if (s_waterFailed || w < 2 || h < 2)
		return nullptr;
	LPDIRECT3DDEVICE8 pDev = DX8Wrapper::_Get_D3D_Device8();
	if (FAILED(pDev->CreateTexture(w, h, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &s_waterTex)) || s_waterTex == nullptr)
	{
		s_waterTex = nullptr;
		s_waterFailed = true;
		return nullptr;
	}
	D3DLOCKED_RECT lr;
	if (FAILED(s_waterTex->LockRect(0, &lr, nullptr, 0)))
	{
		releaseWaterTexture();
		s_waterFailed = true;
		return nullptr;
	}
	int wet = 0;
	for (int j = 0; j < h; ++j)
	{
		DWORD *row = (DWORD *)((BYTE *)lr.pBits + (size_t)j * lr.Pitch);
		for (int i = 0; i < w; ++i)
		{
			Real waterZ = 0.0f;
			DWORD a = 0;
			if (TheTerrainLogic->isUnderwater((i - border) * MAP_XY_FACTOR, (j - border) * MAP_XY_FACTOR, &waterZ))
			{
				const int hb = (int)(waterZ / MAP_HEIGHT_SCALE + 0.5f);
				a = (DWORD)(hb < 1 ? 1 : (hb > 255 ? 255 : hb));
				++wet;
			}
			row[i] = a << 24;
		}
	}
	s_waterTex->UnlockRect(0);
	s_waterMap = map;
	fprintf(stderr, "[ModernWeathering] water mask %dx%d, %d wet vertices\n", w, h, wet);
	return s_waterTex;
}

// GeneralsX @feature dhaap 10/12/2026 ModernWeathering: the same per-map terrain texture (A = vertex height byte)
IDirect3DTexture8 *W3DPostProcess_TerrainHeight(float mapUV[4])
{
	IDirect3DTexture8 *tex = terrainTexture();
	if (tex == nullptr)
		return nullptr;
	mapUV[0] = 1.0f / (MAP_XY_FACTOR * s_terrW);
	mapUV[1] = 1.0f / (MAP_XY_FACTOR * s_terrH);
	mapUV[2] = (s_terrBorder + 0.5f) / s_terrW;
	mapUV[3] = (s_terrBorder + 0.5f) / s_terrH;
	return tex;
}

void W3DPostProcess_ReleaseGroundBlend()
{
	releaseTerrainTexture();
	s_terrFailed = false;
	releaseWaterTexture();
	s_waterFailed = false;
}

bool W3DPostProcess::wantGroundBlend() const
{
	return TheGlobalData && TheGlobalData->isModernGroundBlend() && m_psGroundBlend && TheTerrainRenderObject &&
		TheTerrainRenderObject->getMap() != nullptr;
}

void W3DPostProcess::renderGroundBlend(IDirect3DSurface8 *sceneTarget, IDirect3DSurface8 *sceneDepth)
{
	if (!wantGroundBlend() || !getGBufferTexture() || !m_opaqueTexture)
		return;
	IDirect3DTexture8 *terr = terrainTexture();
	if (terr == nullptr)
		return;
	const BlendTune &t = blendTune();
	LPDIRECT3DDEVICE8 pDev = DX8Wrapper::_Get_D3D_Device8();
	const Vector4 &recon = SceneDepthClass::Get_Reconstruct();
	const float zfar = SceneDepthClass::Get_Far();
	const bool shadows = SunShadowMapClass::Is_Active() && SunShadowMapClass::Peek_Texture() != nullptr;
	const Int tod = (Int)TheGlobalData->m_timeOfDay;
	const GlobalData::TerrainLighting &sun = TheGlobalData->m_terrainLighting[tod][0];
	const bool hdr = isHDRScene();

	for (int stage = 0; stage < 4; ++stage)
	{
		const bool lin = stage == 1 || stage == 3;
		DX8Wrapper::Set_DX8_Texture_Stage_State(stage, D3DTSS_ADDRESSU, D3DTADDRESS_CLAMP);
		DX8Wrapper::Set_DX8_Texture_Stage_State(stage, D3DTSS_ADDRESSV, D3DTADDRESS_CLAMP);
		DX8Wrapper::Set_DX8_Texture_Stage_State(stage, D3DTSS_MINFILTER, lin ? D3DTEXF_LINEAR : D3DTEXF_POINT);
		DX8Wrapper::Set_DX8_Texture_Stage_State(stage, D3DTSS_MAGFILTER, lin ? D3DTEXF_LINEAR : D3DTEXF_POINT);
		DX8Wrapper::Set_DX8_Texture_Stage_State(stage, D3DTSS_MIPFILTER, D3DTEXF_NONE);
	}
	pDev->SetRenderTarget(sceneTarget, sceneDepth);
	D3DVIEWPORT8 vp = { 0, 0, (DWORD)m_sceneWidth, (DWORD)m_sceneHeight, 0.0f, 1.0f };
	pDev->SetViewport(&vp);
	pDev->SetTexture(0, SceneDepthClass::Peek_Texture());
	pDev->SetTexture(1, m_opaqueTexture);
	bindGBufferStage(2);
	pDev->SetTexture(3, terr);
	float waterUV[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
	IDirect3DTexture8 *water = W3DPostProcess_WaterMask(waterUV);
	if (water == nullptr)
		waterUV[0] = 0.0f;
	pDev->SetTexture(4, water);
	DX8Wrapper::Set_DX8_Texture_Stage_State(4, D3DTSS_ADDRESSU, D3DTADDRESS_CLAMP);
	DX8Wrapper::Set_DX8_Texture_Stage_State(4, D3DTSS_ADDRESSV, D3DTADDRESS_CLAMP);
	DX8Wrapper::Set_DX8_Texture_Stage_State(4, D3DTSS_MINFILTER, D3DTEXF_LINEAR);
	DX8Wrapper::Set_DX8_Texture_Stage_State(4, D3DTSS_MAGFILTER, D3DTEXF_LINEAR);
	DX8Wrapper::Set_DX8_Texture_Stage_State(4, D3DTSS_MIPFILTER, D3DTEXF_NONE);
	// receiver constants c2-c9 (zeros without the shadow map: no balance -> neutral scales below)
	if (shadows)
	{
		pDev->SetPixelShaderConstant(2, (const float *)SunShadowMapClass::Get_Receiver_Consts(), 8);
		SunShadowMapClass::Apply_Cloud_Shadow();
		pDev->SetTexture(7, SunShadowMapClass::Peek_Texture());
		DX8Wrapper::Set_DX8_Texture_Stage_State(7, D3DTSS_ADDRESSU, D3DTADDRESS_CLAMP);
		DX8Wrapper::Set_DX8_Texture_Stage_State(7, D3DTSS_ADDRESSV, D3DTADDRESS_CLAMP);
		DX8Wrapper::Set_DX8_Texture_Stage_State(7, D3DTSS_MINFILTER, D3DTEXF_POINT);
		DX8Wrapper::Set_DX8_Texture_Stage_State(7, D3DTSS_MAGFILTER, D3DTEXF_POINT);
		DX8Wrapper::Set_DX8_Texture_Stage_State(7, D3DTSS_MIPFILTER, D3DTEXF_NONE);
	}
	else
	{
		Vector3 toSun(-sun.lightPos.x, -sun.lightPos.y, -sun.lightPos.z);
		toSun.Normalize();
		const float c3[4] = { toSun.X, toSun.Y, toSun.Z, 0.0f };
		const float one[4] = { 1.0f, 1.0f, 1.0f, 0.0f };
		pDev->SetPixelShaderConstant(3, c3, 1);
		pDev->SetPixelShaderConstant(8, one, 1);
		pDev->SetPixelShaderConstant(9, one, 1);
	}
	const int debug = debugMode() ? 1 : 0;
	const float c0[4] = { recon.X, recon.Y, recon.Z, recon.W };
	const float c1[4] = { zfar, hdr ? 1.0f : 0.0f, (float)debug, shadows ? 1.0f : 0.0f };
	const float c14[4] = { sun.diffuse.red, sun.diffuse.green, sun.diffuse.blue, 0.0f };
	const float c15[4] = { sun.ambient.red, sun.ambient.green, sun.ambient.blue, 0.0f };
	// world xy -> texel centre of the height-map vertex: vertex i sits at (i - border) * MAP_XY_FACTOR
	const float c16[4] = { 1.0f / (MAP_XY_FACTOR * s_terrW), 1.0f / (MAP_XY_FACTOR * s_terrH),
		(s_terrBorder + 0.5f) / s_terrW, (s_terrBorder + 0.5f) / s_terrH };
	const float c17[4] = { 255.0f * MAP_HEIGHT_SCALE, t.bandProps, t.bandUnits, t.noiseScale };
	const float c18[4] = { t.strength, t.contact, t.unitFactor, 0.0f };
	pDev->SetPixelShaderConstant(0, c0, 1);
	pDev->SetPixelShaderConstant(1, c1, 1);
	setCameraRows(pDev, 10);
	float gp[4];
	getGBufferParams(gp);
	pDev->SetPixelShaderConstant(13, gp, 1);
	pDev->SetPixelShaderConstant(14, c14, 1);
	pDev->SetPixelShaderConstant(15, c15, 1);
	pDev->SetPixelShaderConstant(16, c16, 1);
	pDev->SetPixelShaderConstant(17, c17, 1);
	pDev->SetPixelShaderConstant(18, c18, 1);
	pDev->SetPixelShaderConstant(19, waterUV, 1);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_SRCBLEND, D3DBLEND_ONE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_DESTBLEND, D3DBLEND_SRCALPHA);
	drawFullscreenSM3(m_psGroundBlend, m_sceneWidth, m_sceneHeight, debug == 0,
		D3DCOLORWRITEENABLE_RED | D3DCOLORWRITEENABLE_GREEN | D3DCOLORWRITEENABLE_BLUE);
	for (int stage = 0; stage < 9; ++stage)
		pDev->SetTexture(stage, nullptr);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_ALPHABLENDENABLE, FALSE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_SRCBLEND, D3DBLEND_ONE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_DESTBLEND, D3DBLEND_ZERO);
	static bool s_logged = false;
	if (!s_logged)
	{
		s_logged = true;
		fprintf(stderr, "[POST_PROCESS] ModernGroundBlend active (shadow map %d, HDR %d)\n", shadows ? 1 : 0, hdr ? 1 : 0);
	}
}
