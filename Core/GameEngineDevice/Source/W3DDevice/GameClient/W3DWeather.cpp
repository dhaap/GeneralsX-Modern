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


// FILE: W3DWeather.cpp ///////////////////////////////////////////////////////
// GeneralsX @feature dhaap 10/12/2026 ModernWeather: weather state (see W3DWeather.h)
// and the two W3DPostProcess passes that draw it (WeatherWetPS in the scene, WeatherRainPS in post).

#include "Common/GraphicsMaster.h"	// GeneralsX @feature dhaap 24/12/2026 GraphicsMaster
#include "W3DDevice/GameClient/W3DWeather.h"
#include "W3DDevice/GameClient/W3DTimeOfDay.h"
#include "W3DDevice/GameClient/W3DPostProcess.h"
#include "W3DDevice/GameClient/W3DShaderBytecode.h"
#include "Common/GlobalData.h"
#include "GameClient/Snow.h"
#include "WW3D2/dx8wrapper.h"
#include "WW3D2/ww3d.h"
#include "WW3D2/scenedepth.h"
#include "WW3D2/sunshadowmap.h"
#include "WW3D2/shaderprogram.h"
#include "W3DDevice/GameClient/BaseHeightMap.h"
#include "W3DDevice/GameClient/WorldHeightMap.h"

#include <string>
#include <vector>
#include <ctype.h>

#include <stdio.h>
#include <stdlib.h>
#include <math.h>

// GeneralsX @build dhaap 26/12/2026 windows.h defines these as (empty) macros; this file uses the names
#undef near
#undef far

namespace
{
	enum Kind { KIND_NONE, KIND_RAIN, KIND_SAND, KIND_SNOW };
	bool s_resolved = false;
	int s_kind = KIND_NONE;
	float s_base = 0.0f;		// match strength (rain or sand)
	float s_rain = 0.0f;
	float s_sand = 0.0f;
	float s_wet = 0.0f;
	float s_overcast = 0.0f;	// cloud / dust cover, follows the weather (slower)
	float s_wind[2] = { 1.0f, 0.0f };
	float s_desertShare = 0.0f;
	float s_snowShare = 0.0f;
	float s_snowCover = 0.0f;	// snow on the ground 0..1
	float s_snowFall = 0.0f;	// falling snow drawn by WeatherRainPS (0 on snow maps that have the stock snow)
	const float OVERCAST_FOLLOW_SECONDS = 20.0f;
	float s_time = 0.0f;

	// GeneralsX @feature dhaap 11/12/2026 ModernWeather (lightning): strokes in heavy rain. A stroke is 2-3 return
	// strokes (pulses ~60-140 ms apart, each a one-frame rise and a ~70 ms decay); near strokes light the land brightly,
	// far ones only faintly. Gap between strokes shrinks with the rain above the threshold.
	float s_ltThreshold = 0.55f, s_ltMinGap = 7.0f, s_ltMaxGap = 22.0f, s_ltGain = 1.0f;
	int s_ltTest = 0;
	float s_ltNext = 4.0f;		// seconds until the next stroke
	float s_ltAge = -1.0f;		// seconds since the current stroke began (< 0: none)
	float s_ltAmp = 0.0f;
	int s_ltPulses = 0;
	float s_ltPulseT[3] = { 0.0f, 0.0f, 0.0f };
	float s_ltPulseA[3] = { 0.0f, 0.0f, 0.0f };
	float s_flash = 0.0f;
	float s_phase[2] = { 0.0f, 0.0f };
	unsigned s_lastMs = 0;
	float s_fixRain = -1.0f, s_fixWet = -1.0f;
	int s_log = -1;
	int s_debug = -1;

	const float AUTO_RAIN_CHANCE = 0.4f;		// share of matches with rain in auto mode (non-desert maps)
	const float AUTO_SAND_CHANCE = 0.35f;		// share of matches with a sandstorm on desert maps
	const float AUTO_DESERT_RAIN_CHANCE = 0.1f;	// rare rain on desert maps
	const float DESERT_SHARE = 0.35f;			// share of terrain cells with desert / sand textures for a desert map
	const float SNOW_SHARE = 0.3f;				// share of terrain cells with snow / ice / winter textures for a snow map
	const float WET_UP_SECONDS = 25.0f;
	const float DRY_SECONDS = 150.0f;
	const float RAIN_FOLLOW_SECONDS = 6.0f;
	const float SAND_FOLLOW_SECONDS = 3.0f;

	void readEnv()
	{
		if (s_log >= 0)
			return;
		const char *l = getenv("GX_WEATHER_LOG");
		s_log = l ? atoi(l) : 0;
		const char *d = getenv("GX_WEATHER_DEBUG");
		s_debug = d ? atoi(d) : 0;
		if (const char *e = getenv("GX_WEATHER"))
			sscanf(e, "%f,%f", &s_fixRain, &s_fixWet);
		if (const char *e = getenv("GX_LIGHTNING"))
			sscanf(e, "%f,%f,%f,%f", &s_ltThreshold, &s_ltMinGap, &s_ltMaxGap, &s_ltGain);
		if (const char *e = getenv("GX_LIGHTNING_TEST"))
			s_ltTest = atoi(e);
	}

