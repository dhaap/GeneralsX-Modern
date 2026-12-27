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


// FILE: W3DModernSky.cpp /////////////////////////////////////////////////////
// GeneralsX @feature dhaap 08/12/2026 ModernSky, see W3DModernSky.h.

#include "W3DDevice/GameClient/W3DModernSky.h"
#include "W3DDevice/GameClient/W3DTimeOfDay.h"	// GeneralsX @feature dhaap 08/12/2026 ModernTimeOfDay

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <algorithm>

#include "Common/GameType.h"
#include "Common/GlobalData.h"
#include "W3DDevice/GameClient/W3DCloudShadows.h"
#include "W3DDevice/GameClient/W3DWater.h"
#include "WW3D2/dx8wrapper.h"
#include "WW3D2/d3d9bridge.h"
#include "WWMath/vector3.h"
#include "WWMath/vector4.h"

namespace
{
	// Tuning (GX_SKY=zenith,horizon,halo,glow,clouds,layer):
	//   zenith   zenith luminance relative to the haze luminance
	//   horizon  horizon brightness relative to the ModernAtmosphere haze colour
	//   halo     sun halo strength, glow = warm horizon glow toward the sun's azimuth
	//   clouds   cloud layer opacity
	//   layer    height (world z) of the visible cloud layer (the shadows project from a lower layer: the same field and
	//            wind, a higher deck so the clouds look the right size from the RTS camera)
	float s_zenith = 1.0f, s_horizon = 1.28f, s_halo = 0.45f, s_glow = 0.30f, s_clouds = 0.80f, s_layer = 1400.0f;
	bool s_envRead = false;
	bool s_active = false;
	bool s_logged = false;
	Vector4 s_consts[W3DModernSky::CONSTANT_COUNT];

	void readEnv()
	{
		if (s_envRead) return;
		s_envRead = true;
		if (const char *env = getenv("GX_SKY"))
		{
			float v[6] = { s_zenith, s_horizon, s_halo, s_glow, s_clouds, s_layer };
			sscanf(env, "%f,%f,%f,%f,%f,%f", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5]);
			s_zenith = v[0]; s_horizon = v[1]; s_halo = v[2]; s_glow = v[3]; s_clouds = v[4]; s_layer = v[5];
		}
	}

	float luma(const Vector3 &c) { return 0.30f * c.X + 0.59f * c.Y + 0.11f * c.Z; }

	Vector3 withLuma(const Vector3 &c, float l)
	{
		const float l0 = luma(c);
		return (l0 > 1e-4f) ? c * (l / l0) : Vector3(l, l, l);
	}

	Vector3 clampColor(const Vector3 &c, float hi)
	{
		return Vector3(std::min(std::max(c.X, 0.0f), hi), std::min(std::max(c.Y, 0.0f), hi), std::min(std::max(c.Z, 0.0f), hi));
	}
}

bool W3DModernSky::isActive()
{
	return s_active;
}

const Vector4 *W3DModernSky::getConstants()
{
	return s_consts;
}

void W3DModernSky::bindCloudTexture()
{
	GXBridge::Bind_Cloud_Texture(8);
}

