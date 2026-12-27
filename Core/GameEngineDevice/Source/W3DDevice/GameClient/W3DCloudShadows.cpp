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


// FILE: W3DCloudShadows.cpp //////////////////////////////////////////////////
// GeneralsX @feature dhaap 08/12/2026 ModernCloudShadows, see W3DCloudShadows.h.

#include "W3DDevice/GameClient/W3DCloudShadows.h"
#include "W3DDevice/GameClient/W3DTimeOfDay.h"	// GeneralsX @feature dhaap 08/12/2026 ModernTimeOfDay
#include "W3DDevice/GameClient/W3DWeather.h"	// GeneralsX @feature dhaap 10/12/2026 ModernWeather

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <algorithm>
#include <vector>

#include "Common/GameType.h"
#include "Common/GlobalData.h"
#include "GameLogic/ScriptEngine.h"
#include "WW3D2/dx8wrapper.h"
#include "WW3D2/d3d9bridge.h"
#include "WW3D2/sunshadowmap.h"
#include "WW3D2/ww3d.h"

namespace
{
	enum { CLOUD_TEX_SIZE = 256 };

	// Tuning (GX_CLOUDS=strength,speed,tile,lo,hi,height):
	//   strength  sun lost under a cloud core (0.40: the shadowed sun is ~60% of full)
	//   speed     world units per second at the stock breeze (a cloud crosses an RTS screen in ~20 s)
	//   tile      world units covered by one texture repeat
	//   lo / hi   density smoothstep: below lo clear sky (~60%), above hi a full cloud core
	//   height    cloud layer height (world z) for the sun-direction projection
	// GeneralsX @bugfix dhaap 09/12/2026 cloud shadows read like the fog of war. A cloud now takes 40% of
	// the sun instead of 58% (the ambient-lit ground keeps its colour and saturation instead of turning blue-grey), the
	// density ramp is narrower (0.62-0.70 instead of 0.60-0.80: crisper, more cloud-like edges) and the clouds drift twice
	// as fast (32 instead of 16 units/s at the stock breeze), so they read as weather, not as a static map state.
	Real s_strength = 0.40f, s_speed = 32.0f, s_tile = 2400.0f, s_lo = 0.62f, s_hi = 0.70f, s_height = 500.0f;
	bool s_envRead = false;

	// GeneralsX @feature dhaap 11/12/2026 ModernCloudGaps (GX_CLOUDGAPS=cover,swell,strength,air,period,boost,tile,edge):
	// Play test 2026-12-11: the first tuning (cover 0.45, strength 0.60, crisp edges) made dark hard patches that read like the
	// shroud; now lighter, softer, larger.
	//   cover     density threshold of the broken deck (0.56: under half the sky is cloud)
	//   swell     slow coverage change around cover (+-0.06 over 'period' seconds: gaps open and close)
	//   strength  sun lost under the deck (0.40: soft shade, as strong as the stock cumulus shadows; 0.30 was too faint)
	//   air       sun lost in the air under the deck (SunShaftsMaskPS: lit air columns only under the gaps)
	//   boost     extra sun in the gaps (cloud-edge enhancement: real broken cumulus raises irradiance there by 10-30%)
	//   tile      world units per texture repeat in gaps mode (smaller clouds than the stock 2400: several gaps per view)
	Real s_gapCover = 0.56f, s_gapSwell = 0.06f, s_gapStrength = 0.40f, s_gapAir = 0.55f, s_gapPeriod = 300.0f, s_gapBoost = 0.06f, s_gapTile = 2600.0f;
	Real s_gapEdge = 0.15f;				// coverage ramp width: soft deck edges (crisp edges read like the shroud)
	Real s_curTile = 2400.0f;				// this frame's tile (gaps mode uses s_gapTile)
	Real s_curLo = 0.62f, s_curHi = 0.70f;	// this frame's coverage ramp (gaps mode moves it)
	Real s_airNow = 0.0f;					// this frame's air shade for the shafts (0 = gaps off)
	Real s_gapTime = 0.0f;