	float frand() { return (float)(rand() % 10000) / 10000.0f; }

	// advances the lightning by dt; returns this frame's flash 0..1
	float updateLightning(float dt, float rain)
	{
		if (s_ltTest == 2)	// still shots: a constant flash of 'gain'
			return s_ltGain < 1.0f ? s_ltGain : 1.0f;
		const float storm = s_ltTest ? 1.0f : (rain - s_ltThreshold) / (1.0f - s_ltThreshold);
		if (s_ltAge >= 0.0f)
		{
			s_ltAge += dt;
			if (s_ltAge > 0.7f)
				s_ltAge = -1.0f;
		}
		else if (storm > 0.0f)
		{
			s_ltNext -= dt;
			if (s_ltNext <= 0.0f)
			{
				const float s = storm < 1.0f ? storm : 1.0f;
				s_ltNext = s_ltTest ? 3.0f : s_ltMaxGap + (s_ltMinGap - s_ltMaxGap) * s + frand() * 6.0f;
				s_ltAge = 0.0f;
				const bool near = frand() < 0.3f;
				s_ltAmp = near ? 0.7f + 0.3f * frand() : 0.2f + 0.25f * frand();
				s_ltPulses = 2 + (frand() < 0.5f ? 1 : 0);
				s_ltPulseT[0] = 0.0f;
				s_ltPulseA[0] = 1.0f;
				for (int i = 1; i < s_ltPulses; ++i)
				{
					s_ltPulseT[i] = s_ltPulseT[i - 1] + 0.06f + 0.08f * frand();
					s_ltPulseA[i] = 0.45f + 0.5f * frand();
				}
				if (s_log > 0)
					fprintf(stderr, "GX_WEATHER lightning: amp %.2f pulses %d (rain %.2f)\n", s_ltAmp, s_ltPulses, rain);
			}
		}
		if (s_ltAge < 0.0f)
			return 0.0f;
		float f = 0.0f;
		for (int i = 0; i < s_ltPulses; ++i)
		{
			const float t = s_ltAge - s_ltPulseT[i];
			if (t >= 0.0f)
				f += s_ltPulseA[i] * expf(-t / 0.07f);
		}
		f *= s_ltAmp * s_ltGain;
		return f < 1.0f ? f : 1.0f;
	}

	// share of the height map cells whose base tile comes from a texture class whose name has one of the keywords
	float classShare(const char *const *keys, int numKeys)
	{
		WorldHeightMap *map = TheTerrainRenderObject ? TheTerrainRenderObject->getMap() : nullptr;
		if (!map)
			return 0.0f;
		const Int classes = map->getNumTextureClassesGX();
		std::vector<char> desert(classes > 0 ? classes : 1, 0);
		for (Int c = 0; c < classes; ++c)
		{
			std::string name(map->getTextureClassGX(c).name.str());
			for (char &ch : name)
				ch = (char)tolower((unsigned char)ch);
			desert[c] = 0;
			for (int k = 0; k < numKeys; ++k)
				if (name.find(keys[k]) != std::string::npos)
					desert[c] = 1;
		}
		Int total = 0, hits = 0;
		for (Int y = 0; y < map->getYExtent() - 1; y += 2)
			for (Int x = 0; x < map->getXExtent() - 1; x += 2)
			{
				const Int t = map->getTileNdxGX(x, y);
				if (t < 0)
					continue;
				++total;
				for (Int c = 0; c < classes; ++c)
				{
					const TXTextureClass &tc = map->getTextureClassGX(c);
					if (tc.firstTile >= 0 && (t >> 2) >= tc.firstTile && (t >> 2) < tc.firstTile + tc.numTiles)
					{
						hits += desert[c];
						break;
					}
				}
			}
		return total > 0 ? (float)hits / (float)total : 0.0f;
	}
}

void W3DWeather::reset()
{
	s_resolved = false;
	s_kind = KIND_NONE;
	s_rain = s_sand = s_wet = s_snowCover = s_snowFall = 0.0f;
	s_lastMs = 0;
	s_flash = 0.0f;	// GeneralsX @feature dhaap 11/12/2026 ModernWeather lightning
	s_ltAge = -1.0f;
	s_ltNext = 4.0f;
}