void W3DModernSky::update()
{
	s_active = false;
	s_consts[0].Set(0.0f, 0.0f, 0.0f, 0.0f);
	if (TheGlobalData == nullptr || !TheGlobalData->isModernSky() || !DX8Wrapper::Supports_SM3() || !GXBridge::Is_Available())
		return;
	float uvPerUnit, offX, offY, lo, hi, shadowHeight;
	if (!W3DCloudShadows::getLayer(uvPerUnit, offX, offY, lo, hi, shadowHeight) || !GXBridge::Has_Cloud_Texture())
		return;
	readEnv();

	// time-of-day light: the same haze colour as ModernAtmosphere (W3DPostProcess::applyAtmosphere)
	const Int tod = (Int)TheGlobalData->m_timeOfDay;
	const GlobalData::TerrainLighting &sunLight = TheGlobalData->m_terrainLighting[tod][0];
	const Vector3 amb(sunLight.ambient.red, sunLight.ambient.green, sunLight.ambient.blue);
	const Vector3 dif(sunLight.diffuse.red, sunLight.diffuse.green, sunLight.diffuse.blue);
	const Vector3 skyLight = amb * 0.85f + dif * 0.40f;
	const float lum = std::min(std::max(luma(skyLight), 0.06f), 0.72f);
	const Vector3 skyNorm = withLuma(skyLight, lum);
	const Vector3 paleBlue(0.93f, 0.98f, 1.07f);
	Vector3 haze = skyNorm * 0.4f + paleBlue * (lum * 0.6f);
	if (DX8Wrapper::Get_Fog_Enable())
	{
		const D3DCOLOR fc = DX8Wrapper::Get_Fog_Color();
		const Vector3 fogColor(((fc >> 16) & 0xFF) / 255.0f, ((fc >> 8) & 0xFF) / 255.0f, (fc & 0xFF) / 255.0f);
		haze = haze * 0.5f + fogColor * 0.5f;
	}
	{
		Vector3 unusedTint(0.0f, 0.0f, 0.0f);
		W3DTimeOfDay::shapeHaze(haze, unusedTint);	// GeneralsX @feature dhaap 08/12/2026 ModernTimeOfDay: same air as ModernAtmosphere
	}

	// horizon: the haze, a little brighter (the far terrain under the haze sits just below it)
	const Vector3 horizon = clampColor(haze * s_horizon, 1.0f);

	// zenith: a clear-sky blue at the time-of-day luminance, tinted by the map's sky plane colour and the light colour
	Vector3 zenith = withLuma(Vector3(0.30f, 0.50f, 0.94f), lum * s_zenith);
	Vector3 plane;
	if (TheWaterRenderObj != nullptr && TheWaterRenderObj->getModernSkyPlaneColor(plane) && luma(plane) > 0.05f)
	{
		const Vector3 tint = withLuma(plane, 1.0f);
		zenith.X *= 0.7f + 0.3f * tint.X;
		zenith.Y *= 0.7f + 0.3f * tint.Y;
		zenith.Z *= 0.7f + 0.3f * tint.Z;
	}
	zenith = zenith * 0.8f + withLuma(skyNorm, luma(zenith)) * 0.2f;
	zenith = clampColor(zenith, 1.0f);

	// sun: direction to the sun (lightPos is the light's travel direction), warm glow colour
	Vector3 toSun(-sunLight.lightPos.x, -sunLight.lightPos.y, -sunLight.lightPos.z);
	if (toSun.Length2() < 1e-6f)
		toSun.Set(0.0f, 0.0f, 1.0f);
	toSun.Normalize();
	const Vector3 sunCol = clampColor(withLuma(Vector3(dif.X, dif.Y * 0.86f, dif.Z * 0.66f), 0.55f * sqrtf(lum / 0.5f)), 1.2f);
	const bool night = TheGlobalData->m_timeOfDay == TIME_OF_DAY_NIGHT;
	const float sunUp = std::min(std::max(toSun.Z * 4.0f + 0.3f, 0.0f), 1.0f);
	const float halo = s_halo * sunUp * (night ? 0.3f : 1.0f);
	const float glow = s_glow * sunUp * (night ? 0.3f : 1.0f);

	// clouds: sunlit tops toward the light colour, shaded bases toward the zenith
	const Vector3 cloudLit = clampColor(withLuma(horizon * 0.5f + dif * 0.5f + amb * 0.2f, std::min(lum * 1.35f, 0.95f)), 1.0f);
	const Vector3 cloudDark = clampColor(cloudLit * 0.72f * 0.75f + zenith * 0.25f, 1.0f);
	const float layer = std::max(s_layer, shadowHeight);
	// GeneralsX @feature dhaap 08/12/2026 ModernTimeOfDay: dusk glow / moonlit sky, stars
	Vector3 sunColT = sunCol, cloudLitT = cloudLit, cloudDarkT = cloudDark;
	float haloT = halo, glowT = glow, stars = 0.0f;
	W3DTimeOfDay::shapeSky(zenith, horizon, sunColT, haloT, glowT, cloudLitT, cloudDarkT, stars);

	s_consts[0].Set(zenith.X, zenith.Y, zenith.Z, 1.0f);
	s_consts[1].Set(horizon.X, horizon.Y, horizon.Z, 0.88f);
	s_consts[2].Set(toSun.X, toSun.Y, toSun.Z, haloT);
	s_consts[3].Set(sunColT.X, sunColT.Y, sunColT.Z, glowT);
	s_consts[4].Set(uvPerUnit, offX, offY, s_clouds);
	s_consts[5].Set(lo, hi, layer, 1.0f / 30000.0f);
	s_consts[6].Set(cloudLitT.X, cloudLitT.Y, cloudLitT.Z, 0.02f);
	s_consts[7].Set(cloudDarkT.X, cloudDarkT.Y, cloudDarkT.Z, stars);
	s_active = true;

	if (!s_logged)
	{
		s_logged = true;
		fprintf(stderr, "[MODERN_SKY] active: zenith %.2f %.2f %.2f horizon %.2f %.2f %.2f sun %.2f %.2f %.2f (halo %.2f glow %.2f) clouds %.2f layer %.0f\n",
			zenith.X, zenith.Y, zenith.Z, horizon.X, horizon.Y, horizon.Z, toSun.X, toSun.Y, toSun.Z, halo, glow, s_clouds, layer);
	}
}