	std::vector<unsigned char> s_texels;	// level 0, kept so the texture can be rebuilt after a device re-create
	bool s_failed = false;
	bool s_active = false;
	bool s_layerReady = false;	// GeneralsX @feature dhaap 08/12/2026 ModernSky: texture + this frame's scroll are valid
	Real s_offsetX = 0.0f, s_offsetY = 0.0f;
	unsigned int s_lastTime = 0;
	bool s_haveTime = false;

	void readEnv()
	{
		if (s_envRead) return;
		s_envRead = true;
		if (const char *env = getenv("GX_CLOUDS"))
		{
			float v[6] = { s_strength, s_speed, s_tile, s_lo, s_hi, s_height };
			sscanf(env, "%f,%f,%f,%f,%f,%f", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5]);
			s_strength = v[0]; s_speed = v[1]; s_tile = std::max(100.0f, v[2]); s_lo = v[3]; s_hi = std::max(v[3] + 0.01f, v[4]); s_height = v[5];
		}
		if (const char *env = getenv("GX_CLOUDGAPS"))	// GeneralsX @feature dhaap 11/12/2026 ModernCloudGaps
			sscanf(env, "%f,%f,%f,%f,%f,%f,%f,%f", &s_gapCover, &s_gapSwell, &s_gapStrength, &s_gapAir, &s_gapPeriod, &s_gapBoost, &s_gapTile, &s_gapEdge);
		s_gapEdge = std::max(0.01f, s_gapEdge);
		s_gapTile = std::max(100.0f, s_gapTile);
		s_gapPeriod = std::max(10.0f, s_gapPeriod);
	}

	// ---- periodic gradient noise (period in lattice cells, so every octave tiles the texture) ----
	unsigned int hash2(int x, int y, unsigned int seed)
	{
		unsigned int h = (unsigned int)x * 374761393u + (unsigned int)y * 668265263u + seed * 2246822519u;
		h = (h ^ (h >> 13)) * 1274126177u;
		return h ^ (h >> 16);
	}

	float grad(int ix, int iy, int period, unsigned int seed, float dx, float dy)
	{
		ix = ((ix % period) + period) % period;
		iy = ((iy % period) + period) % period;
		const float a = (float)(hash2(ix, iy, seed) & 0xFFFFu) * (6.2831853f / 65536.0f);
		return cosf(a) * dx + sinf(a) * dy;
	}

	// x, y in lattice cells; result about [-0.7, 0.7]
	float perlin(float x, float y, int period, unsigned int seed)
	{
		const int ix = (int)floorf(x), iy = (int)floorf(y);
		const float fx = x - (float)ix, fy = y - (float)iy;
		const float ux = fx * fx * fx * (fx * (fx * 6.0f - 15.0f) + 10.0f);
		const float uy = fy * fy * fy * (fy * (fy * 6.0f - 15.0f) + 10.0f);
		const float a = grad(ix, iy, period, seed, fx, fy);
		const float b = grad(ix + 1, iy, period, seed, fx - 1.0f, fy);
		const float c = grad(ix, iy + 1, period, seed, fx, fy - 1.0f);
		const float d = grad(ix + 1, iy + 1, period, seed, fx - 1.0f, fy - 1.0f);
		return (a + (b - a) * ux) + ((c + (d - c) * ux) - (a + (b - a) * ux)) * uy;
	}

	// u, v in [0, 1) over the tile; base = lattice cells per tile of the first octave
	float fbm(float u, float v, int base, int octaves, unsigned int seed)
	{
		float sum = 0.0f, amp = 1.0f, norm = 0.0f;
		int period = base;
		for (int o = 0; o < octaves; ++o)
		{
			sum += amp * perlin(u * (float)period, v * (float)period, period, seed + (unsigned int)o * 101u);
			norm += amp;
			amp *= 0.5f;
			period *= 2;
		}
		return sum / norm;
	}

	// Cumulus-like field: a low-frequency fbm warped by another (puffy, irregular blobs, soft rims), then
	// histogram-equalized to [0, 1] so a threshold t leaves a fraction t of the sky clear.
	void generate()
	{
		const int n = CLOUD_TEX_SIZE;
		std::vector<float> f((size_t)n * n);
		for (int y = 0; y < n; ++y)
		{
			for (int x = 0; x < n; ++x)
			{
				const float u = ((float)x + 0.5f) / (float)n;
				const float v = ((float)y + 0.5f) / (float)n;
				const float wx = fbm(u, v, 3, 3, 17u);
				const float wy = fbm(u, v, 3, 3, 59u);
				const float uw = u + 0.10f * wx;
				const float vw = v + 0.10f * wy;
				float d = fbm(uw, vw, 4, 5, 7u);
				d += 0.35f * fbm(u, v, 2, 2, 211u);	// a few larger cloud banks
				f[(size_t)y * n + x] = d;
			}
		}
		std::vector<float> sorted(f);
		std::sort(sorted.begin(), sorted.end());
		s_texels.resize((size_t)n * n);
		const size_t count = sorted.size();
		for (size_t i = 0; i < count; ++i)
		{
			const size_t rank = (size_t)(std::lower_bound(sorted.begin(), sorted.end(), f[i]) - sorted.begin());
			s_texels[i] = (unsigned char)std::min(255.0f, (float)rank * 256.0f / (float)count);
		}
	}
}