void W3DWeather::update()
{
	readEnv();
	const unsigned ms = WW3D::Get_Sync_Time();
	s_time = (float)(ms % 600000u) * 0.001f;
	// GeneralsX @feature dhaap 24/12/2026 GraphicsMaster: the weather keeps running under the classic view (the passes do not draw)
	const int userMode = TheGlobalData && GraphicsMaster::userOn(TheGlobalData->m_modernRenderer) ? GraphicsMaster::userInt(TheGlobalData->m_modernWeather) : 0;
	if (!TheGlobalData || userMode == 0)
	{
		s_rain = s_sand = s_wet = s_overcast = s_snowCover = s_snowFall = 0.0f;
		s_resolved = false;
		SunShadowMapClass::Set_Overcast(0.0f);
		s_flash = 0.0f;
		s_ltAge = -1.0f;
		SunShadowMapClass::Set_Flash(0.0f);
		return;
	}
	float dt = s_lastMs ? (float)(ms - s_lastMs) * 0.001f : 0.0f;
	s_lastMs = ms;
	if (dt < 0.0f || dt > 0.25f)
		dt = 0.0f;

	if (!s_resolved)
	{
		s_resolved = true;
		const int mode = userMode;
		const bool snowMap = TheWeatherSetting->m_snowEnabled != FALSE;
		static const char *const desertKeys[] = { "desert", "sand", "dune" };
		static const char *const snowKeys[] = { "snow", "ice", "winter", "frozen" };
		s_desertShare = classShare(desertKeys, 3);
		s_snowShare = classShare(snowKeys, 4);
		const bool snowTerrain = s_snowShare >= SNOW_SHARE;
		const bool desert = s_desertShare >= DESERT_SHARE;
		srand((unsigned)ms * 2654435761u + 12345u);
		if (mode == 2)
			s_kind = KIND_RAIN;
		else if (mode == 3)
			s_kind = KIND_SAND;
		else if (mode == 4)
			s_kind = KIND_SNOW;
		else if (snowMap || snowTerrain)
			s_kind = KIND_SNOW;	// winter maps: snow on roofs / trees / vehicles to match the painted terrain
		else
		{
			const float r = frand();
			if (desert)
				s_kind = r < AUTO_SAND_CHANCE ? KIND_SAND : (r < AUTO_SAND_CHANCE + AUTO_DESERT_RAIN_CHANCE ? KIND_RAIN : KIND_NONE);
			else
				s_kind = r < AUTO_RAIN_CHANCE ? KIND_RAIN : KIND_NONE;
		}
		s_base = (mode == 2 || mode == 3) ? 0.85f : 0.5f + 0.5f * frand();
		s_phase[0] = frand() * 6.283f;
		s_phase[1] = frand() * 6.283f;
		const float windAngle = frand() * 6.283f;
		s_wind[0] = cosf(windAngle);
		s_wind[1] = sinf(windAngle);
		// the match starts in the weather: ground already wet
		s_rain = s_kind == KIND_RAIN ? s_base : 0.0f;
		s_sand = s_kind == KIND_SAND ? s_base : 0.0f;
		s_wet = s_kind == KIND_RAIN ? 1.0f : 0.0f;
		s_snowCover = s_kind == KIND_SNOW ? (mode == 4 ? 0.85f : 0.75f) : 0.0f;
		s_snowFall = (s_kind == KIND_SNOW && mode == 4) ? 0.7f : 0.0f;	// winter maps keep their own snowfall (if any)
		s_overcast = s_kind == KIND_RAIN ? (s_rain * 1.6f < 1.0f ? s_rain * 1.6f : 1.0f) : 0.75f * s_sand + 0.6f * s_snowFall;
		if (s_log > 0)
			fprintf(stderr, "GX_WEATHER mode %d snowMap %d desert %.2f snow %.2f -> kind %d (1 rain, 2 sand, 3 snow) strength %.2f\n",
				mode, snowMap ? 1 : 0, s_desertShare, s_snowShare, s_kind, s_base);
	}

	float ocTarget = 0.0f;
	if (s_kind == KIND_RAIN)
	{
		// slow showers: two long sine periods (about 2.5 and 6 minutes)
		const float shower = 0.5f + 0.3f * sinf(s_time * 0.042f + s_phase[0]) + 0.2f * sinf(s_time * 0.017f + s_phase[1]);
		const float target = s_base * (0.35f + 0.65f * shower);
		s_rain += (target - s_rain) * (dt / RAIN_FOLLOW_SECONDS);
		const float wetTarget = s_rain > 0.15f ? 1.0f : 0.0f;
		s_wet += (wetTarget - s_wet) * (dt / (wetTarget > s_wet ? WET_UP_SECONDS : DRY_SECONDS));
		if (s_fixRain >= 0.0f)
			s_rain = s_fixRain;
		if (s_fixWet >= 0.0f)
			s_wet = s_fixWet;
		ocTarget = s_rain * 1.6f < 1.0f ? s_rain * 1.6f : 1.0f;
	}
	else if (s_kind == KIND_SAND)
	{
		// gusts: periods of about 40 s and 15 s over a slow swell (~3 min)
		const float gust = 0.5f + 0.25f * sinf(s_time * 0.157f + s_phase[0]) + 0.15f * sinf(s_time * 0.42f + s_phase[1])
			+ 0.1f * sinf(s_time * 0.035f);
		const float target = s_base * (0.5f + 0.5f * gust);
		s_sand += (target - s_sand) * (dt / SAND_FOLLOW_SECONDS);
		if (s_fixRain >= 0.0f)
			s_sand = s_fixRain;
		s_rain = s_wet = 0.0f;
		ocTarget = 0.75f * s_sand;
	}
	else if (s_kind == KIND_SNOW)
	{
		s_rain = s_sand = s_wet = 0.0f;
		if (s_fixRain >= 0.0f && s_snowFall > 0.0f)
			s_snowFall = s_fixRain;
		if (s_fixWet >= 0.0f)
			s_snowCover = s_fixWet;
		ocTarget = 0.6f * s_snowFall;
	}
	else
		s_rain = s_sand = s_wet = 0.0f;
	s_overcast += (ocTarget - s_overcast) * (s_fixRain >= 0.0f ? 1.0f : dt / OVERCAST_FOLLOW_SECONDS);
	SunShadowMapClass::Set_Overcast(s_overcast);
	s_flash = s_kind == KIND_RAIN ? updateLightning(dt, s_rain) : 0.0f;	// GeneralsX @feature dhaap 11/12/2026 ModernWeather lightning
	SunShadowMapClass::Set_Flash(s_flash);
}

