/*
**	Command & Conquer Generals Zero Hour(tm)
**	Copyright 2026 TheSuperHackers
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

#include "W3DDevice/GameClient/W3DScorch.h"
#include "Common/GraphicsMaster.h"	// GeneralsX @feature dhaap 24/12/2026 GraphicsMaster: classic / modern view

#include "Common/GameMemory.h"
#include "Common/GameType.h"
#include "Common/GlobalData.h"
#include "Common/MapObject.h"
#include "W3DDevice/GameClient/TerrainTex.h"
#include "W3DDevice/GameClient/WorldHeightMap.h"
#include "WW3D2/dx8wrapper.h"
#include "W3DDevice/GameClient/W3DShaderManager.h"
#include "WW3D2/sunshadowmap.h"	// GeneralsX @feature dhaap 29/11/2026 scorches receive the sun shadow
#include "WW3D2/surfaceclass.h"	// GeneralsX @feature dhaap 11/12/2026 ModernCraters
#include "WW3D2/texture.h"
#include "WW3D2/shaderprogram.h"	// GeneralsX @feature dhaap 12/12/2026 ModernCraters per-pixel lighting
#include "W3DDevice/GameClient/W3DShaderBytecode.h"
#include <algorithm>
#include <vector>
#include "W3DDevice/GameClient/W3DTerrainRefine.h"	// GeneralsX @bugfix dhaap 12/12/2026 craters on the refined terrain
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

// GeneralsX @feature dhaap 11/12/2026 ModernCraters ------------------------------------------------------------------
namespace
{
	enum { CRATER_TEX = 256, CRATER_CELL = 128 };
	// Tuning (GX_CRATERS=minRadius,sizeScale,deepRadius,strength,burnAlpha,burnSize): scorches from this radius up get a crater; the crater decal
	// is sizeScale x the scorch radius (ejecta reach past the burn); from deepRadius the deep bowl; strength scales the relief.
	Real s_craterMin = 14.0f, s_craterScale = 0.6f, s_craterDeep = 32.0f, s_craterStrength = 1.0f, s_craterBurn = 0.10f, s_craterBurnSize = 0.35f;
	Int s_craterLog = -1;

	void craterEnv()
	{
		if (s_craterLog >= 0)
			return;
		const char *l = getenv("GX_CRATERS_LOG");
		s_craterLog = (l && *l == '1') ? 1 : 0;
		if (const char *e = getenv("GX_CRATERS"))
			sscanf(e, "%f,%f,%f,%f,%f,%f", &s_craterMin, &s_craterScale, &s_craterDeep, &s_craterStrength, &s_craterBurn, &s_craterBurnSize);
	}

	unsigned int craterHash(int x, int y, unsigned int seed)
	{
		unsigned int h = (unsigned int)x * 374761393u + (unsigned int)y * 668265263u + seed * 2246822519u;
		h = (h ^ (h >> 13)) * 1274126177u;
		return h ^ (h >> 16);
	}
	float craterRand(int x, int y, unsigned int seed) { return (float)(craterHash(x, y, seed) & 0xFFFFu) / 65535.0f; }

	float valueNoise(float x, float y, unsigned int seed)
	{
		const int ix = (int)floorf(x), iy = (int)floorf(y);
		const float fx = x - ix, fy = y - iy;
		const float ux = fx * fx * (3.0f - 2.0f * fx), uy = fy * fy * (3.0f - 2.0f * fy);
		const float a = craterRand(ix, iy, seed), b = craterRand(ix + 1, iy, seed);
		const float c = craterRand(ix, iy + 1, seed), d = craterRand(ix + 1, iy + 1, seed);
		return (a + (b - a) * ux) + ((c + (d - c) * ux) - (a + (b - a) * ux)) * uy;
	}

	float smooth01(float e0, float e1, float x)
	{
		float t = (x - e0) / (e1 - e0);
		t = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
		return t * t * (3.0f - 2.0f * t);
	}

	// GeneralsX @feature dhaap 12/12/2026 relief texture only (bakeCraterRelief): a wider, lower rim ridge (lit per pixel, the
	// stock 0.10 width gave a steep outer slope that read as a hard pale band); the baked fallback keeps 1 / 1
	float s_rimWidth = 1.0f, s_rimScale = 1.0f;

	/// relief of one crater shape at p (cell coords, -1..1 = decal edge): paraboloid bowl, raised rim, ejecta blanket,
	/// scattered debris; the outline is irregular. Returns height in units of the bowl depth (-1 = bottom) and the AO term.
	float craterHeight(float px, float py, unsigned int seed, float &bowl)
	{
		const float r = sqrtf(px * px + py * py);
		const float a = atan2f(py, px);
		const float s = (float)(seed % 7u);
		const float rr = r * (1.0f + 0.06f * sinf(3.0f * a + s) + 0.04f * sinf(5.0f * a + 2.0f * s)
			+ 0.14f * (valueNoise(px * 3.0f + 7.0f, py * 3.0f + 3.0f, seed) - 0.5f) + 0.07f * (valueNoise(px * 7.0f, py * 7.0f, seed + 3u) - 0.5f));
		const float bowlR = 0.52f, rimR = 0.60f;
		float h = 0.0f;
		bowl = 0.0f;
		if (rr < bowlR)
		{
			const float q = rr / bowlR;
			bowl = 1.0f - q * q;
			if (s_rimWidth != 1.0f)	// relief bake: zero slope at the bowl edge (cosine profile), the per-pixel sun shows no crease
				h = -0.5f * (1.0f + cosf(3.14159265f * q));
			else
				h = -bowl * (0.35f + 0.65f * bowl);	// the wall eases into the rim (no crease at the bowl edge)
		}
		h += 0.36f * s_rimScale * expf(-((rr - rimR) / (0.10f * s_rimWidth)) * ((rr - rimR) / (0.10f * s_rimWidth)));
		h += 0.10f * expf(-((rr - 0.74f) / 0.14f) * ((rr - 0.74f) / 0.14f)) * (0.5f + valueNoise(px * 7.0f, py * 7.0f, seed + 11u));
		// debris: clods on a jittered grid, denser near the rim
		const float g = 22.0f;
		const int cx = (int)floorf((px + 1.0f) * 0.5f * g), cy = (int)floorf((py + 1.0f) * 0.5f * g);
		for (int oy = -1; oy <= 1; ++oy)
			for (int ox = -1; ox <= 1; ++ox)
			{
				const int gx = cx + ox, gy = cy + oy;
				if (craterRand(gx, gy, seed + 31u) > 0.85f)
					continue;
				const float dxc = ((gx + craterRand(gx, gy, seed + 37u)) / g) * 2.0f - 1.0f;
				const float dyc = ((gy + craterRand(gx, gy, seed + 41u)) / g) * 2.0f - 1.0f;
				const float dr = sqrtf(dxc * dxc + dyc * dyc);
				if (dr < 0.50f || dr > 0.96f)
					continue;
				const float size = 0.014f + 0.034f * craterRand(gx, gy, seed + 43u) * craterRand(gx, gy, seed + 47u);
				const float d2 = ((px - dxc) * (px - dxc) + (py - dyc) * (py - dyc)) / (size * size);
				if (d2 < 1.0f)
					h += 0.20f * (1.0f - d2) * (1.0f - (dr - 0.5f) / 0.5f * 0.6f);
			}
		return h * smooth01(1.0f, 0.70f, rr);
	}
}

// Crater lighting texture: 2 x 2 cells (row 0 shallow, row 1 deep; two outline / debris seeds). Each texel is half the factor
// the crater relief changes the sunlit terrain by (D3DBLEND_DESTCOLOR / SRCCOLOR = 2 x src x dst: 0.5 = unchanged): the sun
// term with the relief normal over the flat one, plus soft occlusion in the bowl. The edges and corners are exactly 0.5.
class CraterTextureClass : public TextureClass
{
	W3DMPO_CODE(CraterTextureClass)
protected:
	virtual void Apply(unsigned int stage) override
	{
		TextureClass::Apply(stage);
		DX8Wrapper::Set_DX8_Texture_Stage_State(stage, D3DTSS_MINFILTER, D3DTEXF_LINEAR);
		DX8Wrapper::Set_DX8_Texture_Stage_State(stage, D3DTSS_MAGFILTER, D3DTEXF_LINEAR);
		DX8Wrapper::Set_DX8_Texture_Stage_State(stage, D3DTSS_MIPFILTER, D3DTEXF_NONE);
		DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_DISABLE);
		DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_ADDRESSU, D3DTADDRESS_CLAMP);
		DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_ADDRESSV, D3DTADDRESS_CLAMP);
		DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
		DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
		DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
		DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
		DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_TEXCOORDINDEX, 0);
		DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_COLOROP, D3DTOP_DISABLE);
		DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_ALPHAOP, D3DTOP_DISABLE);
		DX8Wrapper::Set_DX8_Render_State(D3DRS_ALPHABLENDENABLE, TRUE);
		DX8Wrapper::Set_DX8_Render_State(D3DRS_SRCBLEND, D3DBLEND_DESTCOLOR);
		DX8Wrapper::Set_DX8_Render_State(D3DRS_DESTBLEND, D3DBLEND_SRCCOLOR);
		DX8Wrapper::Set_DX8_Render_State(D3DRS_FOGENABLE, FALSE);	// fog colour must not be multiplied in
	}
public:
	CraterTextureClass() : TextureClass(CRATER_TEX, CRATER_TEX, WW3D_FORMAT_A8R8G8B8, MIP_LEVELS_1) {}
};

W3DScorch::W3DScorch(bool deduplicateScorches)
  : m_vertexScorch(nullptr)
  , m_indexScorch(nullptr)
  , m_scorchTexture(nullptr)
  , m_curNumScorchVertices(0)
  , m_curNumScorchIndices(0)
  , m_needBufferRecompute(true)
  , m_deduplicateScorches(deduplicateScorches)
  , m_vertexCrater(nullptr)	// GeneralsX @feature dhaap 11/12/2026 ModernCraters
  , m_indexCrater(nullptr)
  , m_craterTexture(nullptr)
  , m_curNumCraterVertices(0)
  , m_curNumCraterIndices(0)
  , m_needCraterRecompute(true)
  , m_craterSunDir(0.0f, 0.0f, 0.0f)
  , m_craterRelief(nullptr)	// GeneralsX @feature dhaap 12/12/2026 ModernCraters per-pixel lighting
  , m_craterVertsSM3(false)
{}

W3DScorch::~W3DScorch() { freeBuffers(); }

void W3DScorch::allocateBuffers()
{
	freeBuffers();
	m_vertexScorch = NEW_REF(DX8VertexBufferClass, (DX8_FVF_XYZDUV1, MAX_SCORCH_VERTEX, DX8VertexBufferClass::USAGE_DEFAULT));
	m_indexScorch = NEW_REF(DX8IndexBufferClass, (MAX_SCORCH_INDEX));
	m_scorchTexture = NEW ScorchTextureClass;
	invalidateBuffers();
}

void W3DScorch::freeBuffers()
{
	REF_PTR_RELEASE(m_vertexScorch);
	REF_PTR_RELEASE(m_indexScorch);
	REF_PTR_RELEASE(m_scorchTexture);
	REF_PTR_RELEASE(m_vertexCrater);	// GeneralsX @feature dhaap 11/12/2026 ModernCraters (created on first use)
	REF_PTR_RELEASE(m_indexCrater);
	REF_PTR_RELEASE(m_craterTexture);
	REF_PTR_RELEASE(m_craterRelief);	// GeneralsX @feature dhaap 12/12/2026 ModernCraters per-pixel lighting
	m_craterSunDir.Set(0.0f, 0.0f, 0.0f);
	m_needCraterRecompute = true;
}

// GeneralsX @bugfix dhaap 28/12/2026 see scorchLift()
static std::vector<float> s_lift;	// < 0 = not known yet
static const void *s_liftMap = nullptr;

void W3DScorch::clearAllScorches()
{
	s_liftMap = nullptr;
	m_scorches.clear();
	m_craters.clear();	// GeneralsX @feature dhaap 11/12/2026 ModernCraters
	invalidateBuffers();
}

void W3DScorch::keepScorches(Bool restore)
{
	if (!restore)
	{
		m_keptScorches = m_scorches;
		m_keptCraters = m_craters;
		return;
	}
	m_scorches.swap(m_keptScorches);
	m_craters.swap(m_keptCraters);
	m_keptScorches.clear();
	m_keptCraters.clear();
	invalidateBuffers();
}

void W3DScorch::invalidateBuffers()
{
	m_needBufferRecompute = true;
	m_needCraterRecompute = true;	// GeneralsX @feature dhaap 11/12/2026 ModernCraters
	m_curNumScorchVertices = 0;
	m_curNumScorchIndices = 0;
}

void W3DScorch::invalidateTexture()
{
	if (m_scorchTexture)
	{
		m_scorchTexture->Invalidate();
	}
}

Real W3DScorch::s_burnOnlyStock = -1.0f;

void W3DScorch::addScorch(Vector3 location, Real radius, Scorches type)
{
	const Bool burnOnly = s_burnOnlyStock >= 0.0f;	// GeneralsX @feature dhaap 27/12/2026 fuel-air blast: burnt ground, no crater
	// GeneralsX @feature dhaap 11/12/2026 ModernCraters: big gameplay blasts also leave a crater (small arms / small
	// rockets only scorch). Radius before the ModernBattleDamage widening below.
	Bool cratered = false;
	const Real stockRadius = burnOnly ? s_burnOnlyStock : (GraphicsMaster::stockScorchRadius() >= 0.0f ? GraphicsMaster::stockScorchRadius() : radius);	// GeneralsX @feature dhaap 24/12/2026 GraphicsMaster: the classic view draws this one
	// GeneralsX @feature dhaap 24/12/2026 GraphicsMaster: recorded under the classic view too (drawn when modern is back)
	if (!burnOnly && m_deduplicateScorches && TheGlobalData != nullptr && GraphicsMaster::userModern(TheGlobalData->m_modernCraters))
	{
		cratered = addCrater(location, radius);
		if (cratered)
			radius *= s_craterBurnSize;	// the burn mark sits in the bowl and rim, the ejecta stay sand coloured
	}
	// GeneralsX @feature dhaap 08/12/2026 ModernBattleDamage: big blasts leave a wider burn mark (gameplay scorches only, not the
	// map's static ones). Small scorches are unchanged; from radius 12 up the mark grows smoothly to +40 % at radius 40+.
	// Scorches already stay until evicted (MAX_SCORCH_MARKS), so lifetime needs no change. Visual only.
	if (m_deduplicateScorches && TheGlobalData != nullptr && GraphicsMaster::userModern(TheGlobalData->m_modernBattleDamage) && radius > 12.0f && !cratered && !burnOnly)
	{
		Real t = (radius - 12.0f) / 28.0f;
		t = (t > 1.0f) ? 1.0f : t;
		radius *= 1.0f + 0.4f * t * t * (3.0f - 2.0f * t);
	}
	TScorch scorch;
	scorch.location = location;
	scorch.radius = radius;
	scorch.stockRadius = stockRadius;
	scorch.overCrater = cratered;
	if (type >= 0 && (Int)type < SCORCH_MARKS_IN_TEXTURE)
		scorch.scorchType = type;
	else
		scorch.scorchType = SCORCH_1;

	if (m_deduplicateScorches)
	{
		if (TScorch *same = findDuplicate(scorch))
		{
			// GeneralsX @bugfix dhaap 28/12/2026 the mark already there may be a modern-only one: the classic view shows the larger original
			if (same->stockRadius < scorch.stockRadius)
			{
				same->stockRadius = scorch.stockRadius;
				invalidateBuffers();
			}
			return;
		}
	}

	if ((Int)m_scorches.size() >= MAX_SCORCH_MARKS)
	{
		m_scorches.pop_front();
	}
	m_scorches.push_back(scorch);

	invalidateBuffers();
}

W3DScorch::TScorch *W3DScorch::findDuplicate(const TScorch& scorch)
{
	const Real limit = scorch.radius / 4;
	for (std::deque<TScorch>::iterator it = m_scorches.begin(); it != m_scorches.end(); ++it)
	{
		if (it->scorchType == scorch.scorchType &&
		    fabsf(scorch.location.X - it->location.X) < limit &&
		    fabsf(scorch.location.Y - it->location.Y) < limit &&
		    fabsf(scorch.radius - it->radius) < limit)
		{
			return &*it;
		}
	}
	return nullptr;
}

void W3DScorch::drawScorches(WorldHeightMap& map)
{
	updateScorches(map);
	if (m_curNumScorchIndices == 0)
	{
		drawCraters(map);	// GeneralsX @feature dhaap 11/12/2026 ModernCraters
		return;
	}
	DX8Wrapper::Set_Index_Buffer(m_indexScorch, 0);
	DX8Wrapper::Set_Vertex_Buffer(m_vertexScorch);
	DX8Wrapper::Set_Shader(ShaderClass::_PresetAlphaShader);

	DX8Wrapper::Set_Texture(0, m_scorchTexture);
	DX8Wrapper::Draw_Triangles(0, m_curNumScorchIndices / 3, 0, m_curNumScorchVertices);
	drawCraters(map);	// GeneralsX @feature dhaap 11/12/2026 ModernCraters: the relief shading multiplies over the burn mark too

	// GeneralsX @feature dhaap 29/11/2026 scorch marks receive the sun shadow + SunStrength balance (same modulate
	// pass as roads; the scorch texture alpha weights it, so the terrain around a scorch is not darkened twice).
	if (SunShadowMapClass::Is_Active())
	{
		W3DShaderManager::drawSunShadowModulate(m_scorchTexture, DX8_FVF_XYZDUV1, 0, m_curNumScorchIndices / 3, 0, m_curNumScorchVertices);
	}
}

// GeneralsX @bugfix dhaap 12/12/2026 ModernCraters: the crater grid has half-cell spacing and lies on the higher of the
// coarse surface and the ModernTerrainMesh Catmull-Rom surface (+ a small lift). On the coarse cell grid alone the refined
// terrain (up to ~1-3 units above it on curved ground) hid whole cells of the crater from the depth test: hard-edged
// unshaded patches inside the crater.
namespace
{
	Real craterCoarseHeight(WorldHeightMap &map, Int i, Int j)
	{
		const Int b = map.getBorderSizeInline();
		i = i < -b ? -b : (i > map.getXExtent() - b - 1 ? map.getXExtent() - b - 1 : i);
		j = j < -b ? -b : (j > map.getYExtent() - b - 1 ? map.getYExtent() - b - 1 : j);
		return map.getDataPtr()[(i + b) + (j + b) * map.getXExtent()] * MAP_HEIGHT_SCALE;
	}
	/// surface height at half-cell grid point (a, b) = (2 i, 2 j) + {0, 1}: never below either triangle of the coarse cell
	/// nor below the refined surface
	Real craterSurfaceHeight(WorldHeightMap &map, Int a, Int b)
	{
		const Int i = a >> 1, j = b >> 1;	// arithmetic shift: floor for negative border indices
		const Bool hx = (a & 1) != 0, hy = (b & 1) != 0;
		Real h;
		if (!hx && !hy)
			h = craterCoarseHeight(map, i, j);
		else if (hx && !hy)
			h = 0.5f * (craterCoarseHeight(map, i, j) + craterCoarseHeight(map, i + 1, j));
		else if (!hx && hy)
			h = 0.5f * (craterCoarseHeight(map, i, j) + craterCoarseHeight(map, i, j + 1));
		else
		{
			const Real d0 = 0.5f * (craterCoarseHeight(map, i, j) + craterCoarseHeight(map, i + 1, j + 1));
			const Real d1 = 0.5f * (craterCoarseHeight(map, i + 1, j) + craterCoarseHeight(map, i, j + 1));
			h = d0 > d1 ? d0 : d1;
		}
		if (TheGlobalData != nullptr && TheGlobalData->isModernTerrainMesh() && (hx || hy))
		{
			const Real border = (Real)map.getBorderSizeInline();
			const Real hs = TerrainRefine::smoothHeight(&map, a * 0.5f + border, b * 0.5f + border);
			h = hs > h ? hs : h;
		}
		return h + 0.15f;
	}

	/// GeneralsX @bugfix dhaap 28/12/2026 how far a burn mark has to be lifted at a map vertex: the marks lie on the coarse grid, and between its
	/// vertices the ModernTerrainMesh surface came through them as bright unburnt patches. Kept per vertex: every new mark
	/// writes all of them again.
	Real scorchLift(WorldHeightMap &map, Int i, Int j)
	{
		if (GraphicsMaster::isClassic() || TheGlobalData == nullptr || !TheGlobalData->isModernTerrainMesh())
			return 0.0f;
		const Int w = map.getXExtent(), h = map.getYExtent(), b = map.getBorderSizeInline();
		if (s_liftMap != map.getDataPtr() || s_lift.size() != (size_t)w * h)
		{
			s_liftMap = map.getDataPtr();
			s_lift.assign((size_t)w * h, -1.0f);
		}
		const Int x = i + b, y = j + b;
		if (x < 0 || y < 0 || x >= w || y >= h)
			return 0.0f;
		float &lift = s_lift[(size_t)y * w + x];
		if (lift < 0.0f)
		{
			lift = 0.0f;
			for (Int dj = -1; dj <= 1; ++dj)
				for (Int di = -1; di <= 1; ++di)
				{
					if (di == 0 && dj == 0)
						continue;
					const Real across = 0.5f * (craterCoarseHeight(map, i, j) + craterCoarseHeight(map, i + di, j + dj));
					Real flat = across;	// the mark at that point; the cell may be split along either diagonal
					if (di != 0 && dj != 0)
						flat = std::min(across, 0.5f * (craterCoarseHeight(map, i + di, j) + craterCoarseHeight(map, i, j + dj)));
					lift = std::max(lift, (float)(craterSurfaceHeight(map, 2 * i + di, 2 * j + dj) - flat));
				}
		}
		return lift;
	}
}

static Real getMapHeight(WorldHeightMap& map, Int x, Int y)
{
	x += map.getBorderSizeInline();
	y += map.getBorderSizeInline();
	return map.getDataPtr()[x + y * map.getXExtent()] * MAP_HEIGHT_SCALE;
}

void W3DScorch::updateScorches(WorldHeightMap& map)
{
	if (m_builtClassic != GraphicsMaster::isClassic())	// GeneralsX @feature dhaap 24/12/2026 GraphicsMaster
	{
		m_builtClassic = GraphicsMaster::isClassic();
		m_needBufferRecompute = true;
	}
	if (!m_needBufferRecompute || m_scorches.empty() || !m_indexScorch || !m_vertexScorch)
	{
		return;
	}

	m_needBufferRecompute = false;
	m_curNumScorchVertices = 0;
	m_curNumScorchIndices = 0;

	DX8IndexBufferClass::WriteLockClass lockIdxBuffer(m_indexScorch);
	UnsignedShort* ib = lockIdxBuffer.Get_Index_Array();

	DX8VertexBufferClass::WriteLockClass lockVtxBuffer(m_vertexScorch);
	VertexFormatXYZDUV1* vb = (VertexFormatXYZDUV1*)lockVtxBuffer.Get_Vertex_Array();

	Real shadeR = (TheGlobalData->m_terrainAmbient[0].red + TheGlobalData->m_terrainDiffuse[0].red) / 2.0f;
	Real shadeG = (TheGlobalData->m_terrainAmbient[0].green + TheGlobalData->m_terrainDiffuse[0].green) / 2.0f;
	Real shadeB = (TheGlobalData->m_terrainAmbient[0].blue + TheGlobalData->m_terrainDiffuse[0].blue) / 2.0f;
	UnsignedInt diffuse = DX8Wrapper::Convert_Color_Clamp(Vector4(shadeR, shadeG, shadeB, 1.0f));

	// TheSuperHackers @info Scorches are written in reverse order to ensure that the last added scorches fit in the buffers.
	for (std::deque<TScorch>::reverse_iterator it = m_scorches.rbegin(); it != m_scorches.rend(); ++it)
	{
		// GeneralsX @feature dhaap 11/12/2026 ModernCraters: a burn mark over a crater is thinner (60 %), so the relief reads through it
		craterEnv();
		const Bool overCrater = it->overCrater && TheGlobalData->isModernCraters();
		const UnsignedInt burnAlpha = (UnsignedInt)(s_craterBurn * 255.0f + 0.5f) & 0xFFu;
		if (writeScorchToBuffer(*it, map, overCrater ? ((diffuse & 0x00FFFFFFu) | (burnAlpha << 24)) : diffuse,
		                        vb + m_curNumScorchVertices, ib + m_curNumScorchIndices) == SCORCH_BUFFER_FULL)
		{
			return;
		}
	}
}

W3DScorch::WriteScorchResult W3DScorch::writeScorchToBuffer(const TScorch& scorch, WorldHeightMap& map,
                                                          UnsignedInt diffuse, VertexFormatXYZDUV1* curVb,
                                                          UnsignedShort* curIb)
{
	Real radius = GraphicsMaster::isClassic() ? scorch.stockRadius : scorch.radius;	// GeneralsX @feature dhaap 24/12/2026 GraphicsMaster
	if (radius <= 0.0f)
		return SCORCH_SKIPPED;	// GeneralsX @feature dhaap 27/12/2026 a modern-only burn mark under the classic view
	Vector3 loc = scorch.location;
	Int type = scorch.scorchType;
	Real amtToFloat = MAP_HEIGHT_SCALE / 10;

	Int minX = REAL_TO_INT_FLOOR((loc.X - radius) / MAP_XY_FACTOR);
	Int minY = REAL_TO_INT_FLOOR((loc.Y - radius) / MAP_XY_FACTOR);
	if (minX < -map.getBorderSizeInline())
		minX = -map.getBorderSizeInline();
	if (minY < -map.getBorderSizeInline())
		minY = -map.getBorderSizeInline();
	Int maxX = REAL_TO_INT_CEIL((loc.X + radius) / MAP_XY_FACTOR);
	Int maxY = REAL_TO_INT_CEIL((loc.Y + radius) / MAP_XY_FACTOR);
	maxX++;
	maxY++;
	if (maxX > map.getXExtent() - map.getBorderSizeInline())
	{
		maxX = map.getXExtent() - map.getBorderSizeInline();
	}
	if (maxY > map.getYExtent() - map.getBorderSizeInline())
	{
		maxY = map.getYExtent() - map.getBorderSizeInline();
	}

	const Int vertexCountX = maxX - minX;
	const Int vertexCountY = maxY - minY;
	if (vertexCountX <= 0 || vertexCountY <= 0)
	{
		return SCORCH_SKIPPED;
	}

	const Int requiredVertices = vertexCountX * vertexCountY;
	const Int requiredIndices = 6 * (vertexCountX - 1) * (vertexCountY - 1);
	if (m_curNumScorchVertices + requiredVertices > MAX_SCORCH_VERTEX ||
	    m_curNumScorchIndices + requiredIndices > MAX_SCORCH_INDEX)
	{
		return SCORCH_BUFFER_FULL;
	}

	Int startVertex = m_curNumScorchVertices;
	Int i, j;
	for (j = minY; j < maxY; j++)
	{
		for (i = minX; i < maxX; i++)
		{
			curVb->diffuse = diffuse;
			Real theZ = amtToFloat + getMapHeight(map, i, j) + scorchLift(map, i, j);
			// The scorchmarks are spaced out by 1.5 in the texture.
			Real uOffset = (type % SCORCH_PER_ROW) * 1.5f;
			Real vOffset = (type / SCORCH_PER_ROW) * 1.5f;
			Real X = i * MAP_XY_FACTOR;
			Real Y = j * MAP_XY_FACTOR;
			curVb->u1 = (uOffset + 0.5f + (X - loc.X) / (2 * radius)) / (SCORCH_PER_ROW + 1);
			curVb->v1 = (vOffset + 0.5f + (Y - loc.Y) / (2 * radius)) / (SCORCH_PER_ROW + 1);
			curVb->x = X;
			curVb->y = Y;
			curVb->z = theZ;
			curVb++;
			m_curNumScorchVertices++;
		}
	}
	Int yOffset = maxX - minX;
	for (j = 0; j < maxY - minY - 1; j++)
	{
		for (i = 0; i < maxX - minX - 1; i++)
		{
			Int xNdx = i + minX + map.getBorderSizeInline();
			Int yNdx = j + minY + map.getBorderSizeInline();
			Bool flipForBlend = map.getFlipState(xNdx, yNdx);
#if 0
			UnsignedByte alpha[4];
			float UA[4], VA[4];
			map.getAlphaUVData(xNdx, yNdx, UA, VA, alpha, &flipForBlend);
#endif
			if (flipForBlend)
			{
				*curIb++ = startVertex + j * yOffset + i + 1;
				*curIb++ = startVertex + j * yOffset + i + yOffset;
				*curIb++ = startVertex + j * yOffset + i;
				*curIb++ = startVertex + j * yOffset + i + 1;
				*curIb++ = startVertex + j * yOffset + i + 1 + yOffset;
				*curIb++ = startVertex + j * yOffset + i + yOffset;
			}
			else
			{
				*curIb++ = startVertex + j * yOffset + i;
				*curIb++ = startVertex + j * yOffset + i + 1 + yOffset;
				*curIb++ = startVertex + j * yOffset + i + yOffset;
				*curIb++ = startVertex + j * yOffset + i;
				*curIb++ = startVertex + j * yOffset + i + 1;
				*curIb++ = startVertex + j * yOffset + i + 1 + yOffset;
			}
			m_curNumScorchIndices += 6;
		}
	}

	return SCORCH_WRITTEN;
}

// GeneralsX @feature dhaap 11/12/2026 ModernCraters ------------------------------------------------------------------
Bool W3DScorch::addCrater(const Vector3 &location, Real scorchRadius)
{
	craterEnv();
	if (s_craterLog > 0)
		fprintf(stderr, "[CRATERS] scorch radius %.1f at (%.0f, %.0f)%s\n", scorchRadius, location.X, location.Y,
			scorchRadius >= s_craterMin ? " -> crater" : "");
	if (scorchRadius < s_craterMin)
		return false;
	TCrater c;
	c.location = location;
	c.radius = scorchRadius * s_craterScale;
	const Int shape = (Int)(craterHash((int)location.X, (int)location.Y, 5u) & 1u);
	c.cell = (scorchRadius >= s_craterDeep ? 2 : 0) + shape;
	// a second blast on the same spot keeps the bigger crater
	for (std::deque<TCrater>::iterator it = m_craters.begin(); it != m_craters.end(); ++it)
	{
		const Real dx = it->location.X - location.X, dy = it->location.Y - location.Y;
		if (dx * dx + dy * dy < 0.0625f * it->radius * it->radius)
		{
			if (c.radius > it->radius)
				*it = c;
			m_needCraterRecompute = true;
			return true;
		}
	}
	if ((Int)m_craters.size() >= MAX_CRATERS)
		m_craters.pop_front();
	m_craters.push_back(c);
	m_needCraterRecompute = true;
	return true;
}

Bool W3DScorch::bakeCraterTexture()
{
	// sun as the terrain uses it (global light 0, towards the sun), ambient / diffuse luminance of the map lighting
	Vector3 L(-TheGlobalData->m_terrainLightPos[0].x, -TheGlobalData->m_terrainLightPos[0].y, -TheGlobalData->m_terrainLightPos[0].z);
	if (L.Length2() < 1e-6f)
		L.Set(0.0f, 0.0f, 1.0f);
	L.Normalize();
	if (m_craterTexture != nullptr && (L - m_craterSunDir).Length2() < 1e-4f)
		return TRUE;
	if (m_craterTexture == nullptr)
		m_craterTexture = NEW_REF(CraterTextureClass, ());
	SurfaceClass *surface = m_craterTexture ? m_craterTexture->Get_Surface_Level() : nullptr;
	if (surface == nullptr || surface->Get_Bytes_Per_Pixel() != 4)
	{
		REF_PTR_RELEASE(surface);
		return FALSE;
	}
	int pitch = 0;
	UnsignedByte *bits = (UnsignedByte *)surface->Lock(&pitch);
	if (bits == nullptr)
	{
		REF_PTR_RELEASE(surface);
		return FALSE;
	}
	const RGBColor &amb = TheGlobalData->m_terrainAmbient[0];
	const RGBColor &dif = TheGlobalData->m_terrainDiffuse[0];
	const Real A = 0.3f * amb.red + 0.59f * amb.green + 0.11f * amb.blue + 0.05f;
	const Real D = 0.3f * dif.red + 0.59f * dif.green + 0.11f * dif.blue;
	const Real flat = A + D * (L.Z > 0.0f ? L.Z : 0.0f);
	const Real step = 2.0f / (Real)CRATER_CELL;
	for (Int cell = 0; cell < 4; ++cell)
	{
		const Real depth = (cell >= 2 ? 0.22f : 0.15f) * s_craterStrength;	// bowl depth / decal radius
		const unsigned int seed = 101u + (unsigned int)(cell & 1) * 977u + (unsigned int)(cell >> 1) * 31u;
		const Int ox = (cell & 1) * CRATER_CELL, oy = (cell >> 1) * CRATER_CELL;
		for (Int y = 0; y < CRATER_CELL; ++y)
		{
			UnsignedInt *row = (UnsignedInt *)(bits + (oy + y) * pitch) + ox;
			for (Int x = 0; x < CRATER_CELL; ++x)
			{
				const Real px = -1.0f + (x + 0.5f) * step, py = -1.0f + (y + 0.5f) * step;
				Real F = 1.0f;
				if (x > 0 && y > 0 && x < CRATER_CELL - 1 && y < CRATER_CELL - 1 && px * px + py * py < 1.0f)
				{
					float bowl, b2;
					const Real hx0 = craterHeight(px - step, py, seed, b2), hx1 = craterHeight(px + step, py, seed, b2);
					const Real hy0 = craterHeight(px, py - step, seed, b2), hy1 = craterHeight(px, py + step, seed, b2);
					craterHeight(px, py, seed, bowl);
					// slope in world units: height (x depth x radius) over distance (x radius); radius cancels
					Vector3 N(-(hx1 - hx0) / (2.0f * step) * depth, -(hy1 - hy0) / (2.0f * step) * depth, 1.0f);
					N.Normalize();
					const Real ndl = Vector3::Dot_Product(N, L);
					F = (A + D * (ndl > 0.0f ? ndl : 0.0f)) / (flat > 0.05f ? flat : 0.05f);
					F *= 1.0f - 0.16f * bowl * (cell >= 2 ? 1.0f : 0.70f);	// sky occlusion in the bowl
					if (F < 1.0f)
						F = 1.0f - 0.50f * (1.0f - F);	// shaded slopes keep sky light: the darkest wall is ~0.65 of the flat sand
					F = F > 1.35f ? 1.35f : F;	// sunlit slopes brighten a little, never to a glow
				}
				// churned, darker and slightly warmer soil over the bowl and ejecta (fades to neutral at the decal edge)
				const Real w = smooth01(0.86f, 0.50f, sqrtf(px * px + py * py));
				const Real ch[3] = { F * (1.0f - 0.03f * w), F * (1.0f - 0.06f * w), F * (1.0f - 0.10f * w) };
				UnsignedInt c[3];
				for (Int k = 0; k < 3; ++k)
				{
					c[k] = (UnsignedInt)(ch[k] * 127.5f + 0.5f);
					c[k] = c[k] > 255u ? 255u : c[k];
				}
				row[x] = 0xFF000000u | (c[0] << 16) | (c[1] << 8) | c[2];
			}
		}
	}
	surface->Unlock();
	REF_PTR_RELEASE(surface);
	m_craterSunDir = L;
	if (s_craterLog > 0)
		fprintf(stderr, "[CRATERS] texture baked for sun (%.2f, %.2f, %.2f), ambient %.2f diffuse %.2f\n", L.X, L.Y, L.Z, A, D);
	return TRUE;
}

// GeneralsX @feature dhaap 12/12/2026 ModernCraters per-pixel lighting ---------------------------------------------------
namespace
{
	ShaderProgramClass *s_craterProgram = nullptr;
	// Tuning (GX_CRATERS2=penumbra,skyWeight,floor,cap,tint,occlusionReach,bounce): self-shadow penumbra per radius unit of
	// occluder distance, share of the baked sky visibility, darkest / brightest factor, churned soil tint, horizon scan reach,
	// sunlight bounced off the lit sand walls into the bowl (share of the flat sun irradiance x wall share of the hemisphere)
	// GeneralsX @bugfix dhaap 12/12/2026 brighter balance (sky 0.7 -> 0.1, floor 0.5 -> 0.75, cap 1.4 -> 1.6, bounce 3 -> 6,
	// contrast 0.7 -> 0.9, burn 25 % -> 10 %): the bowl centre was ~50 % darker than the sand (two overlapping craters
	// multiply), which read as a stain; now ~30 % with a lit far wall up to +30 %
	Real s_cr2Penumbra = 0.4f, s_cr2Sky = 0.1f, s_cr2Floor = 0.75f, s_cr2Cap = 1.6f, s_cr2Tint = 0.0f, s_cr2Reach = 0.7f, s_cr2Bounce = 6.0f;
	Real s_cr2Debug = 0.0f;	// dev: 1 = flat terrain normal, 2 = no self shadow
	Real s_cr2Relief = 1.0f;	// relief strength in the shader (normals and self-shadow heights)
	Real s_cr2RimWidth = 1.8f, s_cr2RimScale = 0.8f, s_cr2Blur = 2.0f, s_cr2Contrast = 0.9f;	// fields 10-12 relief bake only (read before the bake), 13 shading contrast exponent
	Bool s_cr2Env = false;
	Int s_cr2FileTick = 0;
	void crater2Parse(const char *e)
	{
		sscanf(e, "%f,%f,%f,%f,%f,%f,%f,%f,%f,%f,%f,%f,%f", &s_cr2Penumbra, &s_cr2Sky, &s_cr2Floor, &s_cr2Cap, &s_cr2Tint, &s_cr2Reach, &s_cr2Bounce, &s_cr2Debug,
			&s_cr2Relief, &s_cr2RimWidth, &s_cr2RimScale, &s_cr2Blur, &s_cr2Contrast);
	}
	void crater2Env()
	{
		// dev: GX_CRATERS2_FILE = a file with the same fields, re-read every 30 draws (tuning without a restart)
		if (const char *f = getenv("GX_CRATERS2_FILE"))
		{
			if ((s_cr2FileTick++ % 30) == 0)
				if (FILE *fp = fopen(f, "r"))
				{
					char buf[256] = {};
					if (fgets(buf, sizeof(buf) - 1, fp))
						crater2Parse(buf);
					fclose(fp);
				}
		}
		if (s_cr2Env)
			return;
		s_cr2Env = true;
		if (const char *e = getenv("GX_CRATERS2"))
			crater2Parse(e);
	}
}

// Relief texture, same 2 x 2 cell layout as the baked one: rg = relief normal xy x 0.5 + 0.5, b = cosine-weighted sky
// visibility (horizon scan over 8 directions), a = height in decal radius units + 0.5. Independent of the sun: baked once.
Bool W3DScorch::bakeCraterRelief()
{
	if (m_craterRelief != nullptr)
		return TRUE;
	craterEnv();
	crater2Env();
	m_craterRelief = NEW_REF(CraterTextureClass, ());
	SurfaceClass *surface = m_craterRelief ? m_craterRelief->Get_Surface_Level() : nullptr;
	if (surface == nullptr || surface->Get_Bytes_Per_Pixel() != 4)
	{
		REF_PTR_RELEASE(surface);
		REF_PTR_RELEASE(m_craterRelief);
		return FALSE;
	}
	int pitch = 0;
	UnsignedByte *bits = (UnsignedByte *)surface->Lock(&pitch);
	if (bits == nullptr)
	{
		REF_PTR_RELEASE(surface);
		REF_PTR_RELEASE(m_craterRelief);
		return FALSE;
	}
	s_rimWidth = s_cr2RimWidth;
	s_rimScale = s_cr2RimScale;
	enum { N = CRATER_CELL };
	static float hgrid[N * N];
	// decal coordinate of texel x: its centre maps to u = (x - 0.5) / (N - 2) through the cell inset of updateCraters
	const Real dp = 2.0f / (Real)(N - 2);
	for (Int cell = 0; cell < 4; ++cell)
	{
		const Real depth = (cell >= 2 ? 0.22f : 0.15f) * s_craterStrength;	// bowl depth / decal radius
		const unsigned int seed = 101u + (unsigned int)(cell & 1) * 977u + (unsigned int)(cell >> 1) * 31u;
		const Int ox = (cell & 1) * CRATER_CELL, oy = (cell >> 1) * CRATER_CELL;
		for (Int y = 0; y < N; ++y)
			for (Int x = 0; x < N; ++x)
			{
				const Real px = -1.0f + (x - 0.5f) * dp, py = -1.0f + (y - 0.5f) * dp;
				float bowl;
				hgrid[y * N + x] = (px * px + py * py < 1.0f) ? craterHeight(px, py, seed, bowl) * depth : 0.0f;
			}
		// light 3x3 blur passes: no sharp terminator lines along the irregular outline (they read as polygon edges)
		for (Int pass = 0; pass < (Int)s_cr2Blur; ++pass)
		{
			static float tmp[N * N];
			for (Int y = 0; y < N; ++y)
				for (Int x = 0; x < N; ++x)
				{
					Real sum = 0.0f, wsum = 0.0f;
					for (Int dy = -1; dy <= 1; ++dy)
						for (Int dx = -1; dx <= 1; ++dx)
						{
							const Int qx = x + dx, qy = y + dy;
							if (qx < 0 || qy < 0 || qx >= N || qy >= N)
								continue;
							const Real w = (dx == 0 ? 2.0f : 1.0f) * (dy == 0 ? 2.0f : 1.0f);
							sum += w * hgrid[qy * N + qx];
							wsum += w;
						}
					tmp[y * N + x] = sum / wsum;
				}
			memcpy(hgrid, tmp, sizeof(hgrid));
		}
		const Int reach = (Int)(s_cr2Reach / dp + 0.5f);
		for (Int y = 0; y < N; ++y)
		{
			UnsignedInt *row = (UnsignedInt *)(bits + (oy + y) * pitch) + ox;
			for (Int x = 0; x < N; ++x)
			{
				const Int xa = x > 0 ? x - 1 : x, xb = x < N - 1 ? x + 1 : x;
				const Int ya = y > 0 ? y - 1 : y, yb = y < N - 1 ? y + 1 : y;
				const Real h0 = hgrid[y * N + x];
				const Real gx = (hgrid[y * N + xb] - hgrid[y * N + xa]) / ((xb - xa) * dp);
				const Real gy = (hgrid[yb * N + x] - hgrid[ya * N + x]) / ((yb - ya) * dp);
				Vector3 n(-gx, -gy, 1.0f);
				n.Normalize();
				// sky visibility: mean of cos^2(horizon elevation) over 8 directions
				Real sky = 0.0f;
				for (Int d = 0; d < 8; ++d)
				{
					const Real a = d * (3.14159265f / 4.0f);
					const Real cx = cosf(a), cy = sinf(a);
					Real maxT = 0.0f;
					for (Int k = 2; k <= reach; k += 2)
					{
						const Int qx = x + (Int)floorf(cx * k + 0.5f), qy = y + (Int)floorf(cy * k + 0.5f);
						if (qx < 0 || qy < 0 || qx >= N || qy >= N)
							break;
						const Real t = (hgrid[qy * N + qx] - h0) / (k * dp);
						maxT = t > maxT ? t : maxT;
					}
					sky += 1.0f / (1.0f + maxT * maxT);
				}
				sky *= 1.0f / 8.0f;
				UnsignedInt c[4];
				const Real v[4] = { n.X * 0.5f + 0.5f, n.Y * 0.5f + 0.5f, sky, h0 + 0.5f };
				for (Int k = 0; k < 4; ++k)
				{
					const Real q = v[k] < 0.0f ? 0.0f : (v[k] > 1.0f ? 1.0f : v[k]);
					c[k] = (UnsignedInt)(q * 255.0f + 0.5f);
				}
				row[x] = (c[3] << 24) | (c[0] << 16) | (c[1] << 8) | c[2];
			}
		}
	}
	s_rimWidth = 1.0f;
	s_rimScale = 1.0f;
	surface->Unlock();
	REF_PTR_RELEASE(surface);
	if (s_craterLog > 0)
		fprintf(stderr, "[CRATERS] relief texture baked\n");
	return TRUE;
}

Bool W3DScorch::craterProgramReady()
{
	if (!DX8Wrapper::Supports_SM3())
		return FALSE;
	if (s_craterProgram == nullptr)
		s_craterProgram = ShaderProgramClass::Create("Crater", W3DShaderBytecode::ShadowModulateVS, W3DShaderBytecode::CraterPS);
	ShaderProgramClass *prog = s_craterProgram;
	return prog != nullptr && !prog->Has_Failed() && prog->Get_VS_Handle(DX8_FVF_XYZDUV1) != 0 && prog->Get_PS_Handle() != 0;
}

Bool W3DScorch::drawCratersSM3()
{
	ShaderProgramClass *prog = s_craterProgram;
	if (prog == nullptr)
		return FALSE;
	crater2Env();

	ShaderClass::Invalidate();
	DX8Wrapper::Set_Index_Buffer(m_indexCrater, 0);
	DX8Wrapper::Set_Vertex_Buffer(m_vertexCrater);
	DX8Wrapper::Set_Shader(ShaderClass::_PresetAlphaShader);	// depth test / no z write as the scorches
	DX8Wrapper::Set_Texture(0, m_craterRelief);
	if (!DX8Wrapper::Set_Program(prog))
		return FALSE;
	DX8Wrapper::Apply_Render_State_Changes();
	if (DX8Wrapper::Get_Program() != prog)
	{
		DX8Wrapper::Clear_Program();
		ShaderClass::Invalidate();
		return FALSE;
	}
	const Bool shadows = SunShadowMapClass::Is_Active();
	if (shadows)
		SunShadowMapClass::Apply_Receiver();

	// vertex constants (as TerrainShaderSM3::drawModulate; ShadowModulateVS)
	Matrix4x4 world, view, proj;
	DX8Wrapper::Get_Transform(D3DTS_WORLD, world);
	DX8Wrapper::Get_Transform(D3DTS_VIEW, view);
	DX8Wrapper::Get_Transform(D3DTS_PROJECTION, proj);
	DX8Wrapper::Set_VS_Matrix(SM3_VS_WORLD, world.Transpose());
	DX8Wrapper::Set_VS_Matrix(SM3_VS_FEATURE_BASE, (view * world).Transpose());
	DX8Wrapper::Set_VS_Matrix(SM3_VS_FEATURE_BASE + 4, proj.Transpose());
	DWORD fs = DX8Wrapper::Get_DX8_Render_State(D3DRS_FOGSTART), fe = DX8Wrapper::Get_DX8_Render_State(D3DRS_FOGEND);
	Real fogStart, fogEnd;
	memcpy(&fogStart, &fs, sizeof(Real));
	memcpy(&fogEnd, &fe, sizeof(Real));
	const Real fogRange = fogEnd - fogStart;
	const Bool fogOn = DX8Wrapper::Get_DX8_Render_State(D3DRS_FOGENABLE) == TRUE;	// as the scorch shader set it
	const Vector4 fogParams(fogStart, fogEnd, (fabsf(fogRange) > 1e-6f) ? 1.0f / fogRange : 0.0f, (fogOn && fabsf(fogRange) > 1e-6f) ? 1.0f : 0.0f);
	DX8Wrapper::Set_VS_Constants(SM3_VS_FOG_PARAMS, &fogParams, 1);
	const Vector4 vsMisc(DX8Wrapper::Get_DX8_Render_State(D3DRS_RANGEFOGENABLE) == TRUE ? 1.0f : 0.0f, 4.0e-6f, 0.0f, 0.0f);
	DX8Wrapper::Set_VS_Constants(SM3_VS_FEATURE_BASE + 8, &vsMisc, 1);

	// pixel constants (CraterPS)
	Vector4 amb(TheGlobalData->m_terrainAmbient[0].red, TheGlobalData->m_terrainAmbient[0].green, TheGlobalData->m_terrainAmbient[0].blue, 1.0f);
	DX8Wrapper::Set_PS_Constants(SM3_PS_AMBIENT, &amb, 1);
	Vector4 ps[10];
	ps[0].Set(shadows ? 1.0f : 0.0f, 0.4f, ShaderProgramClass::Is_HDR_Linear() ? 1.0f : 0.0f, s_cr2Relief);
	for (Int i = 0; i < 3; i++)
	{
		if (i < TheGlobalData->m_numGlobalLights)
		{
			const Coord3D &pos = TheGlobalData->m_terrainLightPos[i];
			const RGBColor &diffuse = TheGlobalData->m_terrainDiffuse[i];
			ps[1 + i].Set(-pos.x, -pos.y, -pos.z, 0.0f);
			ps[4 + i].Set(diffuse.red, diffuse.green, diffuse.blue, 0.0f);
		}
		else
		{
			ps[1 + i].Set(0.0f, 0.0f, 0.0f, 0.0f);
			ps[4 + i].Set(0.0f, 0.0f, 0.0f, 0.0f);
		}
	}
	const Real texel = 1.0f / (Real)CRATER_TEX, cellUV = (Real)CRATER_CELL / (Real)CRATER_TEX;
	ps[7].Set(texel, cellUV, cellUV - 2.0f * texel, s_cr2Tint);
	ps[8].Set(s_cr2Penumbra, s_cr2Sky, s_cr2Floor, s_cr2Cap);
	ps[9].Set(s_cr2Bounce, s_cr2Debug, s_cr2Contrast, 0.0f);
	DX8Wrapper::Set_PS_Constants(SM3_PS_FEATURE_BASE, &ps[0], 10);
	static Int s_logged = 0;
	if (s_craterLog > 0 && s_logged < 2)
	{
		++s_logged;
		const Vector4 *rc = SunShadowMapClass::Get_Receiver_Consts();
		fprintf(stderr, "[CRATERS] SM3 lights: ray0 (%.2f %.2f %.2f) amb (%.2f %.2f %.2f) dif0 (%.2f %.2f %.2f) dif1 (%.2f %.2f %.2f) shadows %d hdr %d balSun %.2f balAmb %.2f\n",
			ps[1].X, ps[1].Y, ps[1].Z, amb.X, amb.Y, amb.Z, ps[4].X, ps[4].Y, ps[4].Z, ps[5].X, ps[5].Y, ps[5].Z, (int)shadows,
			(int)ShaderProgramClass::Is_HDR_Linear(), rc ? rc[6].X : 0.0f, rc ? rc[7].X : 0.0f);
	}

	// 2x modulate, colour only, no depth writes, fog folded into the factor
	DX8Wrapper::Set_DX8_Render_State(D3DRS_ALPHABLENDENABLE, TRUE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_SRCBLEND, D3DBLEND_DESTCOLOR);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_DESTBLEND, D3DBLEND_SRCCOLOR);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_ALPHATESTENABLE, FALSE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_FOGENABLE, FALSE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_ZWRITEENABLE, FALSE);
	DX8Wrapper::Draw_Triangles(0, m_curNumCraterIndices / 3, 0, m_curNumCraterVertices);

	DX8Wrapper::Clear_Program();
	if (shadows)
		SunShadowMapClass::Unbind();
	DX8Wrapper::Set_Texture(0, nullptr);
	ShaderClass::Invalidate();	// blend / fog states are re-applied by the next Set_Shader
	return TRUE;
}

void W3DScorch::updateCraters(WorldHeightMap &map, Bool sm3)
{
	if (!m_needCraterRecompute && sm3 == m_craterVertsSM3)
		return;
	m_craterVertsSM3 = sm3;
	m_needCraterRecompute = false;
	m_curNumCraterVertices = 0;
	m_curNumCraterIndices = 0;
	DX8IndexBufferClass::WriteLockClass lockIdx(m_indexCrater);
	UnsignedShort *ib = lockIdx.Get_Index_Array();
	DX8VertexBufferClass::WriteLockClass lockVtx(m_vertexCrater);
	VertexFormatXYZDUV1 *vb = (VertexFormatXYZDUV1 *)lockVtx.Get_Vertex_Array();
	const Real amtToFloat = MAP_HEIGHT_SCALE / 10;
	const Real cellUV = (Real)CRATER_CELL / (Real)CRATER_TEX;
	const Real texel = 1.0f / (Real)CRATER_TEX;
	const Real half = 0.5f * MAP_XY_FACTOR;
	// newest first, so the latest craters fit when the buffers are full
	for (std::deque<TCrater>::reverse_iterator it = m_craters.rbegin(); it != m_craters.rend(); ++it)
	{
		const TCrater &c = *it;
		Int minX = REAL_TO_INT_FLOOR((c.location.X - c.radius) / MAP_XY_FACTOR);
		Int minY = REAL_TO_INT_FLOOR((c.location.Y - c.radius) / MAP_XY_FACTOR);
		Int maxX = REAL_TO_INT_CEIL((c.location.X + c.radius) / MAP_XY_FACTOR) + 1;
		Int maxY = REAL_TO_INT_CEIL((c.location.Y + c.radius) / MAP_XY_FACTOR) + 1;
		if (minX < -map.getBorderSizeInline()) minX = -map.getBorderSizeInline();
		if (minY < -map.getBorderSizeInline()) minY = -map.getBorderSizeInline();
		if (maxX > map.getXExtent() - map.getBorderSizeInline()) maxX = map.getXExtent() - map.getBorderSizeInline();
		if (maxY > map.getYExtent() - map.getBorderSizeInline()) maxY = map.getYExtent() - map.getBorderSizeInline();
		if (maxX - minX < 2 || maxY - minY < 2)
			continue;
		const Int nx = 2 * (maxX - minX - 1) + 1, ny = 2 * (maxY - minY - 1) + 1;	// half-cell vertices
		if (m_curNumCraterVertices + nx * ny > MAX_CRATER_VERTEX || m_curNumCraterIndices + 6 * (nx - 1) * (ny - 1) > MAX_CRATER_INDEX)
			break;
		const Real u0 = (c.cell & 1) * cellUV, v0 = (c.cell >> 1) * cellUV;
		const Int start = m_curNumCraterVertices;
		for (Int b = 0; b < ny; ++b)
			for (Int a = 0; a < nx; ++a)
			{
				const Int ga = 2 * minX + a, gb = 2 * minY + b;	// half-cell grid index
				const Real X = ga * half, Y = gb * half;
				Real u = 0.5f + (X - c.location.X) / (2.0f * c.radius);
				Real v = 0.5f + (Y - c.location.Y) / (2.0f * c.radius);
				if (sm3)
				{
					// GeneralsX @feature dhaap 12/12/2026 ModernCraters per-pixel lighting: raw decal coordinates (-1..1 =
					// radius, unclamped) and the cell in the vertex alpha; CraterPS clamps per pixel (per-vertex clamping
					// squeezes the relief into the triangles that cross the decal square)
					vb->u1 = 2.0f * u - 1.0f;
					vb->v1 = 2.0f * v - 1.0f;
				}
				else
				{
					// outside the crater the cell border is neutral: clamp inside the cell (no bleeding into the next one)
					u = u < 0.0f ? 0.0f : (u > 1.0f ? 1.0f : u);
					v = v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v);
					vb->u1 = u0 + texel + u * (cellUV - 2.0f * texel);
					vb->v1 = v0 + texel + v * (cellUV - 2.0f * texel);
				}
				vb->x = X;
				vb->y = Y;
				vb->z = amtToFloat + craterSurfaceHeight(map, ga, gb);
				// GeneralsX @feature dhaap 12/12/2026 ModernCraters per-pixel lighting: terrain normal in the vertex colour
				// (CraterPS; the fixed-function fallback takes colour and alpha from the texture only)
				{
					const Int ci = ga >> 1, cj = gb >> 1;
					Vector3 n((craterCoarseHeight(map, ci - 1, cj) - craterCoarseHeight(map, ci + 1, cj)) / (2.0f * MAP_XY_FACTOR),
						(craterCoarseHeight(map, ci, cj - 1) - craterCoarseHeight(map, ci, cj + 1)) / (2.0f * MAP_XY_FACTOR), 1.0f);
					if ((ga & 1) || (gb & 1))
					{
						const Int di = ci + ((ga & 1) ? 1 : 0), dj = cj + ((gb & 1) ? 1 : 0);
						Vector3 n2((craterCoarseHeight(map, di - 1, dj) - craterCoarseHeight(map, di + 1, dj)) / (2.0f * MAP_XY_FACTOR),
							(craterCoarseHeight(map, di, dj - 1) - craterCoarseHeight(map, di, dj + 1)) / (2.0f * MAP_XY_FACTOR), 1.0f);
						n = (n + n2) * 0.5f;
					}
					n.Normalize();
					const UnsignedInt nr = (UnsignedInt)((n.X * 0.5f + 0.5f) * 255.0f + 0.5f);
					const UnsignedInt ng = (UnsignedInt)((n.Y * 0.5f + 0.5f) * 255.0f + 0.5f);
					const UnsignedInt nb = (UnsignedInt)((n.Z * 0.5f + 0.5f) * 255.0f + 0.5f);
					vb->diffuse = ((UnsignedInt)c.cell * 85u << 24) | (nr << 16) | (ng << 8) | nb;
				}
				++vb;
				++m_curNumCraterVertices;
			}
		for (Int b = 0; b < ny - 1; ++b)
			for (Int a = 0; a < nx - 1; ++a)
			{
				const Bool flip = map.getFlipState(((2 * minX + a) >> 1) + map.getBorderSizeInline(), ((2 * minY + b) >> 1) + map.getBorderSizeInline());
				const UnsignedShort q = (UnsignedShort)(start + b * nx + a);
				if (flip)
				{
					*ib++ = q + 1; *ib++ = q + nx; *ib++ = q;
					*ib++ = q + 1; *ib++ = q + 1 + nx; *ib++ = q + nx;
				}
				else
				{
					*ib++ = q; *ib++ = q + 1 + nx; *ib++ = q + nx;
					*ib++ = q; *ib++ = q + 1; *ib++ = q + 1 + nx;
				}
				m_curNumCraterIndices += 6;
			}
	}
}

void W3DScorch::drawCraters(WorldHeightMap &map)
{
	if (m_craters.empty() || TheGlobalData == nullptr || !TheGlobalData->isModernCraters())
		return;
	if (m_vertexCrater == nullptr)
	{
		m_vertexCrater = NEW_REF(DX8VertexBufferClass, (DX8_FVF_XYZDUV1, MAX_CRATER_VERTEX, DX8VertexBufferClass::USAGE_DEFAULT));
		m_indexCrater = NEW_REF(DX8IndexBufferClass, (MAX_CRATER_INDEX));
		m_needCraterRecompute = true;
	}
	if (!m_vertexCrater || !m_indexCrater)
		return;
	// GeneralsX @feature dhaap 12/12/2026 ModernCraters per-pixel lighting (SM3), else the baked fixed-function texture
	const Bool sm3 = craterProgramReady() && bakeCraterRelief();
	updateCraters(map, sm3);
	if (m_curNumCraterIndices == 0)
		return;
	if (sm3 && drawCratersSM3())
		return;
	if (sm3)
	{
		m_needCraterRecompute = true;	// the program failed at the draw: fall back with clamped uvs next frame
		return;
	}
	if (!bakeCraterTexture())
		return;
	if (DX8Wrapper::Get_Program() != nullptr)
		DX8Wrapper::Clear_Program();	// fixed-function stage states below must be the ones used
	ShaderClass::Invalidate();
	DX8Wrapper::Set_Index_Buffer(m_indexCrater, 0);
	DX8Wrapper::Set_Vertex_Buffer(m_vertexCrater);
	DX8Wrapper::Set_Shader(ShaderClass::_PresetAlphaShader);	// depth test / no z write as the scorches; blend set by the texture
	DX8Wrapper::Set_Texture(0, m_craterTexture);
	DX8Wrapper::Draw_Triangles(0, m_curNumCraterIndices / 3, 0, m_curNumCraterVertices);
	ShaderClass::Invalidate();	// the texture's mod2x blend / fog-off are outside the shader cache: force the scorch pass to set its own
	DX8Wrapper::Set_Texture(0, nullptr);
}