bool W3DCloudShadows::isActive()
{
	return s_active;
}

// GeneralsX @feature dhaap 11/12/2026 ModernCloudGaps
float W3DCloudShadows::gapAirShade()
{
	return s_active ? s_airNow : 0.0f;
}

// GeneralsX @feature dhaap 08/12/2026 ModernSky: the sky's cloud layer is this field with the same scroll and coverage
bool W3DCloudShadows::getLayer(float &uvPerUnit, float &offsetX, float &offsetY, float &lo, float &hi, float &height)
{
	if (!s_layerReady)
		return false;
	uvPerUnit = 1.0f / s_curTile;	// GeneralsX @feature dhaap 11/12/2026 ModernCloudGaps
	offsetX = s_offsetX;
	offsetY = s_offsetY;
	lo = s_curLo;	// GeneralsX @feature dhaap 11/12/2026 ModernCloudGaps: the sky shows the same broken deck
	hi = s_curHi;
	height = s_height;
	return true;
}

void W3DCloudShadows::update()
{
	const bool canRun = TheGlobalData != nullptr && !s_failed && DX8Wrapper::Supports_SM3() && GXBridge::Is_Available();
	const bool wantShadows = canRun && TheGlobalData->isModernCloudShadows()
		&& (TheGlobalData->m_timeOfDay != TIME_OF_DAY_NIGHT || W3DTimeOfDay::isActive());	// GeneralsX @feature dhaap 08/12/2026 ModernTimeOfDay: faint moon cloud shade
	// GeneralsX @feature dhaap 08/12/2026 ModernSky: the texture and the wind scroll also run for the sky's cloud layer
	const bool wantLayer = wantShadows || (canRun && TheGlobalData->isModernSky());
	s_layerReady = false;
	s_airNow = 0.0f;
	if (!wantLayer)
	{
		if (s_active)
			SunShadowMapClass::Clear_Cloud_Shadow();
		s_active = false;
		s_haveTime = false;
		return;
	}
	readEnv();
	if (!GXBridge::Has_Cloud_Texture())
	{
		if (s_texels.empty())
			generate();
		if (!GXBridge::Create_Cloud_Texture(&s_texels[0], CLOUD_TEX_SIZE))
		{
			s_failed = true;
			SunShadowMapClass::Clear_Cloud_Shadow();
			s_active = false;
			return;
		}
		fprintf(stderr, "[CLOUD_SHADOWS] texture %dx%d, strength %.2f speed %.1f tile %.0f cover %.2f-%.2f height %.0f\n",
			CLOUD_TEX_SIZE, CLOUD_TEX_SIZE, s_strength, s_speed, s_tile, s_lo, s_hi, s_height);
	}

	// Wind: the map breeze (default or scripted), as ModernWind; stronger breezes move a little faster.
	Real dirX = 0.6f, dirY = 0.8f, k = 1.0f;
	if (TheScriptEngine != nullptr)
	{
		const BreezeInfo &info = TheScriptEngine->getBreezeInfo();
		const Real len = sqrtf(info.m_directionVec.x * info.m_directionVec.x + info.m_directionVec.y * info.m_directionVec.y);
		if (len > 0.001f) { dirX = info.m_directionVec.x / len; dirY = info.m_directionVec.y / len; }
		const Real def = 0.07f * PI / 4.0f;
		k = sqrtf(std::max(0.0f, info.m_intensity / def));
		k = std::min(1.6f, std::max(0.6f, k));
	}
	const unsigned int now = WW3D::Get_Sync_Time();
	Real dt = s_haveTime ? (Real)(now - s_lastTime) * 0.001f : 0.0f;
	if (dt < 0.0f || dt > 0.25f) dt = 0.0f;	// pauses / hitches do not jump the clouds
	s_lastTime = now;
	s_haveTime = true;
	const Real step = s_speed * k * dt / (TheGlobalData->isModernCloudGaps() ? s_gapTile : s_tile);	// GeneralsX @feature dhaap 11/12/2026 ModernCloudGaps: same world speed
	s_offsetX -= dirX * step;	// the texture moves downwind: uv = world * scale + offset
	s_offsetY -= dirY * step;
	s_offsetX -= floorf(s_offsetX);
	s_offsetY -= floorf(s_offsetY);

	// GeneralsX @feature dhaap 11/12/2026 ModernCloudGaps: a broken deck instead of scattered cumulus. The same field with a
	// lower threshold leaves irregular holes (the large banks of the field make the cover uneven over the map); the threshold
	// swells slowly so gaps open and close while they drift with the wind. Off: the stock ramp, unchanged.
	Real strength = s_strength;
	s_curTile = s_tile;
	s_curLo = s_lo;
	s_curHi = s_hi;
	const bool gaps = TheGlobalData->isModernCloudGaps();
	if (gaps)
	{
		s_gapTime += dt;
		if (s_gapTime > 100000.0f) s_gapTime = 0.0f;
		const Real lo = s_gapCover + s_gapSwell * sinf(s_gapTime * (2.0f * PI) / s_gapPeriod + 1.3f);
		s_curLo = std::min(0.95f, std::max(0.05f, lo));
		s_curHi = std::min(1.0f, s_curLo + s_gapEdge);	// soft deck edges
		strength = s_gapStrength;
		s_curTile = s_gapTile;
	}

	// Sun direction (towards the sun) of global light 0, as the terrain / shadow map use it.
	Real sx = -TheGlobalData->m_terrainLightPos[0].x;
	Real sy = -TheGlobalData->m_terrainLightPos[0].y;
	Real sz = -TheGlobalData->m_terrainLightPos[0].z;
	const Real sl = sqrtf(sx * sx + sy * sy + sz * sz);
	if (sl > 1e-4f) { sx /= sl; sy /= sl; sz /= sl; } else { sx = 0.0f; sy = 0.0f; sz = 1.0f; }
	sz = std::max(sz, 0.2f);

	s_layerReady = true;
	if (!wantShadows)
	{
		if (s_active)
			SunShadowMapClass::Clear_Cloud_Shadow();
		s_active = false;
		return;
	}

	Vector4 c[3];
	const Real weatherScale = W3DTimeOfDay::cloudShadowScale() * (1.0f - 0.7f * W3DWeather::overcast());
	const Real gapBoost = gaps ? s_gapBoost * weatherScale : 0.0f;
	if (gaps)
		s_airNow = s_gapAir * weatherScale;	// GeneralsX @feature dhaap 11/12/2026 ModernCloudGaps
	c[0].Set(1.0f / s_curTile, s_offsetX, s_offsetY, strength * W3DTimeOfDay::cloudShadowScale() * (1.0f - 0.7f * W3DWeather::overcast()));	// GeneralsX @feature dhaap 10/12/2026 ModernWeather: a closed deck has few gaps	// GeneralsX @feature dhaap 08/12/2026 ModernTimeOfDay
	c[1].Set(sx / sz, sy / sz, s_height, 0.0f);
	c[2].Set(s_curLo, s_curHi, gapBoost, 0.0f);
	SunShadowMapClass::Set_Cloud_Shadow(c);
	s_active = SunShadowMapClass::Is_Cloud_Shadow();
}