float W3DWeather::rain() { return s_rain; }
float W3DWeather::sand() { return s_sand; }
float W3DWeather::snowCover() { return s_snowCover; }
float W3DWeather::snowFall() { return s_snowFall; }
void W3DWeather::wind(float &x, float &y) { x = s_wind[0]; y = s_wind[1]; }
float W3DWeather::wetness() { return s_wet; }
float W3DWeather::overcast() { return s_overcast; }
float W3DWeather::lightning() { return s_flash; }
float W3DWeather::time() { return s_time; }
int W3DWeather::debugMode() { readEnv(); return s_debug; }

// ---- W3DPostProcess passes ----------------------------------------------------------------------------------------

namespace
{
	struct WetTune { float darken, reflectance, ripple, puddleScale, puddleAmount; };
	struct RainTune { float alpha, cellPx, widthPx, length, speed; };
	const WetTune &wetTune()
	{
		static WetTune t = { 0.32f, 0.25f, 0.8f, 60.0f, 0.75f };
		static bool read = false;
		if (!read)
		{
			read = true;
			if (const char *e = getenv("GX_WEATHER_WET"))
				sscanf(e, "%f,%f,%f,%f,%f", &t.darken, &t.reflectance, &t.ripple, &t.puddleScale, &t.puddleAmount);
		}
		return t;
	}
	struct SnowTune { float amount, terrain, props, units, noiseScale, albedoHDR, albedoLDR, sparkle; };
	const SnowTune &snowTune()
	{
		static SnowTune t = { 1.0f, 0.6f, 1.0f, 0.55f, 30.0f, 0.9f, 0.95f, 0.6f };
		static bool read = false;
		if (!read)
		{
			read = true;
			if (const char *e = getenv("GX_WEATHER_SNOW"))
				sscanf(e, "%f,%f,%f,%f,%f", &t.amount, &t.terrain, &t.props, &t.units, &t.noiseScale);
		}
		return t;
	}
	struct SandTune { float density, height, maxFog, noiseScale, windSpeed; };
	const SandTune &sandTune()
	{
		static SandTune t = { 0.0055f, 80.0f, 0.62f, 170.0f, 90.0f };	// GeneralsX @feature dhaap 25/12/2026 thinner (0.007, 0.75): team and ground colours stay readable
		static bool read = false;
		if (!read)
		{
			read = true;
			if (const char *e = getenv("GX_WEATHER_SAND"))
				sscanf(e, "%f,%f,%f,%f,%f", &t.density, &t.height, &t.maxFog, &t.noiseScale, &t.windSpeed);
		}
		return t;
	}
	const RainTune &rainTune()
	{
		static RainTune t = { 0.28f, 34.0f, 1.3f, 14.0f, 120.0f };
		static bool read = false;
		if (!read)
		{
			read = true;
			if (const char *e = getenv("GX_WEATHER_RAIN"))
				sscanf(e, "%f,%f,%f,%f,%f", &t.alpha, &t.cellPx, &t.widthPx, &t.length, &t.speed);
		}
		return t;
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
}

bool W3DPostProcess::wantWeatherWet() const
{
	return TheGlobalData && TheGlobalData->isModernWeather() && m_psWeatherWet && W3DWeather::wetness() > 0.003f;
}

void W3DPostProcess::renderWeatherWet(IDirect3DSurface8 *sceneTarget, IDirect3DSurface8 *sceneDepth)
{
	if (!wantWeatherWet() || !getGBufferTexture() || !m_opaqueTexture)
		return;
	const WetTune &t = wetTune();
	LPDIRECT3DDEVICE8 pDev = DX8Wrapper::_Get_D3D_Device8();
	const Vector4 &recon = SceneDepthClass::Get_Reconstruct();
	const float zfar = SceneDepthClass::Get_Far();
	const bool envOk = m_envValid && m_envCube;

	for (int stage = 0; stage < 4; ++stage)
	{
		const bool lin = stage == 1 || stage == 3;
		DX8Wrapper::Set_DX8_Texture_Stage_State(stage, D3DTSS_ADDRESSU, D3DTADDRESS_CLAMP);
		DX8Wrapper::Set_DX8_Texture_Stage_State(stage, D3DTSS_ADDRESSV, D3DTADDRESS_CLAMP);
		DX8Wrapper::Set_DX8_Texture_Stage_State(stage, D3DTSS_MINFILTER, lin ? D3DTEXF_LINEAR : D3DTEXF_POINT);
		DX8Wrapper::Set_DX8_Texture_Stage_State(stage, D3DTSS_MAGFILTER, lin ? D3DTEXF_LINEAR : D3DTEXF_POINT);
		DX8Wrapper::Set_DX8_Texture_Stage_State(stage, D3DTSS_MIPFILTER, stage == 3 ? D3DTEXF_LINEAR : D3DTEXF_NONE);
	}
	pDev->SetRenderTarget(sceneTarget, sceneDepth);
	D3DVIEWPORT8 vp = { 0, 0, (DWORD)m_sceneWidth, (DWORD)m_sceneHeight, 0.0f, 1.0f };
	pDev->SetViewport(&vp);
	pDev->SetTexture(0, SceneDepthClass::Peek_Texture());
	pDev->SetTexture(1, m_opaqueTexture);
	bindGBufferStage(2);
	pDev->SetTexture(3, envOk ? m_envCube : nullptr);
	const int debug = W3DWeather::debugMode() == 1 ? 1 : 0;
	const float c0[4] = { recon.X, recon.Y, recon.Z, recon.W };
	const float c1[4] = { zfar, 160.0f, 8.0f, 0.6f };
	const float c2[4] = { 1.0f / (float)m_sceneWidth, 1.0f / (float)m_sceneHeight, isHDRScene() ? 1.0f : 0.0f, (float)debug };
	const float c3[4] = { W3DWeather::wetness(), W3DWeather::rain(), W3DWeather::time(), envOk ? 1.0f : 0.0f };
	const float c8[4] = { 0.55f, 0.6f, 0.66f, t.puddleAmount };
	const float c9[4] = { t.darken, t.reflectance, t.ripple, t.puddleScale };
	pDev->SetPixelShaderConstant(0, c0, 1);
	pDev->SetPixelShaderConstant(1, c1, 1);
	pDev->SetPixelShaderConstant(2, c2, 1);
	pDev->SetPixelShaderConstant(3, c3, 1);
	setGBufferConstants(4, 7);
	pDev->SetPixelShaderConstant(8, c8, 1);
	pDev->SetPixelShaderConstant(9, c9, 1);
	{
		// GeneralsX @feature dhaap 11/12/2026 ModernWeather: drop splashes, GX_WEATHER_SPLASH=strength,cell,rate
		static float sp[3] = { 1.0f, 3.5f, 3.0f };
		static bool spRead = false;
		if (!spRead)
		{
			spRead = true;
			if (const char *e = getenv("GX_WEATHER_SPLASH"))
				sscanf(e, "%f,%f,%f", &sp[0], &sp[1], &sp[2]);
			sp[1] = sp[1] > 0.2f ? sp[1] : 0.2f;
		}
		const float c13[4] = { sp[0], sp[1], sp[2], 0.0f };
		pDev->SetPixelShaderConstant(13, c13, 1);
	}
	bindShroud(4);	// GeneralsX @bugfix dhaap 26/12/2026 no puddles or splashes over unexplored ground
	DX8Wrapper::Set_DX8_Render_State(D3DRS_SRCBLEND, D3DBLEND_ONE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_DESTBLEND, D3DBLEND_SRCALPHA);
	drawFullscreenSM3(m_psWeatherWet, m_sceneWidth, m_sceneHeight, true,
		D3DCOLORWRITEENABLE_RED | D3DCOLORWRITEENABLE_GREEN | D3DCOLORWRITEENABLE_BLUE);
	for (int stage = 0; stage < 4; ++stage)
		pDev->SetTexture(stage, nullptr);
	unbindShroud(4);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_ALPHABLENDENABLE, FALSE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_SRCBLEND, D3DBLEND_ONE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_DESTBLEND, D3DBLEND_ZERO);
	static bool s_logged = false;
	if (!s_logged)
	{
		s_logged = true;
		fprintf(stderr, "[POST_PROCESS] ModernWeather: wet surfaces active (env cube %d, HDR %d)\n", envOk ? 1 : 0, isHDRScene() ? 1 : 0);
	}
}

bool W3DPostProcess::applyWeatherRain(IDirect3DSurface8 *target)
{
	if (!target || !m_vsFullscreenSM3 || !m_psWeatherRain || !TheGlobalData || !TheGlobalData->isModernWeather())
		return false;
	const bool sand = W3DWeather::sand() > 0.005f;	// sandstorm: the same streaks as wind-driven grit
	const bool snow = !sand && W3DWeather::snowFall() > 0.005f;	// falling snow: slow, short, wide flakes
	const float intensity = sand ? W3DWeather::sand() : (snow ? W3DWeather::snowFall() : W3DWeather::rain());
	if (intensity <= 0.005f && W3DWeather::debugMode() != 2)
		return false;
	if (!SceneDepthClass::Is_Valid() || SceneDepthClass::Get_Width() != m_sceneWidth || SceneDepthClass::Get_Height() != m_sceneHeight)
		return false;
	const RainTune &t = rainTune();
	LPDIRECT3DDEVICE8 pDev = DX8Wrapper::_Get_D3D_Device8();
	const Vector4 &recon = SceneDepthClass::Get_Reconstruct();
	const float zfar = SceneDepthClass::Get_Far();
	const Matrix3D &cam = SceneDepthClass::Get_Camera_Transform();
	const float camAbove = cam[2][3] - m_fogRefZ;
	const float nearest = camAbove * 0.12f > 25.0f ? camAbove * 0.12f : 25.0f;

	DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_ADDRESSU, D3DTADDRESS_CLAMP);
	DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_ADDRESSV, D3DTADDRESS_CLAMP);
	DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_MINFILTER, D3DTEXF_POINT);
	DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_MAGFILTER, D3DTEXF_POINT);
	DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_MIPFILTER, D3DTEXF_NONE);
	pDev->SetRenderTarget(target, nullptr);
	D3DVIEWPORT8 vp = { 0, 0, (DWORD)m_sceneWidth, (DWORD)m_sceneHeight, 0.0f, 1.0f };
	pDev->SetViewport(&vp);
	pDev->SetTexture(0, SceneDepthClass::Peek_Texture());
	const int debug = W3DWeather::debugMode() == 2 ? 1 : 0;
	const float c0[4] = { recon.X, recon.Y, recon.Z, recon.W };
	float wx, wy;
	W3DWeather::wind(wx, wy);
	const float c1[4] = { zfar, W3DWeather::time(), intensity, (float)debug };
	float c5[4] = { 0.78f, 0.8f, 0.84f, t.alpha };
	float c6[4] = { 9.0f, 4.0f, t.speed, t.length };
	float c7[4] = { nearest, 1.6f, t.cellPx, t.widthPx };
	float c8[4] = { 0.6f, 0.63f, 0.67f, 0.18f };
	float ladderStep = 0.0f, ladderFrac = 0.0f;	// snow: fixed layer depths (WeatherFlakesPS)
	if (sand)
	{
		// grit: lines leaned ~3:1 with the wind (near horizontal), short, sand coloured, no curtain (WeatherSandPS)
		const SandTune &st = sandTune();
		c5[0] = 0.84f; c5[1] = 0.7f; c5[2] = 0.52f; c5[3] = 0.3f;
		c6[0] = wx * st.windSpeed * 0.9f; c6[1] = wy * st.windSpeed * 0.9f; c6[2] = st.windSpeed * 0.3f; c6[3] = 4.0f;
		c7[2] = 26.0f; c7[3] = 1.3f;
		c8[3] = 0.0f;
	}
	else if (snow)
	{
		// GeneralsX @bugfix dhaap 26/12/2026 WeatherFlakesPS: flakes and the snow haze take the light of the map (a fixed white
		// glowed at night and in front of smoke): sky and sun reach a flake from all sides, so it is at least as bright as snow on the ground
		const GlobalData::TerrainLighting &sun = TheGlobalData->m_terrainLighting[(Int)TheGlobalData->m_timeOfDay][0];
		const float raw[3] = { sun.ambient.red + sun.diffuse.red, sun.ambient.green + sun.diffuse.green, sun.ambient.blue + sun.diffuse.blue };
		float light[3];
		for (int i = 0; i < 3; ++i)
		{
			light[i] = std::min(1.0f, raw[i]);
			if (isHDRScene())
				light[i] = powf(light[i], 1.0f / 2.2f);	// linear light, stored gamma encoded (as WeatherSnowPS)
		}
		// a little over the lit snow behind them, more at night (the haze and night grade take some of it back)
		const float over = 1.2f + 0.55f * W3DTimeOfDay::night();
		c5[0] = 0.96f * over * light[0]; c5[1] = 0.98f * over * light[1]; c5[2] = over * light[2]; c5[3] = 0.75f;
		c6[0] = wx * 7.0f; c6[1] = wy * 7.0f; c6[2] = 15.0f; c6[3] = 0.06f;
		const float ratio = 1.7f;
		const float rung = logf(nearest / 25.0f) / logf(ratio);
		ladderStep = floorf(rung);
		ladderFrac = rung - ladderStep;
		c7[0] = 25.0f * powf(ratio, ladderStep); c7[1] = ratio; c7[2] = 24.0f; c7[3] = 1.9f;
		c8[0] = 0.86f * light[0]; c8[1] = 0.89f * light[1]; c8[2] = 0.94f * light[2]; c8[3] = 0.12f;
	}
	float c9[4] = { fabsf(recon.X) / (float)m_sceneWidth, 900.0f, (sand || snow) ? 0.0f : W3DWeather::lightning(), 0.0f };	// .z: lightning flash (E6)
	if (snow)
	{
		c9[2] = ladderStep;
		c9[3] = ladderFrac;
	}
	pDev->SetPixelShaderConstant(0, c0, 1);
	pDev->SetPixelShaderConstant(1, c1, 1);
	setCameraRows(pDev, 2);
	pDev->SetPixelShaderConstant(5, c5, 1);
	pDev->SetPixelShaderConstant(6, c6, 1);
	pDev->SetPixelShaderConstant(7, c7, 1);
	pDev->SetPixelShaderConstant(8, c8, 1);
	pDev->SetPixelShaderConstant(9, c9, 1);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_SRCBLEND, D3DBLEND_ONE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_DESTBLEND, D3DBLEND_SRCALPHA);
	bindShroud(1);	// GeneralsX @bugfix dhaap 26/12/2026 no streaks or curtain over unexplored ground
	drawFullscreenSM3(snow && m_psWeatherFlakes ? m_psWeatherFlakes : m_psWeatherRain, m_sceneWidth, m_sceneHeight, true);
	unbindShroud(1);
	pDev->SetTexture(0, nullptr);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_ALPHABLENDENABLE, FALSE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_COLORWRITEENABLE, 0xF);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_SRCBLEND, D3DBLEND_ONE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_DESTBLEND, D3DBLEND_ZERO);
	static bool s_logged = false;
	if (!s_logged)
	{
		s_logged = true;
		fprintf(stderr, "[POST_PROCESS] ModernWeather: rain active (rain %.2f wet %.2f, nearest layer %.0f)\n",
			W3DWeather::rain(), W3DWeather::wetness(), nearest);
	}
	return true;
}

// Sandstorm dust (WeatherSandPS): before the grit streaks, after fog / sun shafts
bool W3DPostProcess::applyWeatherSand(IDirect3DSurface8 *target)
{
	if (!target || !m_vsFullscreenSM3 || !m_psWeatherSand || !TheGlobalData || !TheGlobalData->isModernWeather())
		return false;
	if (W3DWeather::sand() <= 0.005f)
		return false;
	if (!SceneDepthClass::Is_Valid() || SceneDepthClass::Get_Width() != m_sceneWidth || SceneDepthClass::Get_Height() != m_sceneHeight)
		return false;
	const SandTune &t = sandTune();
	LPDIRECT3DDEVICE8 pDev = DX8Wrapper::_Get_D3D_Device8();
	const Vector4 &recon = SceneDepthClass::Get_Reconstruct();
	const float zfar = SceneDepthClass::Get_Far();
	float wx, wy;
	W3DWeather::wind(wx, wy);

	DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_ADDRESSU, D3DTADDRESS_CLAMP);
	DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_ADDRESSV, D3DTADDRESS_CLAMP);
	DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_MINFILTER, D3DTEXF_POINT);
	DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_MAGFILTER, D3DTEXF_POINT);
	DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_MIPFILTER, D3DTEXF_NONE);
	pDev->SetRenderTarget(target, nullptr);
	D3DVIEWPORT8 vp = { 0, 0, (DWORD)m_sceneWidth, (DWORD)m_sceneHeight, 0.0f, 1.0f };
	pDev->SetViewport(&vp);
	pDev->SetTexture(0, SceneDepthClass::Peek_Texture());
	const int debug = W3DWeather::debugMode() == 3 ? 1 : 0;
	const float c0[4] = { recon.X, recon.Y, recon.Z, recon.W };
	const float c1[4] = { zfar, W3DWeather::time(), W3DWeather::sand(), (float)debug };
	const float c5[4] = { 0.80f, 0.64f, 0.45f, t.maxFog };
	const float c6[4] = { wx, wy, t.windSpeed, t.noiseScale };
	const float c7[4] = { m_fogRefZ, t.height, t.density, 2500.0f };
	const float c8[4] = { 0.50f, 0.38f, 0.26f, 0.0f };
	pDev->SetPixelShaderConstant(0, c0, 1);
	pDev->SetPixelShaderConstant(1, c1, 1);
	setCameraRows(pDev, 2);
	pDev->SetPixelShaderConstant(5, c5, 1);
	pDev->SetPixelShaderConstant(6, c6, 1);
	pDev->SetPixelShaderConstant(7, c7, 1);
	pDev->SetPixelShaderConstant(8, c8, 1);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_SRCBLEND, D3DBLEND_ONE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_DESTBLEND, D3DBLEND_SRCALPHA);
	bindShroud(1);	// GeneralsX @bugfix dhaap 26/12/2026 no dust over unexplored ground
	drawFullscreenSM3(m_psWeatherSand, m_sceneWidth, m_sceneHeight, debug == 0);
	unbindShroud(1);
	pDev->SetTexture(0, nullptr);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_ALPHABLENDENABLE, FALSE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_COLORWRITEENABLE, 0xF);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_SRCBLEND, D3DBLEND_ONE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_DESTBLEND, D3DBLEND_ZERO);
	static bool s_logged = false;
	if (!s_logged)
	{
		s_logged = true;
		fprintf(stderr, "[POST_PROCESS] ModernWeather: sandstorm active (sand %.2f, ref z %.1f)\n", W3DWeather::sand(), m_fogRefZ);
	}
	return true;
}

// Snow cover (WeatherSnowPS): in the scene at the AO split, after the wet pass slot
bool W3DPostProcess::wantWeatherSnow() const
{
	return TheGlobalData && TheGlobalData->isModernWeather() && m_psWeatherSnow && W3DWeather::snowCover() > 0.003f;
}

void W3DPostProcess::renderWeatherSnow(IDirect3DSurface8 *sceneTarget, IDirect3DSurface8 *sceneDepth)
{
	if (!wantWeatherSnow() || !getGBufferTexture() || !m_opaqueTexture)
		return;
	const SnowTune &t = snowTune();
	LPDIRECT3DDEVICE8 pDev = DX8Wrapper::_Get_D3D_Device8();
	const Vector4 &recon = SceneDepthClass::Get_Reconstruct();
	const float zfar = SceneDepthClass::Get_Far();
	const bool shadows = SunShadowMapClass::Is_Active() && SunShadowMapClass::Peek_Texture() != nullptr;
	const Int tod = (Int)TheGlobalData->m_timeOfDay;
	const GlobalData::TerrainLighting &sun = TheGlobalData->m_terrainLighting[tod][0];
	const bool hdr = isHDRScene();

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
	pDev->SetTexture(1, m_opaqueTexture);
	DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_MINFILTER, D3DTEXF_LINEAR);
	DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_MAGFILTER, D3DTEXF_LINEAR);
	bindGBufferStage(2);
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
	const int debug = W3DWeather::debugMode() == 4 ? 1 : 0;
	const float c0[4] = { recon.X, recon.Y, recon.Z, recon.W };
	const float c1[4] = { zfar, hdr ? 1.0f : 0.0f, (float)debug, shadows ? 1.0f : 0.0f };
	const float c14[4] = { sun.diffuse.red, sun.diffuse.green, sun.diffuse.blue, W3DWeather::time() };
	const float c15[4] = { sun.ambient.red, sun.ambient.green, sun.ambient.blue, W3DWeather::snowCover() * t.amount };
	const float c16[4] = { t.terrain, t.props, t.units, t.noiseScale };
	const float a = hdr ? t.albedoHDR : t.albedoLDR;
	const float c17[4] = { a * 0.97f, a * 0.99f, a, t.sparkle };
	pDev->SetPixelShaderConstant(0, c0, 1);
	pDev->SetPixelShaderConstant(1, c1, 1);
	setCameraRows(pDev, 18);
	float gp[4];
	getGBufferParams(gp);
	pDev->SetPixelShaderConstant(21, gp, 1);
	pDev->SetPixelShaderConstant(14, c14, 1);
	pDev->SetPixelShaderConstant(15, c15, 1);
	pDev->SetPixelShaderConstant(16, c16, 1);
	pDev->SetPixelShaderConstant(17, c17, 1);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_SRCBLEND, D3DBLEND_ONE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_DESTBLEND, D3DBLEND_SRCALPHA);
	bindShroud(4);	// GeneralsX @bugfix dhaap 26/12/2026 no snow cover over unexplored ground
	drawFullscreenSM3(m_psWeatherSnow, m_sceneWidth, m_sceneHeight, debug == 0,
		D3DCOLORWRITEENABLE_RED | D3DCOLORWRITEENABLE_GREEN | D3DCOLORWRITEENABLE_BLUE);
	unbindShroud(4);
	for (int stage = 0; stage < 9; ++stage)
		pDev->SetTexture(stage, nullptr);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_ALPHABLENDENABLE, FALSE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_SRCBLEND, D3DBLEND_ONE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_DESTBLEND, D3DBLEND_ZERO);
	static bool s_logged = false;
	if (!s_logged)
	{
		s_logged = true;
		fprintf(stderr, "[POST_PROCESS] ModernWeather: snow cover active (cover %.2f, shadow map %d, HDR %d)\n",
			W3DWeather::snowCover(), shadows ? 1 : 0, hdr ? 1 : 0);
	}
}
