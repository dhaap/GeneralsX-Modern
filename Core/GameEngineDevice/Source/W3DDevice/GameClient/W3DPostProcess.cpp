/*
**	Command & Conquer Generals Zero Hour(tm)
**	Copyright 2026 Electronic Arts Inc.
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

// FILE: W3DPostProcess.cpp ///////////////////////////////////////////////////
// GeneralsX @feature fbraz3 08/10/2026 Post-processing pipeline implementation for GeneralsX.
///////////////////////////////////////////////////////////////////////////////

#include "W3DDevice/GameClient/W3DNukeFX.h"
#include "W3DDevice/GameClient/W3DParticleCannonFX.h"
#include "W3DDevice/GameClient/W3DPostProcess.h"
#include "W3DDevice/GameClient/W3DWeather.h"	// GeneralsX @feature dhaap 10/12/2026 ModernWeather
#include "W3DDevice/GameClient/W3DLightCones.h"	// GeneralsX @feature dhaap 11/12/2026 ModernLightCones
#include "W3DDevice/GameClient/W3DCloudShadows.h"	// GeneralsX @feature dhaap 11/12/2026 ModernCloudGaps
#include "W3DDevice/GameClient/W3DHeatHaze.h"	// GeneralsX @feature dhaap 08/12/2026 ModernHeatHaze
#include "W3DDevice/GameClient/W3DTimeOfDay.h"	// GeneralsX @feature dhaap 08/12/2026 ModernTimeOfDay
#include "W3DDevice/GameClient/W3DPostProcessShaders.h"
#include "W3DDevice/GameClient/W3DShaderBytecode.h"
#include "W3DDevice/GameClient/W3DModernSky.h"	// GeneralsX @feature dhaap 08/12/2026 ModernSky
#include "Common/GlobalData.h"
#include "GameClient/Display.h"
#include "GameClient/Water.h"
#include "WW3D2/softparticles.h"	// GeneralsX @bugfix dhaap 26/12/2026 
#include "WW3D2/dx8wrapper.h"
#include "WW3D2/ww3d.h"
#include "WW3D2/scenedepth.h"	// GeneralsX @feature dhaap 30/11/2026 ModernAO depth prepass
#include "WW3D2/sunshadowmap.h"	// GeneralsX @feature dhaap 30/11/2026 ModernContactShadows (shadow map test)
#include "WW3D2/shaderprogram.h"	// GeneralsX @feature dhaap 30/11/2026 ModernTonemap (ColorGrade rebalance)
#include "GameClient/View.h"	// GeneralsX @feature dhaap 30/11/2026 ModernAtmosphere (terrain height at the camera pivot)
#include "WW3D2/d3d9bridge.h"	// GeneralsX @feature dhaap 07/12/2026 ModernHDR (needs the D3D9 bridge for sRGB sampling)
#include "WW3D2/camera.h"	// GeneralsX @feature dhaap 07/12/2026 ModernGBuffer (depth row of the scene camera)
#include "W3DDevice/GameClient/W3DShroud.h"	// GeneralsX @bugfix dhaap 24/12/2026 bindShroud
#include "W3DDevice/GameClient/BaseHeightMap.h"	// GeneralsX @feature dhaap 08/12/2026 ModernHeightFog (map low-ground reference)
#include "W3DDevice/GameClient/WorldHeightMap.h"
#include "Common/MapObject.h"

#include <chrono>

#include <algorithm>
#include <stdio.h>
#include <stdlib.h>	// GeneralsX @feature dhaap 30/11/2026 getenv (GX_AO_DEBUG)
#include "Common/GraphicsMaster.h"	// GeneralsX @feature dhaap 24/12/2026 classic / modern view
#include "WW3D2/gxdevshaders.h"	// GeneralsX @feature dhaap 08/12/2026 GXDevControl hot reload / freeze

#include "WW3D2/colourtune.h"	// GeneralsX @feature dhaap 25/12/2026

W3DPostProcess *TheW3DPostProcess = nullptr;

// GeneralsX @feature dhaap 07/12/2026 ModernHDR tuning. GX_HDR="exposure,white,toe,hueKeep,refLog2Lum,adaptStrength,rangeUpEV,
// bloomIntensity,bloomBoost,bloomThreshold,hotThreshold,hotRange,adaptUp,adaptDown,rangeDownEV,saturation" overrides the defaults (read once); GX_HDR_DEBUG=3 shows
// the adapted exposure (grey = 0 EV), 1/2 = bloom / mask like GX_BLOOM_DEBUG; GX_HDR_LOG=1 logs the metered average.
struct HDRTune
{
	float exposure;			// base exposure (linear multiplier before the curve)
	float white;			// linear scene value that maps to display white
	float toe;				// toe gamma of the ACES fit (< 1 keeps the shadows of the original art)
	float hueKeep;			// 0 per channel, 1 max channel
	float refLog;			// log2 of the metered average luminance that needs no adaptation
	float adaptStrength;	// fraction of the difference to the reference that is compensated
	float rangeUpEV;		// clamp of the automatic part: at most this much brighter (dark views) ...
	float bloomIntensity;	// linear add of the bloom chain
	float bloomBoost;		// emissive-mask boost (as GX_BLOOM_BOOST)
	float bloomThreshold;	// bright pass threshold (linear)
	float hotThreshold;		// unmasked pixels above this linear value bloom too
	float hotRange;			// ... fading in over this range
	float adaptUp;			// EV per second, exposure going up (darker view)
	float adaptDown;		// EV per second, exposure going down (brighter view)
	float rangeDownEV;		// ... and at most this much darker (bright sand already sits at the top of the original look)
	float saturation;		// display-space saturation multiplier on top of the grade
};

static int getEnvInt(const char *name, int &cache);	// GeneralsX @feature dhaap 07/12/2026 ModernGBuffer (GX_GBUF_DEBUG in endSceneAndApply)

static const HDRTune &getHDRTune()
{
	// calibrated on the replay spots (town 0.47,0.48: metered log2 luminance -3.4; green base 0.12,0.51: -2.5; river -3.4)
	static HDRTune t = { 0.45f, 2.6f, 0.72f, 0.6f, -3.25f, 0.4f, 1.0f, 0.10f, 3.0f, 1.0f, 3.0f, 2.0f, 1.0f, 2.0f, 0.15f, 1.04f };
	static bool read = false;
	if (!read)
	{
		read = true;
		const char *env = getenv("GX_HDR");
		if (env && *env)
		{
			float *v = &t.exposure;
			const int n = sscanf(env, "%f,%f,%f,%f,%f,%f,%f,%f,%f,%f,%f,%f,%f,%f,%f,%f", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &v[6],
				&v[7], &v[8], &v[9], &v[10], &v[11], &v[12], &v[13], &v[14], &v[15]);
			fprintf(stderr, "[POST_PROCESS] GX_HDR: %d values\n", n);
		}
		if (t.white < 0.1f) t.white = 0.1f;
		if (t.toe < 0.2f) t.toe = 0.2f;
		if (t.hotRange < 0.01f) t.hotRange = 0.01f;
	}
	return t;
}

struct PostQuadVertex1 {
	float x, y, z, rhw;
	float u0, v0;
};

struct PostQuadVertex2 {
	float x, y, z, rhw;
	float u0, v0;
	float u1, v1;
};

struct PostQuadVertex4 {
	float x, y, z, rhw;
	float u0, v0;
	float u1, v1;
	float u2, v2;
	float u3, v3;
};

W3DPostProcess::W3DPostProcess()
	: m_initialized(false)
	, m_isSceneActive(false)
	, m_sceneWidth(0)
	, m_sceneHeight(0)
	, m_bloomWidth(0)
	, m_bloomHeight(0)
	, m_sceneTexture(nullptr)
	, m_sceneSurface(nullptr)
	, m_sceneDepthSurface(nullptr)
	, m_compositeTexture(nullptr)
	, m_compositeSurface(nullptr)
	, m_savedRenderTarget(nullptr)
	, m_savedDepthBuffer(nullptr)
	, m_psCopy(0)
	, m_psBloomExtract(0)
	, m_psBloomBlur4Tap(0)
	, m_psBloomComposite(0)
	, m_psBloomCompositeHDR(0)
	, m_psToneMapOnly(0)
	, m_psFXAA(0)
	, m_vsFullscreenSM3(0)
	, m_psColorGradeSM3(0)
	, m_gradeTexture(nullptr)
	, m_gradeSurface(nullptr)
	, m_psSceneAO(0)
	, m_psSceneAOComposite(0)
	, m_psSceneAOMultiply(0)	// GeneralsX @feature dhaap 30/11/2026
	, m_airInScene(false)	// GeneralsX @bugfix dhaap 26/12/2026 
	, m_aoAppliedInScene(false)
	, m_aoHalfTexture(nullptr)
	, m_aoHalfSurface(nullptr)
	, m_aoOutTexture(nullptr)
	, m_aoOutSurface(nullptr)
	, m_aoTargetsFailed(false)
	, m_psContactShadow(0)	// GeneralsX @feature dhaap 30/11/2026
	, m_psSSGI(0)
	, m_psSSGIComposite(0)
	, m_opaqueTexture(nullptr)
	, m_opaqueSurface(nullptr)
	, m_giHalfTexture(nullptr)
	, m_giHalfSurface(nullptr)
	, m_opaqueCopyValid(false)
	, m_pendingSkyCamera(nullptr)
	, m_pendingSkySRGBMask(0)
	, m_splitTargetsFailed(false)
	, m_psAtmosphere(0)	// GeneralsX @feature dhaap 30/11/2026
	, m_atmRefHeight(0.0f)
	, m_atmRefValid(false)
	, m_psAtmosphereFog(0)	// GeneralsX @feature dhaap 08/12/2026 ModernHeightFog / ModernSunShafts
	, m_psSky(0)	// GeneralsX @feature dhaap 08/12/2026 ModernSky
	, m_psLensFinish(0)	// GeneralsX @feature dhaap 08/12/2026 ModernLensFinish / ModernTiltShift
	, m_psLensFinishTilt(0)
	, m_tiltRefHeight(0.0f)
	, m_tiltRefValid(false)
	, m_psSunShaftsMask(0)
	, m_psSunShafts(0)
	, m_shaftTexture(nullptr)
	, m_shaftSurface(nullptr)
	, m_shaftTargetFailed(false)
	, m_fogRefMap(nullptr)
	, m_fogRefW(0)
	, m_fogRefH(0)
	, m_fogRefZ(0.0f)
	, m_fogScaleH(25.0f)
	, m_msaaColorSurface(nullptr)
	, m_msaaDepthSurface(nullptr)
	, m_isSceneMSAA(false)
	, m_msaaResolveFailed(false)
{
	m_bloomTexture[0] = nullptr;
	m_bloomTexture[1] = nullptr;
	m_bloomSurface[0] = nullptr;
	m_bloomSurface[1] = nullptr;
}

W3DPostProcess::~W3DPostProcess()
{
	DX8Wrapper::RemoveCleanupHook(this);
	releaseResources();

	LPDIRECT3DDEVICE8 pDev = DX8Wrapper::_Get_D3D_Device8();
	if (pDev)
	{
		if (m_psCopy) pDev->DeletePixelShader(m_psCopy);
		if (m_psBloomExtract) pDev->DeletePixelShader(m_psBloomExtract);
		if (m_psBloomBlur4Tap) pDev->DeletePixelShader(m_psBloomBlur4Tap);
		if (m_psBloomComposite) pDev->DeletePixelShader(m_psBloomComposite);
		if (m_psBloomCompositeHDR) pDev->DeletePixelShader(m_psBloomCompositeHDR);
		if (m_psToneMapOnly) pDev->DeletePixelShader(m_psToneMapOnly);
		if (m_psFXAA) pDev->DeletePixelShader(m_psFXAA);
		if (m_vsFullscreenSM3) pDev->DeleteVertexShader(m_vsFullscreenSM3);
		if (m_psColorGradeSM3) pDev->DeletePixelShader(m_psColorGradeSM3);
		if (m_psSceneAO) pDev->DeletePixelShader(m_psSceneAO);	// GeneralsX @feature dhaap 30/11/2026
		if (m_psSceneAOComposite) pDev->DeletePixelShader(m_psSceneAOComposite);
		if (m_psSceneAOMultiply) pDev->DeletePixelShader(m_psSceneAOMultiply);	// GeneralsX @feature dhaap 30/11/2026
		if (m_psAtmosphere) pDev->DeletePixelShader(m_psAtmosphere);	// GeneralsX @feature dhaap 30/11/2026
		if (m_psAtmosphereFog) pDev->DeletePixelShader(m_psAtmosphereFog);	// GeneralsX @feature dhaap 08/12/2026
		if (m_psSky) pDev->DeletePixelShader(m_psSky);	// GeneralsX @feature dhaap 08/12/2026 ModernSky
		if (m_psLensFinish) pDev->DeletePixelShader(m_psLensFinish);	// GeneralsX @feature dhaap 08/12/2026 ModernLensFinish / ModernTiltShift
		if (m_psLensFinishTilt) pDev->DeletePixelShader(m_psLensFinishTilt);
		if (m_psSunShaftsMask) pDev->DeletePixelShader(m_psSunShaftsMask);
		if (m_psSunShafts) pDev->DeletePixelShader(m_psSunShafts);
		if (m_psHeatHazeMask) pDev->DeletePixelShader(m_psHeatHazeMask);	// GeneralsX @feature dhaap 08/12/2026 ModernHeatHaze
		if (m_psHeatHaze) pDev->DeletePixelShader(m_psHeatHaze);
		if (m_psMotionBlur) pDev->DeletePixelShader(m_psMotionBlur);	// GeneralsX @feature dhaap 27/12/2026 ModernMotionBlur
		if (m_psReadability) pDev->DeletePixelShader(m_psReadability);	// GeneralsX @feature dhaap 08/12/2026 ModernReadability
		if (m_psContactShadow) pDev->DeletePixelShader(m_psContactShadow);	// GeneralsX @feature dhaap 30/11/2026
		if (m_psSSGI) pDev->DeletePixelShader(m_psSSGI);
		if (m_psSSGIComposite) pDev->DeletePixelShader(m_psSSGIComposite);
		// GeneralsX @feature dhaap 30/11/2026 ModernBloom
		if (m_psBloomClear) pDev->DeletePixelShader(m_psBloomClear);
		if (m_psBloomPrefilter) pDev->DeletePixelShader(m_psBloomPrefilter);
		if (m_psBloomDown) pDev->DeletePixelShader(m_psBloomDown);
		if (m_psBloomUp) pDev->DeletePixelShader(m_psBloomUp);
		// GeneralsX @feature dhaap 07/12/2026 ModernHDR
		if (m_psBloomPrefilterHDR) pDev->DeletePixelShader(m_psBloomPrefilterHDR);
		if (m_psExposureLum) pDev->DeletePixelShader(m_psExposureLum);
		if (m_psExposureReduce) pDev->DeletePixelShader(m_psExposureReduce);
		if (m_psExposureAdapt) pDev->DeletePixelShader(m_psExposureAdapt);
		if (m_psColorGradeHDR) pDev->DeletePixelShader(m_psColorGradeHDR);
		if (m_psGBufDebug) pDev->DeletePixelShader(m_psGBufDebug);	// GeneralsX @feature dhaap 07/12/2026 ModernGBuffer
		// GeneralsX @feature dhaap 07/12/2026 ModernReflections
		if (m_psEnvSky) pDev->DeletePixelShader(m_psEnvSky);
		if (m_psEnvPrefilter) pDev->DeletePixelShader(m_psEnvPrefilter);
		if (m_psEnvDebug) pDev->DeletePixelShader(m_psEnvDebug);
		if (m_psMetalSSR) pDev->DeletePixelShader(m_psMetalSSR);
		if (m_psWeatherWet) pDev->DeletePixelShader(m_psWeatherWet);	// GeneralsX @feature dhaap 10/12/2026 ModernWeather
		if (m_psWeatherRain) pDev->DeletePixelShader(m_psWeatherRain);
		if (m_psLightCones) pDev->DeletePixelShader(m_psLightCones);	// GeneralsX @feature dhaap 11/12/2026 ModernLightCones
		if (m_psWeatherSand) pDev->DeletePixelShader(m_psWeatherSand);
		if (m_psWeatherFlakes) pDev->DeletePixelShader(m_psWeatherFlakes);
		if (m_psWeatherSnow) pDev->DeletePixelShader(m_psWeatherSnow);
		if (m_psGroundBlend) pDev->DeletePixelShader(m_psGroundBlend);	// GeneralsX @feature dhaap 10/12/2026 ModernGroundBlend
		if (m_psCannonGround) pDev->DeletePixelShader(m_psCannonGround);	// GeneralsX @feature dhaap 28/12/2026 ModernParticleCannon
		if (m_psCannonBeam) pDev->DeletePixelShader(m_psCannonBeam);
		if (m_psCannonArc) pDev->DeletePixelShader(m_psCannonArc);
		if (m_psEffekseerDepth) pDev->DeletePixelShader(m_psEffekseerDepth);
		if (m_psWeathering) pDev->DeletePixelShader(m_psWeathering);	// GeneralsX @feature dhaap 10/12/2026 ModernWeathering
	}
	m_psEnvSky = m_psEnvPrefilter = m_psEnvDebug = m_psMetalSSR = 0;
	m_psWeatherWet = m_psWeatherRain = m_psWeatherSand = m_psWeatherFlakes = m_psWeatherSnow = 0;
	m_psLightCones = 0;	// GeneralsX @feature dhaap 11/12/2026 ModernLightCones	// GeneralsX @feature dhaap 10/12/2026 ModernWeather
	m_psGroundBlend = 0;	// GeneralsX @feature dhaap 10/12/2026 ModernGroundBlend
	m_psCannonGround = m_psCannonBeam = m_psCannonArc = m_psEffekseerDepth = 0;	// GeneralsX @feature dhaap 28/12/2026 ModernParticleCannon
	m_psWeathering = 0;	// GeneralsX @feature dhaap 10/12/2026 ModernWeathering
	m_psGBufDebug = 0;
	m_psBloomPrefilterHDR = m_psExposureLum = m_psExposureReduce = m_psExposureAdapt = m_psColorGradeHDR = 0;

	m_psCopy = 0;
	m_psBloomExtract = 0;
	m_psBloomBlur4Tap = 0;
	m_psBloomComposite = 0;
	m_psBloomCompositeHDR = 0;
	m_psToneMapOnly = 0;
	m_psFXAA = 0;
	m_vsFullscreenSM3 = 0;
	m_psColorGradeSM3 = 0;
	m_psSceneAO = 0;
	m_psSceneAOComposite = 0;
	m_psSceneAOMultiply = 0;
	m_psAtmosphere = 0;	// GeneralsX @feature dhaap 30/11/2026
	m_psAtmosphereFog = m_psSunShaftsMask = m_psSunShafts = 0;	// GeneralsX @feature dhaap 08/12/2026
	m_psSky = 0;	// GeneralsX @feature dhaap 08/12/2026 ModernSky
	m_psLensFinish = m_psLensFinishTilt = 0;	// GeneralsX @feature dhaap 08/12/2026 ModernLensFinish / ModernTiltShift
	m_psHeatHazeMask = m_psHeatHaze = 0;	// GeneralsX @feature dhaap 08/12/2026 ModernHeatHaze
	m_psMotionBlur = 0;	// GeneralsX @feature dhaap 27/12/2026 ModernMotionBlur
	m_psReadability = 0;	// GeneralsX @feature dhaap 08/12/2026 ModernReadability
	m_psContactShadow = 0;	// GeneralsX @feature dhaap 30/11/2026
	m_psSSGI = 0;
	m_psSSGIComposite = 0;
	m_psBloomClear = m_psBloomPrefilter = m_psBloomDown = m_psBloomUp = 0;	// GeneralsX @feature dhaap 30/11/2026
}

void W3DPostProcess::init()
{
	if (m_initialized)
		return;

	if (TheGlobalData && TheGlobalData->m_headless)
		return;

	DX8Wrapper::AddCleanupHook(this);
	initShaders();
	m_initialized = true;
	fprintf(stderr, "[POST_PROCESS] Initialized post-processing pipeline shaders and cleanup hook\n");
}

void W3DPostProcess::reset()
{
	releaseResources();
}

void W3DPostProcess::update()
{
	// No per-frame logic required outside draw
}

bool W3DPostProcess::initShaders()
{
	LPDIRECT3DDEVICE8 pDev = DX8Wrapper::_Get_D3D_Device8();
	if (!pDev)
		return false;

	HRESULT hr;
	hr = pDev->CreatePixelShader(W3DPostProcessShaders::Copy, &m_psCopy);
	if (FAILED(hr)) fprintf(stderr, "[POST_PROCESS] Warning: Failed to create copy shader (hr=0x%08x)\n", hr);

	hr = pDev->CreatePixelShader(W3DPostProcessShaders::BloomExtract, &m_psBloomExtract);
	if (FAILED(hr)) fprintf(stderr, "[POST_PROCESS] Warning: Failed to create bloom extract shader (hr=0x%08x)\n", hr);

	hr = pDev->CreatePixelShader(W3DPostProcessShaders::BloomBlur4Tap, &m_psBloomBlur4Tap);
	if (FAILED(hr)) fprintf(stderr, "[POST_PROCESS] Warning: Failed to create bloom blur shader (hr=0x%08x)\n", hr);

	hr = pDev->CreatePixelShader(W3DPostProcessShaders::BloomComposite, &m_psBloomComposite);
	if (FAILED(hr)) fprintf(stderr, "[POST_PROCESS] Warning: Failed to create bloom composite shader (hr=0x%08x)\n", hr);

	hr = pDev->CreatePixelShader(W3DPostProcessShaders::BloomCompositeHDR, &m_psBloomCompositeHDR);
	if (FAILED(hr)) fprintf(stderr, "[POST_PROCESS] Warning: Failed to create bloom composite HDR shader (hr=0x%08x)\n", hr);

	hr = pDev->CreatePixelShader(W3DPostProcessShaders::ToneMapOnly, &m_psToneMapOnly);
	if (FAILED(hr)) fprintf(stderr, "[POST_PROCESS] Warning: Failed to create tone map shader (hr=0x%08x)\n", hr);

	hr = pDev->CreatePixelShader(W3DPostProcessShaders::FXAA, &m_psFXAA);
	if (FAILED(hr)) fprintf(stderr, "[POST_PROCESS] Warning: Failed to create FXAA shader (hr=0x%08x)\n", hr);

	// GeneralsX @feature dhaap 27/11/2026 Probe Shader Model 3. Succeeds only with the GeneralsX DXVK
	// fork and d3d8.modernShaders = True; otherwise SM3 passes are silently skipped.
	{
		const DWORD fullscreenDecl[] = {
			D3DVSD_STREAM(0),
			D3DVSD_REG(D3DVSDE_POSITION, D3DVSDT_FLOAT4),
			D3DVSD_REG(D3DVSDE_TEXCOORD0, D3DVSDT_FLOAT2),
			D3DVSD_END()
		};
		HRESULT hrVS = pDev->CreateVertexShader(fullscreenDecl, GXDevShaders::Resolve(W3DShaderBytecode::FullscreenQuad), &m_vsFullscreenSM3, 0);
		HRESULT hrPS = pDev->CreatePixelShader(GXDevShaders::Resolve(W3DShaderBytecode::ColorGrade), &m_psColorGradeSM3);
		if (FAILED(hrVS) || FAILED(hrPS))
		{
			if (SUCCEEDED(hrVS)) { pDev->DeleteVertexShader(m_vsFullscreenSM3); }
			if (SUCCEEDED(hrPS)) { pDev->DeletePixelShader(m_psColorGradeSM3); }
			m_vsFullscreenSM3 = 0;
			m_psColorGradeSM3 = 0;
			fprintf(stderr, "[POST_PROCESS] Shader Model 3 unavailable (vs=0x%08x ps=0x%08x); SM3 passes disabled\n", hrVS, hrPS);
		}
		else
		{
			fprintf(stderr, "[POST_PROCESS] Shader Model 3 available (vs_3_0/ps_3_0)\n");
			// GeneralsX @feature dhaap 30/11/2026 ModernAO passes (optional: skipped when either fails)
			if (FAILED(pDev->CreatePixelShader(GXDevShaders::Resolve(W3DShaderBytecode::SceneAOPS), &m_psSceneAO)))
				m_psSceneAO = 0;
			if (FAILED(pDev->CreatePixelShader(GXDevShaders::Resolve(W3DShaderBytecode::SceneAOCompositePS), &m_psSceneAOComposite)))
				m_psSceneAOComposite = 0;
			// GeneralsX @feature dhaap 30/11/2026 in-scene AO multiply (optional: post composite is the fallback)
			if (FAILED(pDev->CreatePixelShader(GXDevShaders::Resolve(W3DShaderBytecode::SceneAOMultiplyPS), &m_psSceneAOMultiply)))
				m_psSceneAOMultiply = 0;
			// GeneralsX @feature dhaap 30/11/2026 ModernAtmosphere haze (optional)
			if (FAILED(pDev->CreatePixelShader(GXDevShaders::Resolve(W3DShaderBytecode::AtmospherePS), &m_psAtmosphere)))
				m_psAtmosphere = 0;
			// GeneralsX @feature dhaap 08/12/2026 ModernHeightFog / ModernSunShafts (optional)
			if (FAILED(pDev->CreatePixelShader(GXDevShaders::Resolve(W3DShaderBytecode::AtmosphereFogPS), &m_psAtmosphereFog)))
				m_psAtmosphereFog = 0;
			if (FAILED(pDev->CreatePixelShader(GXDevShaders::Resolve(W3DShaderBytecode::SunShaftsMaskPS), &m_psSunShaftsMask)))
				m_psSunShaftsMask = 0;
			// GeneralsX @feature dhaap 08/12/2026 ModernSky (optional)
			if (FAILED(pDev->CreatePixelShader(GXDevShaders::Resolve(W3DShaderBytecode::SkyPS), &m_psSky)))
				m_psSky = 0;
			// GeneralsX @feature dhaap 08/12/2026 ModernLensFinish / ModernTiltShift (optional)
			if (FAILED(pDev->CreatePixelShader(GXDevShaders::Resolve(W3DShaderBytecode::LensFinishPS), &m_psLensFinish)))
				m_psLensFinish = 0;
			if (FAILED(pDev->CreatePixelShader(GXDevShaders::Resolve(W3DShaderBytecode::LensFinishTiltPS), &m_psLensFinishTilt)))
				m_psLensFinishTilt = 0;
			if (FAILED(pDev->CreatePixelShader(GXDevShaders::Resolve(W3DShaderBytecode::SunShaftsPS), &m_psSunShafts)))
				m_psSunShafts = 0;
			// GeneralsX @feature dhaap 08/12/2026 ModernHeatHaze (optional)
			if (FAILED(pDev->CreatePixelShader(GXDevShaders::Resolve(W3DShaderBytecode::HeatHazeMaskPS), &m_psHeatHazeMask)))
				m_psHeatHazeMask = 0;
			if (FAILED(pDev->CreatePixelShader(GXDevShaders::Resolve(W3DShaderBytecode::HeatHazePS), &m_psHeatHaze)))
				m_psHeatHaze = 0;
			// GeneralsX @feature dhaap 27/12/2026 ModernMotionBlur (optional)
			if (FAILED(pDev->CreatePixelShader(GXDevShaders::Resolve(W3DShaderBytecode::MotionBlurPS), &m_psMotionBlur)))
				m_psMotionBlur = 0;
			// GeneralsX @feature dhaap 08/12/2026 ModernReadability (optional)
			if (FAILED(pDev->CreatePixelShader(GXDevShaders::Resolve(W3DShaderBytecode::ReadabilityPS), &m_psReadability)))
				m_psReadability = 0;
			// GeneralsX @feature dhaap 30/11/2026 ModernContactShadows / ModernSSGI (optional)
			if (FAILED(pDev->CreatePixelShader(GXDevShaders::Resolve(W3DShaderBytecode::ContactShadowPS), &m_psContactShadow)))
				m_psContactShadow = 0;
			if (FAILED(pDev->CreatePixelShader(GXDevShaders::Resolve(W3DShaderBytecode::SSGIPS), &m_psSSGI)))
				m_psSSGI = 0;
			if (FAILED(pDev->CreatePixelShader(GXDevShaders::Resolve(W3DShaderBytecode::SSGICompositePS), &m_psSSGIComposite)))
				m_psSSGIComposite = 0;
			// GeneralsX @feature dhaap 30/11/2026 ModernBloom (optional: all four or none)
			if (FAILED(pDev->CreatePixelShader(GXDevShaders::Resolve(W3DShaderBytecode::BloomClearPS), &m_psBloomClear))) m_psBloomClear = 0;
			if (FAILED(pDev->CreatePixelShader(GXDevShaders::Resolve(W3DShaderBytecode::BloomPrefilterPS), &m_psBloomPrefilter))) m_psBloomPrefilter = 0;
			if (FAILED(pDev->CreatePixelShader(GXDevShaders::Resolve(W3DShaderBytecode::BloomDownPS), &m_psBloomDown))) m_psBloomDown = 0;
			if (FAILED(pDev->CreatePixelShader(GXDevShaders::Resolve(W3DShaderBytecode::BloomUpPS), &m_psBloomUp))) m_psBloomUp = 0;
			// GeneralsX @feature dhaap 07/12/2026 ModernHDR (optional: without the grade / exposure shaders the scene stays 8-bit)
			if (FAILED(pDev->CreatePixelShader(GXDevShaders::Resolve(W3DShaderBytecode::BloomPrefilterHDRPS), &m_psBloomPrefilterHDR))) m_psBloomPrefilterHDR = 0;
			if (FAILED(pDev->CreatePixelShader(GXDevShaders::Resolve(W3DShaderBytecode::ExposureLumPS), &m_psExposureLum))) m_psExposureLum = 0;
			if (FAILED(pDev->CreatePixelShader(GXDevShaders::Resolve(W3DShaderBytecode::ExposureReducePS), &m_psExposureReduce))) m_psExposureReduce = 0;
			if (FAILED(pDev->CreatePixelShader(GXDevShaders::Resolve(W3DShaderBytecode::ExposureAdaptPS), &m_psExposureAdapt))) m_psExposureAdapt = 0;
			if (FAILED(pDev->CreatePixelShader(GXDevShaders::Resolve(W3DShaderBytecode::ColorGradeHDRPS), &m_psColorGradeHDR))) m_psColorGradeHDR = 0;
			// GeneralsX @feature dhaap 07/12/2026 ModernGBuffer debug view (optional)
			if (FAILED(pDev->CreatePixelShader(GXDevShaders::Resolve(W3DShaderBytecode::GBufDebugPS), &m_psGBufDebug))) m_psGBufDebug = 0;
			// GeneralsX @feature dhaap 07/12/2026 ModernReflections (optional: without sky + prefilter no environment cube)
			if (FAILED(pDev->CreatePixelShader(GXDevShaders::Resolve(W3DShaderBytecode::EnvSkyPS), &m_psEnvSky))) m_psEnvSky = 0;
			if (FAILED(pDev->CreatePixelShader(GXDevShaders::Resolve(W3DShaderBytecode::EnvPrefilterPS), &m_psEnvPrefilter))) m_psEnvPrefilter = 0;
			if (FAILED(pDev->CreatePixelShader(GXDevShaders::Resolve(W3DShaderBytecode::EnvDebugPS), &m_psEnvDebug))) m_psEnvDebug = 0;
			if (FAILED(pDev->CreatePixelShader(GXDevShaders::Resolve(W3DShaderBytecode::MetalSSRPS), &m_psMetalSSR))) m_psMetalSSR = 0;
			// GeneralsX @feature dhaap 10/12/2026 ModernWeather (optional)
			if (FAILED(pDev->CreatePixelShader(GXDevShaders::Resolve(W3DShaderBytecode::WeatherWetPS), &m_psWeatherWet))) m_psWeatherWet = 0;
			if (FAILED(pDev->CreatePixelShader(GXDevShaders::Resolve(W3DShaderBytecode::WeatherRainPS), &m_psWeatherRain))) m_psWeatherRain = 0;
			if (FAILED(pDev->CreatePixelShader(GXDevShaders::Resolve(W3DShaderBytecode::WeatherSandPS), &m_psWeatherSand))) m_psWeatherSand = 0;
			if (FAILED(pDev->CreatePixelShader(GXDevShaders::Resolve(W3DShaderBytecode::WeatherFlakesPS), &m_psWeatherFlakes))) m_psWeatherFlakes = 0;
			if (FAILED(pDev->CreatePixelShader(GXDevShaders::Resolve(W3DShaderBytecode::WeatherSnowPS), &m_psWeatherSnow))) m_psWeatherSnow = 0;
			// GeneralsX @feature dhaap 11/12/2026 ModernLightCones (optional)
			if (FAILED(pDev->CreatePixelShader(GXDevShaders::Resolve(W3DShaderBytecode::LightConesPS), &m_psLightCones))) m_psLightCones = 0;
			// GeneralsX @feature dhaap 10/12/2026 ModernGroundBlend (optional)
			if (FAILED(pDev->CreatePixelShader(GXDevShaders::Resolve(W3DShaderBytecode::GroundBlendPS), &m_psGroundBlend))) m_psGroundBlend = 0;
			if (FAILED(pDev->CreatePixelShader(GXDevShaders::Resolve(W3DShaderBytecode::WeatheringPS), &m_psWeathering))) m_psWeathering = 0;	// GeneralsX @feature dhaap 10/12/2026 ModernWeathering (optional)
			if (FAILED(pDev->CreatePixelShader(GXDevShaders::Resolve(W3DShaderBytecode::CannonGroundPS), &m_psCannonGround))) m_psCannonGround = 0;	// GeneralsX @feature dhaap 28/12/2026 ModernParticleCannon
			if (FAILED(pDev->CreatePixelShader(GXDevShaders::Resolve(W3DShaderBytecode::CannonBeamPS), &m_psCannonBeam))) m_psCannonBeam = 0;
			if (FAILED(pDev->CreatePixelShader(GXDevShaders::Resolve(W3DShaderBytecode::CannonArcPS), &m_psCannonArc))) m_psCannonArc = 0;
			if (FAILED(pDev->CreatePixelShader(GXDevShaders::Resolve(W3DShaderBytecode::EffekseerDepthPS), &m_psEffekseerDepth))) m_psEffekseerDepth = 0;	// GeneralsX @feature dhaap 29/12/2026 ModernEffekseer
			// GeneralsX @feature dhaap 07/12/2026 ModernTAA (optional: both or none)
			if (FAILED(pDev->CreatePixelShader(GXDevShaders::Resolve(W3DShaderBytecode::TAAPS), &m_psTAA))) m_psTAA = 0;
			if (FAILED(pDev->CreatePixelShader(GXDevShaders::Resolve(W3DShaderBytecode::TAAOutPS), &m_psTAAOut))) m_psTAAOut = 0;
		}
	}

	return true;
}

void W3DPostProcess::releaseResources()
{
	if (m_sceneDepthSurface) { m_sceneDepthSurface->Release(); m_sceneDepthSurface = nullptr; }
	if (m_otherMsaaColorSurface) { m_otherMsaaColorSurface->Release(); m_otherMsaaColorSurface = nullptr; }	// GeneralsX @feature dhaap 25/12/2026 GraphicsMaster
	if (m_otherSceneSurface) { m_otherSceneSurface->Release(); m_otherSceneSurface = nullptr; }
	if (m_otherSceneTexture) { m_otherSceneTexture->Release(); m_otherSceneTexture = nullptr; }
	m_classicSet = false;
	if (m_sceneSurface) { m_sceneSurface->Release(); m_sceneSurface = nullptr; }
	if (m_sceneTexture) { m_sceneTexture->Release(); m_sceneTexture = nullptr; }

	for (int i = 0; i < 2; ++i)
	{
		if (m_bloomSurface[i]) { m_bloomSurface[i]->Release(); m_bloomSurface[i] = nullptr; }
		if (m_bloomTexture[i]) { m_bloomTexture[i]->Release(); m_bloomTexture[i] = nullptr; }
	}

	if (m_compositeSurface) { m_compositeSurface->Release(); m_compositeSurface = nullptr; }
	if (m_compositeTexture) { m_compositeTexture->Release(); m_compositeTexture = nullptr; }

	if (m_gradeSurface) { m_gradeSurface->Release(); m_gradeSurface = nullptr; }
	if (m_gradeTexture) { m_gradeTexture->Release(); m_gradeTexture = nullptr; }

	// GeneralsX @feature dhaap 30/11/2026 ModernAO targets
	if (m_aoHalfSurface) { m_aoHalfSurface->Release(); m_aoHalfSurface = nullptr; }
	if (m_aoHalfTexture) { m_aoHalfTexture->Release(); m_aoHalfTexture = nullptr; }
	if (m_aoOutSurface) { m_aoOutSurface->Release(); m_aoOutSurface = nullptr; }
	if (m_aoOutTexture) { m_aoOutTexture->Release(); m_aoOutTexture = nullptr; }
	m_aoTargetsFailed = false;
	// GeneralsX @feature dhaap 08/12/2026 ModernSunShafts mask
	if (m_shaftSurface) { m_shaftSurface->Release(); m_shaftSurface = nullptr; }
	if (m_shaftTexture) { m_shaftTexture->Release(); m_shaftTexture = nullptr; }
	m_shaftTargetFailed = false;
	releaseHeatHazeTargets();	// GeneralsX @feature dhaap 08/12/2026 ModernHeatHaze
	releaseMotionBlurTargets();	// GeneralsX @feature dhaap 27/12/2026 ModernMotionBlur
	releaseReadabilityTargets();	// GeneralsX @feature dhaap 08/12/2026 ModernReadability
	// GeneralsX @feature dhaap 30/11/2026 ModernSSGI / ModernSSR targets
	if (m_opaqueSurface) { m_opaqueSurface->Release(); m_opaqueSurface = nullptr; }
	if (m_opaqueTexture) { m_opaqueTexture->Release(); m_opaqueTexture = nullptr; }
	if (m_giHalfSurface) { m_giHalfSurface->Release(); m_giHalfSurface = nullptr; }
	if (m_giHalfTexture) { m_giHalfTexture->Release(); m_giHalfTexture = nullptr; }
	m_opaqueCopyValid = false;
	m_splitTargetsFailed = false;
	releaseModernBloomTargets();	// GeneralsX @feature dhaap 30/11/2026
	releaseExposureTargets();	// GeneralsX @feature dhaap 07/12/2026 ModernHDR
	releaseGBufferTargets();	// GeneralsX @feature dhaap 07/12/2026 ModernGBuffer
	releaseEnvTargets();	// GeneralsX @feature dhaap 07/12/2026 ModernReflections (device reset / new game: captured again)
	releaseTAATargets();	// GeneralsX @feature dhaap 07/12/2026 ModernTAA
	m_taaFailed = false;

	releaseMSAATargets();

	if (m_savedRenderTarget) { m_savedRenderTarget->Release(); m_savedRenderTarget = nullptr; }
	if (m_savedDepthBuffer) { m_savedDepthBuffer->Release(); m_savedDepthBuffer = nullptr; }

	m_isSceneActive = false;
}

// GeneralsX @feature dhaap 27/11/2026 Create MSAA colour + depth scene targets matching the device
// multisample type. Leaves both null (non-MSAA path) when MSAA is off or any creation fails.
void W3DPostProcess::createMSAATargets(D3DFORMAT depthFormat)
{
	releaseMSAATargets();

#if !defined(__EMSCRIPTEN__)
	// WebGPU emulation ignores multisampling and its CopyRects copies CPU shadow data only.
	LPDIRECT3DDEVICE8 pDev = DX8Wrapper::_Get_D3D_Device8();

	// GeneralsX @perf dhaap 29/11/2026 Use the validated scene MSAA mode, not the back buffer's: the back buffer is no
	// longer multisampled while the pillarbox offscreen target is in use (DX8Wrapper::Apply_Present_MSAA).
	D3DMULTISAMPLE_TYPE msaa = DX8Wrapper::Get_Scene_MSAA_Mode();
	if (msaa == D3DMULTISAMPLE_NONE || m_msaaResolveFailed)
	{
		fprintf(stderr, "[POST_PROCESS] MSAA scene targets skipped (scene samples=%d, resolveFailed=%d)\n",
			(int)msaa, (int)m_msaaResolveFailed);
		return;
	}

	if (!pDev)
		return;

	// GeneralsX @feature dhaap 07/12/2026 ModernHDR: same format as the resolve target (RGBA16F); failure falls back to the non-MSAA scene
	const D3DFORMAT colorFormat = m_sceneHDR ? (D3DFORMAT)113 : D3DFMT_A8R8G8B8;
	HRESULT hr = pDev->CreateRenderTarget(m_sceneWidth, m_sceneHeight, colorFormat, msaa, FALSE, &m_msaaColorSurface);
	if (SUCCEEDED(hr))
	{
		hr = pDev->CreateDepthStencilSurface(m_sceneWidth, m_sceneHeight, depthFormat, msaa, &m_msaaDepthSurface);
		if (FAILED(hr))
			hr = pDev->CreateDepthStencilSurface(m_sceneWidth, m_sceneHeight, D3DFMT_D16, msaa, &m_msaaDepthSurface);
	}

	if (FAILED(hr))
	{
		fprintf(stderr, "[POST_PROCESS] MSAA scene targets unavailable (samples=%d, hr=0x%08x); using non-MSAA scene\n",
			(int)msaa, hr);
		releaseMSAATargets();
		return;
	}
	fprintf(stderr, "[POST_PROCESS] MSAA scene targets created (%dx%d, samples=%d, %s)\n", m_sceneWidth, m_sceneHeight, (int)msaa,
		m_sceneHDR ? "RGBA16F" : "A8R8G8B8");
#else
	(void)depthFormat;
#endif
}

void W3DPostProcess::releaseMSAATargets()
{
	if (m_msaaDepthSurface) { m_msaaDepthSurface->Release(); m_msaaDepthSurface = nullptr; }
	if (m_msaaColorSurface) { m_msaaColorSurface->Release(); m_msaaColorSurface = nullptr; }
	m_isSceneMSAA = false;
}

bool W3DPostProcess::reacquireResources()
{
	LPDIRECT3DDEVICE8 pDev = DX8Wrapper::_Get_D3D_Device8();
	if (!pDev)
		return false;

	releaseResources();

	int width = TheDisplay ? TheDisplay->getWidth() : 0;
	int height = TheDisplay ? TheDisplay->getHeight() : 0;
	if (width <= 0 || height <= 0)
	{
		int bits = 32;
		bool windowed = true;
		WW3D::Get_Render_Target_Resolution(width, height, bits, windowed);
	}
	if (width <= 0 || height <= 0)
	{
		width = 800;
		height = 600;
	}

	m_sceneWidth = width;
	m_sceneHeight = height;
	m_bloomWidth = std::max(1, width / 4);
	m_bloomHeight = std::max(1, height / 4);

	HRESULT hr;

	// 1. Scene color render target
	// GeneralsX @feature dhaap 07/12/2026 ModernHDR: RGBA16F (D3D9 format 113, passed through by the DXVK d3d8 layer); any failure -> A8R8G8B8
	// for the rest of the session (the old path)
	m_sceneHDR = wantHDRScene();
	hr = E_FAIL;
	if (m_sceneHDR)
	{
		hr = pDev->CreateTexture(m_sceneWidth, m_sceneHeight, 1, D3DUSAGE_RENDERTARGET,
			(D3DFORMAT)113, D3DPOOL_DEFAULT, &m_sceneTexture);
		if (FAILED(hr))
		{
			fprintf(stderr, "[POST_PROCESS] ModernHDR: RGBA16F scene target unavailable (hr=0x%08x); using the 8-bit scene\n", (unsigned)hr);
			m_sceneTexture = nullptr;
			m_sceneHDR = false;
			m_hdrFailed = true;
		}
		else
			fprintf(stderr, "[POST_PROCESS] ModernHDR: RGBA16F linear-light scene (%dx%d)\n", m_sceneWidth, m_sceneHeight);
	}
	if (!m_sceneHDR)
		hr = pDev->CreateTexture(m_sceneWidth, m_sceneHeight, 1, D3DUSAGE_RENDERTARGET,
			D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &m_sceneTexture);
	if (FAILED(hr))
	{
		fprintf(stderr, "[POST_PROCESS] Failed to create scene render target texture (%dx%d, hr=0x%08x)\n",
			m_sceneWidth, m_sceneHeight, hr);
		return false;
	}
	m_sceneTexture->GetSurfaceLevel(0, &m_sceneSurface);

	// 2. Dedicated non-MSAA depth-stencil buffer matching scene resolution
	D3DFORMAT depthFormat = D3DFMT_D24S8;
	IDirect3DSurface8 *devDepth = nullptr;
	if (SUCCEEDED(pDev->GetDepthStencilSurface(&devDepth)) && devDepth)
	{
		D3DSURFACE_DESC devDepthDesc;
		devDepth->GetDesc(&devDepthDesc);
		depthFormat = devDepthDesc.Format;
		devDepth->Release();
	}

	hr = pDev->CreateDepthStencilSurface(m_sceneWidth, m_sceneHeight, depthFormat, D3DMULTISAMPLE_NONE, &m_sceneDepthSurface);
	if (FAILED(hr))
	{
		hr = pDev->CreateDepthStencilSurface(m_sceneWidth, m_sceneHeight, D3DFMT_D16, D3DMULTISAMPLE_NONE, &m_sceneDepthSurface);
		if (FAILED(hr))
		{
			fprintf(stderr, "[POST_PROCESS] Warning: Failed to create non-MSAA depth stencil surface (%dx%d, hr=0x%08x)\n",
				m_sceneWidth, m_sceneHeight, hr);
			m_sceneDepthSurface = nullptr;
		}
	}

	// GeneralsX @feature dhaap 27/11/2026 Optional MSAA scene targets (null -> non-MSAA path)
	createMSAATargets(depthFormat);

	// 3. Quarter-size Bloom ping-pong textures
	for (int i = 0; i < 2; ++i)
	{
		hr = pDev->CreateTexture(m_bloomWidth, m_bloomHeight, 1, D3DUSAGE_RENDERTARGET,
			D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &m_bloomTexture[i]);
		if (FAILED(hr))
		{
			fprintf(stderr, "[POST_PROCESS] Failed to create bloom target texture %d (%dx%d, hr=0x%08x)\n",
				i, m_bloomWidth, m_bloomHeight, hr);
			releaseResources();
			return false;
		}
		m_bloomTexture[i]->GetSurfaceLevel(0, &m_bloomSurface[i]);
	}

	// 4. Composite full-screen texture for chaining
	hr = pDev->CreateTexture(m_sceneWidth, m_sceneHeight, 1, D3DUSAGE_RENDERTARGET,
		D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &m_compositeTexture);
	if (FAILED(hr))
	{
		fprintf(stderr, "[POST_PROCESS] Failed to create composite target texture (%dx%d, hr=0x%08x)\n",
			m_sceneWidth, m_sceneHeight, hr);
		releaseResources();
		return false;
	}
	m_compositeTexture->GetSurfaceLevel(0, &m_compositeSurface);

	// GeneralsX @feature dhaap 27/11/2026 Color-grade target (optional; the pass is skipped if this fails)
	hr = pDev->CreateTexture(m_sceneWidth, m_sceneHeight, 1, D3DUSAGE_RENDERTARGET,
		D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &m_gradeTexture);
	if (SUCCEEDED(hr))
		m_gradeTexture->GetSurfaceLevel(0, &m_gradeSurface);
	else
		m_gradeTexture = nullptr;

	return true;
}

// GeneralsX @feature dhaap 25/12/2026 GraphicsMaster: the classic view renders into 8-bit targets like the stock game (the float scene
// differed by 1-2 levels over the whole picture). Both sets stay resident; the first use is the warm-up pass of the match.
void W3DPostProcess::selectSceneSet(bool classic)
{
	if (classic == m_classicSet || (classic && m_classicSetFailed))
		return;
	if (classic && m_otherSceneTexture == nullptr)
	{
		LPDIRECT3DDEVICE8 pDev = DX8Wrapper::_Get_D3D_Device8();
		HRESULT hr = pDev->CreateTexture(m_sceneWidth, m_sceneHeight, 1, D3DUSAGE_RENDERTARGET, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &m_otherSceneTexture);
		if (SUCCEEDED(hr))
			hr = m_otherSceneTexture->GetSurfaceLevel(0, &m_otherSceneSurface);
		D3DSURFACE_DESC desc;
		if (SUCCEEDED(hr) && m_msaaColorSurface != nullptr && SUCCEEDED(hr = m_msaaColorSurface->GetDesc(&desc)))
			hr = pDev->CreateRenderTarget(m_sceneWidth, m_sceneHeight, D3DFMT_A8R8G8B8, desc.MultiSampleType, FALSE, &m_otherMsaaColorSurface);
		if (FAILED(hr))
		{
			fprintf(stderr, "[GraphicsMaster] classic scene targets unavailable (hr=0x%08x), classic uses the float scene\n", (unsigned)hr);
			if (m_otherSceneSurface) { m_otherSceneSurface->Release(); m_otherSceneSurface = nullptr; }
			if (m_otherSceneTexture) { m_otherSceneTexture->Release(); m_otherSceneTexture = nullptr; }
			m_otherMsaaColorSurface = nullptr;
			m_classicSetFailed = true;
			return;
		}
	}
	std::swap(m_sceneTexture, m_otherSceneTexture);
	std::swap(m_sceneSurface, m_otherSceneSurface);
	std::swap(m_msaaColorSurface, m_otherMsaaColorSurface);
	m_classicSet = classic;
	m_sceneHDR = !classic;
}

bool W3DPostProcess::beginScene()
{
	if (!TheGlobalData || !TheGlobalData->isEnablePostProcessing())
		return false;

	if (!TheDisplay || !TheDisplay->getFirstView())
		return false;

	LPDIRECT3DDEVICE8 pDev = DX8Wrapper::_Get_D3D_Device8();
	if (!pDev || pDev->TestCooperativeLevel() != D3D_OK)
		return false;

	int curWidth = TheDisplay ? TheDisplay->getWidth() : 0;
	int curHeight = TheDisplay ? TheDisplay->getHeight() : 0;
	if (curWidth <= 0 || curHeight <= 0)
	{
		int bits = 32;
		bool windowed = true;
		WW3D::Get_Render_Target_Resolution(curWidth, curHeight, bits, windowed);
	}
	if (curWidth <= 0 || curHeight <= 0)
	{
		curWidth = m_sceneWidth > 0 ? m_sceneWidth : 800;
		curHeight = m_sceneHeight > 0 ? m_sceneHeight : 600;
	}

	// GeneralsX @feature dhaap 07/12/2026 ModernHDR: the scene format follows the option / fallback state
	if (!m_sceneSurface || m_sceneWidth != curWidth || m_sceneHeight != curHeight || m_sceneHDR != (wantHDRScene() && !m_classicSet))
	{
		if (!reacquireResources())
			return false;
	}
	selectSceneSet(GraphicsMaster::isClassic() && wantHDRScene());	// GeneralsX @feature dhaap 25/12/2026 GraphicsMaster

	// Save active render target, depth stencil, and viewport
	if (m_savedRenderTarget) { m_savedRenderTarget->Release(); m_savedRenderTarget = nullptr; }
	if (m_savedDepthBuffer) { m_savedDepthBuffer->Release(); m_savedDepthBuffer = nullptr; }

	pDev->GetRenderTarget(&m_savedRenderTarget);
	pDev->GetDepthStencilSurface(&m_savedDepthBuffer);
	pDev->GetViewport(&m_savedViewport);

	if (!m_savedRenderTarget || !m_savedDepthBuffer)
	{
		if (m_savedRenderTarget) { m_savedRenderTarget->Release(); m_savedRenderTarget = nullptr; }
		if (m_savedDepthBuffer) { m_savedDepthBuffer->Release(); m_savedDepthBuffer = nullptr; }
		return false;
	}

	// GeneralsX @feature dhaap 27/11/2026 Prefer the MSAA scene targets so AntiAliasing still applies;
	// if binding them fails, drop them and continue with the non-MSAA path below.
	SceneDepthClass::Invalidate();	// GeneralsX @feature dhaap 30/11/2026 the ModernAO depth is rendered again by this frame's scene
	m_airInScene = false;		// GeneralsX @bugfix dhaap 26/12/2026 set by renderAtmosphereInScene
	m_aoAppliedInScene = false;		// GeneralsX @feature dhaap 30/11/2026 set by applySceneAOInScene during this frame's scene
	m_opaqueCopyValid = false;		// GeneralsX @feature dhaap 30/11/2026 ModernSSR copy of this frame's scene
	m_pendingSkyCamera = nullptr;	// GeneralsX @perf dhaap 27/12/2026
	m_mbCaptured = false;			// GeneralsX @feature dhaap 30/11/2026 ModernBloom mask of this frame's scene
	m_mbValid = false;
	endGBuffer(false);				// GeneralsX @feature dhaap 07/12/2026 ModernGBuffer: written again by this frame's scene
	m_gbufValid = false;
	m_isSceneMSAA = false;
	IDirect3DSurface8 *depthToUse = nullptr;
	D3DSURFACE_DESC depthDesc;
	if (m_msaaColorSurface && m_msaaDepthSurface)
	{
		if (SUCCEEDED(pDev->SetRenderTarget(m_msaaColorSurface, m_msaaDepthSurface)))
		{
			m_isSceneMSAA = true;
			depthToUse = m_msaaDepthSurface;
			depthToUse->GetDesc(&depthDesc);
		}
		else
		{
			fprintf(stderr, "[POST_PROCESS] SetRenderTarget to MSAA scene targets failed; using non-MSAA scene\n");
			releaseMSAATargets();
		}
	}

	if (!m_isSceneMSAA)
	{
		// Select depth surface: prefer saved device depth buffer if non-multisampled and matching dimensions,
		// otherwise fall back to dedicated non-MSAA scene depth surface
		D3DSURFACE_DESC savedDepthDesc;
		bool canUseSavedDepth = false;
		if (m_savedDepthBuffer && SUCCEEDED(m_savedDepthBuffer->GetDesc(&savedDepthDesc)))
		{
			if (savedDepthDesc.MultiSampleType == D3DMULTISAMPLE_NONE &&
			    (int)savedDepthDesc.Width >= m_sceneWidth &&
			    (int)savedDepthDesc.Height >= m_sceneHeight)
			{
				canUseSavedDepth = true;
			}
		}

		depthToUse = canUseSavedDepth ? m_savedDepthBuffer : m_sceneDepthSurface;
		if (!depthToUse)
		{
			depthToUse = m_savedDepthBuffer;
		}

		depthToUse->GetDesc(&depthDesc);
		if (depthDesc.MultiSampleType != D3DMULTISAMPLE_NONE)
		{
			// Cannot pair multisampled depth buffer with non-multisampled scene target in D3D8
			fprintf(stderr, "[POST_PROCESS] Multisampled depth buffer cannot be paired with non-MSAA render target, skipping post-processing\n");
			if (m_savedRenderTarget) { m_savedRenderTarget->Release(); m_savedRenderTarget = nullptr; }
			if (m_savedDepthBuffer) { m_savedDepthBuffer->Release(); m_savedDepthBuffer = nullptr; }
			return false;
		}

		// Redirect rendering of the 3D world to our offscreen scene target
		HRESULT hr = pDev->SetRenderTarget(m_sceneSurface, depthToUse);
		if (FAILED(hr))
		{
			fprintf(stderr, "[POST_PROCESS] SetRenderTarget to sceneSurface failed (hr=0x%08x)\n", hr);
			if (m_savedRenderTarget) { m_savedRenderTarget->Release(); m_savedRenderTarget = nullptr; }
			if (m_savedDepthBuffer) { m_savedDepthBuffer->Release(); m_savedDepthBuffer = nullptr; }
			return false;
		}
	}

	D3DVIEWPORT8 vpScene = {0, 0, (DWORD)m_sceneWidth, (DWORD)m_sceneHeight, 0.0f, 1.0f};
	pDev->SetViewport(&vpScene);

	// Clear scene surface to opaque black with alpha matching engine water transparency,
	// and clear depth/stencil buffer so 3D geometry passes depth testing.
	// GeneralsX @bugfix fbraz3 09/10/2026 Water blending uses D3DBLEND_DESTALPHA; alpha must be cleared to minWaterOpacity (0xFF)
	// GeneralsX @bugfix fbraz3 09/10/2026 Clear Z-buffer and stencil to prevent 3D geometry from failing depth test
	float destAlpha = (TheWaterTransparency != nullptr) ? TheWaterTransparency->m_minWaterOpacity : 1.0f;
	if (destAlpha < 0.0f) destAlpha = 0.0f;
	if (destAlpha > 1.0f) destAlpha = 1.0f;
	DWORD alphaVal = (DWORD)(destAlpha * 255.0f);
	D3DCOLOR clearColor = (alphaVal << 24);

	DWORD clearFlags = D3DCLEAR_TARGET;
	if (depthToUse)
	{
		clearFlags |= D3DCLEAR_ZBUFFER;
		if (depthDesc.Format == D3DFMT_D24S8 || depthDesc.Format == D3DFMT_D24X4S4 || depthDesc.Format == D3DFMT_D15S1)
		{
			clearFlags |= D3DCLEAR_STENCIL;
		}
	}
	pDev->Clear(0, nullptr, clearFlags, clearColor, 1.0f, 0);

	// GeneralsX @bugfix Mr. Meeseeks 13/10/2026 Restore depth test and write states for the 3D scene pass
	pDev->SetRenderState(D3DRS_ZENABLE, TRUE);
	pDev->SetRenderState(D3DRS_ZWRITEENABLE, TRUE);
	pDev->SetRenderState(D3DRS_ZFUNC, D3DCMP_LESSEQUAL);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_ZENABLE, TRUE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_ZWRITEENABLE, TRUE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_ZFUNC, D3DCMP_LESSEQUAL);

	m_isSceneActive = true;
	// GeneralsX @feature dhaap 07/12/2026 ModernHDR: the lighting shaders of this scene use their linear-light variants
	ShaderProgramClass::Set_HDR_Linear(m_sceneHDR && TheGlobalData->isModernHDR());
	return true;
}

bool W3DPostProcess::endSceneAndApply()
{
	if (!m_isSceneActive)
		return false;

	m_isSceneActive = false;
	m_opaqueCopyValid = false;	// GeneralsX @feature dhaap 30/11/2026 later scenes (UI 3D, radar) must not read it
	// GeneralsX @bugfix dhaap 30/11/2026 ModernBloom: end the emissive capture before any early out, so the UI that
	// follows never draws with the RGB-only colour write mask
	ShaderClass::Set_Emissive_Capture(false);
	// GeneralsX @feature dhaap 07/12/2026 ModernTAA: never leave the projection jitter on for the UI
	if (DX8Wrapper::Has_Projection_Jitter() || m_taaJitterActive)
	{
		endTAAFrame();
		DX8Wrapper::Set_Projection_Jitter(0.0f, 0.0f);
	}
	// GeneralsX @feature dhaap 07/12/2026 ModernHDR: everything after the 3D scene (UI, 3D portraits) uses the gamma programs again
	ShaderProgramClass::Set_HDR_Linear(false);
	GXBridge::Set_SRGB_Mask(0);
	endGBuffer(false);	// GeneralsX @feature dhaap 07/12/2026 ModernGBuffer: never left bound past the scene (no split this frame)

	LPDIRECT3DDEVICE8 pDev = DX8Wrapper::_Get_D3D_Device8();
	if (!pDev || !m_savedRenderTarget)
	{
		m_mbCaptured = false;
		m_gbufValid = false;
		return false;
	}

	// GeneralsX @feature dhaap 27/11/2026 Resolve the MSAA scene into m_sceneTexture before the chain.
	// DXVK implements DEFAULT->DEFAULT CopyRects via StretchRect, which performs the MSAA resolve.
	// Drivers that reject it disable the MSAA path for the rest of the session.
	if (m_isSceneMSAA)
	{
		m_isSceneMSAA = false;
		HRESULT hrResolve = pDev->CopyRects(m_msaaColorSurface, nullptr, 0, m_sceneSurface, nullptr);
		if (FAILED(hrResolve))
		{
			fprintf(stderr, "[POST_PROCESS] MSAA resolve failed (hr=0x%08x); disabling MSAA scene targets\n", hrResolve);
			m_msaaResolveFailed = true;
			releaseMSAATargets();
		}
	}

	// GeneralsX @feature dhaap 30/11/2026 ModernBloom: the mask is complete (the resolve above averaged it with the colour)
	if (m_mbCaptured && TheGlobalData && TheGlobalData->isModernBloom())
		m_mbValid = renderModernBloom();
	m_mbCaptured = false;

	bool doBloom = TheGlobalData ? TheGlobalData->isPostProcessBloom() : false;
	bool doHDR = TheGlobalData ? TheGlobalData->isPostProcessHDR() : false;
	bool doFXAA = TheGlobalData ? TheGlobalData->isPostProcessFXAA() : false;
	bool doGrade = TheGlobalData ? TheGlobalData->isPostProcessColorGrade() : false;

	// GeneralsX @feature dhaap 27/11/2026 0. Pass: SM3 color grading (scene -> grade target).
	// The rest of the chain then reads the graded image instead of the raw scene.
	IDirect3DTexture8 *src = m_sceneTexture;
	// GeneralsX @feature dhaap 30/11/2026 ModernAO (AO + cavity) first, so the grade and bloom see the shaded scene
	// (skipped when RTS3DScene already multiplied it into the scene before water/translucent/particles)
	if (TheGlobalData && TheGlobalData->isModernAO() && !m_aoAppliedInScene && renderSceneAO())
		src = m_aoOutTexture;
	// GeneralsX @feature dhaap 30/11/2026 ModernAtmosphere: haze blended onto the current source (scene or post AO result) before the grade,
	// so the grade/bloom/FXAA see it and the UI (drawn after endSceneAndApply) does not.
	// GeneralsX @feature dhaap 08/12/2026 ModernHeightFog shares the pass (one blend, no double fog); ModernSunShafts after it, same target
	// GeneralsX @bugfix dhaap 26/12/2026 normally already in the scene, under the particles (renderAtmosphereInScene)
	if (TheGlobalData && !m_airInScene && (TheGlobalData->isModernAtmosphere() || TheGlobalData->isModernHeightFog()))
		applyAtmosphere(src == m_aoOutTexture ? m_aoOutSurface : m_sceneSurface);
	if (TheGlobalData && TheGlobalData->isModernSunShafts())
		applySunShafts(src == m_aoOutTexture ? m_aoOutSurface : m_sceneSurface);
	// GeneralsX @feature dhaap 11/12/2026 ModernLightCones: headlight / searchlight cones in the air, under the rain streaks
	if (TheGlobalData && TheGlobalData->isModernLightCones())
		applyLightCones(src == m_aoOutTexture ? m_aoOutSurface : m_sceneSurface);
	else
		W3DLightCones::clear();
	// GeneralsX @feature dhaap 10/12/2026 ModernWeather: falling rain + rain curtain over the finished scene (no-op without rain)
	if (TheGlobalData && TheGlobalData->isModernWeather())
	{
		applyWeatherSand(src == m_aoOutTexture ? m_aoOutSurface : m_sceneSurface);	// sandstorm dust banks (no-op without)
		applyWeatherRain(src == m_aoOutTexture ? m_aoOutSurface : m_sceneSurface);
	}
	// GeneralsX @feature dhaap 08/12/2026 ModernHeatHaze: heat shimmer / explosion refraction after the whole scene (particles included) and the fog,
	// before exposure / grade, so the UI is never touched and the TAA history (opaque split) never sees the animated offsets
	if (TheGlobalData && TheGlobalData->isModernHeatHaze())
		src = applyHeatHaze(src);
	// GeneralsX @feature dhaap 27/12/2026 ModernMotionBlur: camera + fast-object blur on the linear HDR scene (everything drawn so far, particles included),
	// before the exposure / tonemap / grade so bright things streak with their real energy; the UI is drawn after the chain
	if (m_sceneHDR && TheGlobalData && TheGlobalData->isModernMotionBlur() && TheGlobalData->isModernHDR())
		src = applyMotionBlur(src);
	// GeneralsX @feature dhaap 07/12/2026 ModernHDR: auto exposure, then tonemap + grade from the RGBA16F scene into the 8-bit grade target
	if (m_sceneHDR && m_gradeSurface && m_vsFullscreenSM3 && m_psColorGradeHDR && TheGlobalData->isModernHDR())	// GeneralsX @feature dhaap 24/12/2026 GraphicsMaster: not in the classic view
	{
		m_expValid = renderExposure();
		pDev->SetRenderTarget(m_gradeSurface, nullptr);
		D3DVIEWPORT8 vpGrade = {0, 0, (DWORD)m_sceneWidth, (DWORD)m_sceneHeight, 0.0f, 1.0f};
		pDev->SetViewport(&vpGrade);
		renderColorGradeHDR(src);
		src = m_gradeTexture;
	}
	else if (doGrade && m_vsFullscreenSM3 && m_psColorGradeSM3 && m_gradeSurface)
	{
		pDev->SetRenderTarget(m_gradeSurface, nullptr);
		D3DVIEWPORT8 vpGrade = {0, 0, (DWORD)m_sceneWidth, (DWORD)m_sceneHeight, 0.0f, 1.0f};
		pDev->SetViewport(&vpGrade);
		renderColorGradeSM3(src);
		src = m_gradeTexture;
	}

	// GeneralsX @feature dhaap 08/12/2026 ModernReadability: CAS sharpening (counters the TAA softness) + unit contour on the graded image, so the grade / exposure
	// are final and the UI (drawn after endSceneAndApply) is never sharpened. Reads the G-buffer, still valid here.
	if (TheGlobalData && TheGlobalData->isModernReadability())
		src = applyReadability(src);

	// 1. Pass: Bloom Extraction & Blur
	if (doBloom && m_bloomSurface[0] && m_bloomSurface[1] && m_psBloomExtract && m_psBloomBlur4Tap)
	{
		// 1a. Extract bright pass to 1/4 size bloom target 0
		pDev->SetRenderTarget(m_bloomSurface[0], nullptr);
		D3DVIEWPORT8 vpBloom = {0, 0, (DWORD)m_bloomWidth, (DWORD)m_bloomHeight, 0.0f, 1.0f};
		pDev->SetViewport(&vpBloom);
		renderQuad(src, m_psBloomExtract, m_bloomWidth, m_bloomHeight);

		// 1b. Horizontal Gaussian blur: bloom 0 -> bloom 1
		pDev->SetRenderTarget(m_bloomSurface[1], nullptr);
		renderQuad4Tap(m_bloomTexture[0], m_psBloomBlur4Tap, m_bloomWidth, m_bloomHeight,
			1.5f / (float)m_bloomWidth, 0.0f);

		// 1c. Vertical Gaussian blur: bloom 1 -> bloom 0
		pDev->SetRenderTarget(m_bloomSurface[0], nullptr);
		renderQuad4Tap(m_bloomTexture[1], m_psBloomBlur4Tap, m_bloomWidth, m_bloomHeight,
			0.0f, 1.5f / (float)m_bloomHeight);
	}

	D3DVIEWPORT8 vpScene = {0, 0, (DWORD)m_sceneWidth, (DWORD)m_sceneHeight, 0.0f, 1.0f};

	// GeneralsX @feature dhaap 08/12/2026 ModernLensFinish: the last pass reads the chain's final image. The modern chain
	// (no legacy bloom / HDR / FXAA) feeds it src directly; the legacy branches end in m_compositeSurface instead of the back
	// buffer. Legacy bloom/HDR + FXAA already use the composite target, so the lens finish is skipped there.
	const bool lensLegacyBusy = (doBloom || doHDR) && doFXAA;
	const bool doLens = TheGlobalData && TheGlobalData->isModernLensFinish() && m_psLensFinish && m_vsFullscreenSM3 &&
		m_compositeSurface && !lensLegacyBusy;
	IDirect3DSurface8 *finalTarget = doLens ? m_compositeSurface : m_savedRenderTarget;
	IDirect3DTexture8 *lensSrc = m_compositeTexture;

	// 2. Pass: Composite / Tone-Mapping / FXAA
	if (doBloom || doHDR)
	{
		IDirect3DSurface8 *destSurface = doFXAA ? m_compositeSurface : finalTarget;
		pDev->SetRenderTarget(destSurface, nullptr);
		pDev->SetViewport(&vpScene);

		if (doBloom && doHDR && m_psBloomCompositeHDR && m_bloomTexture[0])
		{
			renderQuad(src, m_psBloomCompositeHDR, m_sceneWidth, m_sceneHeight, m_bloomTexture[0]);
		}
		else if (doBloom && m_psBloomComposite && m_bloomTexture[0])
		{
			renderQuad(src, m_psBloomComposite, m_sceneWidth, m_sceneHeight, m_bloomTexture[0]);
		}
		else if (doHDR && m_psToneMapOnly)
		{
			renderQuad(src, m_psToneMapOnly, m_sceneWidth, m_sceneHeight);
		}
		else
		{
			renderQuad(src, m_psCopy, m_sceneWidth, m_sceneHeight);
		}

		// 3. Pass: FXAA Anti-Aliasing (if enabled after composite)
		if (doFXAA && m_psFXAA && m_compositeTexture)
		{
			pDev->SetRenderTarget(m_savedRenderTarget, nullptr);
			pDev->SetViewport(&vpScene);
			renderQuad4Tap(m_compositeTexture, m_psFXAA, m_sceneWidth, m_sceneHeight,
				1.0f / (float)m_sceneWidth, 1.0f / (float)m_sceneHeight);
		}
	}
	else if (doFXAA && m_psFXAA)
	{
		// Only FXAA is enabled: run directly from m_sceneTexture to m_savedRenderTarget (the composite target for the lens finish)
		pDev->SetRenderTarget(finalTarget, nullptr);
		pDev->SetViewport(&vpScene);
		renderQuad4Tap(src, m_psFXAA, m_sceneWidth, m_sceneHeight,
			1.0f / (float)m_sceneWidth, 1.0f / (float)m_sceneHeight);
	}
	else if (doLens)
	{
		// GeneralsX @feature dhaap 08/12/2026 ModernLensFinish replaces the plain copy (reads src directly)
		lensSrc = src;
	}
	else
	{
		// Fallback copy
		pDev->SetRenderTarget(m_savedRenderTarget, nullptr);
		pDev->SetViewport(&vpScene);
		renderQuad(src, m_psCopy, m_sceneWidth, m_sceneHeight);
	}

	// GeneralsX @feature dhaap 08/12/2026 ModernLensFinish: final image -> back buffer (plain copy if the pass cannot run)
	if (doLens && !renderLensFinish(lensSrc, m_savedRenderTarget))
	{
		pDev->SetRenderTarget(m_savedRenderTarget, nullptr);
		pDev->SetViewport(&vpScene);
		renderQuad(lensSrc, m_psCopy, m_sceneWidth, m_sceneHeight);
	}

	// GeneralsX @feature dhaap 07/12/2026 ModernGBuffer debug view (GX_GBUF_DEBUG=1 normals, 2 coverage) replaces the 3D view
	{
		static int s_gbufDebug = -10000;
		const int mode = getEnvInt("GX_GBUF_DEBUG", s_gbufDebug);
		if (mode > 0)
			renderGBufferDebug(mode);
	}
	// GeneralsX @feature dhaap 07/12/2026 ModernReflections debug view (GX_ENV_DEBUG=1: cube panoramas mip 0 / mip 3, 2: mip 0 / mip 1)
	{
		extern int W3DPostProcess_EnvDebugMode();
		const int mode = W3DPostProcess_EnvDebugMode();
		if (mode > 0)
			renderEnvDebug(mode);
	}
	m_gbufValid = false;	// later scenes of the frame (UI 3D, radar) must not read it

	// 4. Restore original render target, depth buffer, and viewport for 2D UI rendering
	pDev->SetRenderTarget(m_savedRenderTarget, m_savedDepthBuffer);
	pDev->SetViewport(&m_savedViewport);

	if (m_savedRenderTarget) { m_savedRenderTarget->Release(); m_savedRenderTarget = nullptr; }
	if (m_savedDepthBuffer) { m_savedDepthBuffer->Release(); m_savedDepthBuffer = nullptr; }

	// Restore device state & unbind textures
	pDev->SetTexture(0, nullptr);
	pDev->SetTexture(1, nullptr);
	pDev->SetTexture(2, nullptr);
	pDev->SetTexture(3, nullptr);
	pDev->SetPixelShader(0);

	DX8Wrapper::Invalidate_Cached_Render_States();
	return true;
}

void W3DPostProcess::renderQuad(IDirect3DTexture8 *tex0, DWORD pixelShader, int width, int height,
                               IDirect3DTexture8 *tex1)
{
	LPDIRECT3DDEVICE8 pDev = DX8Wrapper::_Get_D3D_Device8();
	if (!pDev || !tex0)
		return;

	// D3D8 half-pixel offset for exact texel-to-pixel mapping
	float x0 = -0.5f;
	float y0 = -0.5f;
	float x1 = (float)width - 0.5f;
	float y1 = (float)height - 0.5f;

	pDev->SetTexture(0, tex0);
	DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_ADDRESSU, D3DTADDRESS_CLAMP);
	DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_ADDRESSV, D3DTADDRESS_CLAMP);
	DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_MINFILTER, D3DTEXF_LINEAR);
	DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_MAGFILTER, D3DTEXF_LINEAR);
	DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
	DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_COLORARG1, D3DTA_TEXTURE);

	if (tex1)
	{
		pDev->SetTexture(1, tex1);
		DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_ADDRESSU, D3DTADDRESS_CLAMP);
		DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_ADDRESSV, D3DTADDRESS_CLAMP);
		DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_MINFILTER, D3DTEXF_LINEAR);
		DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_MAGFILTER, D3DTEXF_LINEAR);
	}
	else
	{
		pDev->SetTexture(1, nullptr);
		DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_COLOROP, D3DTOP_DISABLE);
	}

	DX8Wrapper::Set_DX8_Render_State(D3DRS_ZENABLE, FALSE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_ZWRITEENABLE, FALSE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_LIGHTING, FALSE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_ALPHABLENDENABLE, FALSE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_ALPHATESTENABLE, FALSE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_CULLMODE, D3DCULL_NONE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_FOGENABLE, FALSE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_STENCILENABLE, FALSE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_COLORWRITEENABLE, 0xF);

	if (pixelShader)
		pDev->SetPixelShader(pixelShader);
	else
		pDev->SetPixelShader(0);

	if (tex1)
	{
		PostQuadVertex2 quad[4] = {
			{ x0, y0, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f },
			{ x1, y0, 0.0f, 1.0f, 1.0f, 0.0f, 1.0f, 0.0f },
			{ x0, y1, 0.0f, 1.0f, 0.0f, 1.0f, 0.0f, 1.0f },
			{ x1, y1, 0.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f }
		};
		pDev->SetVertexShader(D3DFVF_XYZRHW | D3DFVF_TEX2);
		pDev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, quad, sizeof(PostQuadVertex2));
	}
	else
	{
		PostQuadVertex1 quad[4] = {
			{ x0, y0, 0.0f, 1.0f, 0.0f, 0.0f },
			{ x1, y0, 0.0f, 1.0f, 1.0f, 0.0f },
			{ x0, y1, 0.0f, 1.0f, 0.0f, 1.0f },
			{ x1, y1, 0.0f, 1.0f, 1.0f, 1.0f }
		};
		pDev->SetVertexShader(D3DFVF_XYZRHW | D3DFVF_TEX1);
		pDev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, quad, sizeof(PostQuadVertex1));
	}

	pDev->SetPixelShader(0);
	pDev->SetTexture(0, nullptr);
	pDev->SetTexture(1, nullptr);
	// GeneralsX @feature dhaap 27/11/2026 raw PS/VS calls above bypass the DX8Wrapper shader cache
	DX8Wrapper::Invalidate_Shader_Cache();
}

void W3DPostProcess::renderQuad4Tap(IDirect3DTexture8 *tex, DWORD pixelShader, int width, int height,
                                    float offsetU, float offsetV)
{
	LPDIRECT3DDEVICE8 pDev = DX8Wrapper::_Get_D3D_Device8();
	if (!pDev || !tex)
		return;

	float x0 = -0.5f;
	float y0 = -0.5f;
	float x1 = (float)width - 0.5f;
	float y1 = (float)height - 0.5f;

	for (int stage = 0; stage < 4; ++stage)
	{
		pDev->SetTexture(stage, tex);
		DX8Wrapper::Set_DX8_Texture_Stage_State(stage, D3DTSS_ADDRESSU, D3DTADDRESS_CLAMP);
		DX8Wrapper::Set_DX8_Texture_Stage_State(stage, D3DTSS_ADDRESSV, D3DTADDRESS_CLAMP);
		DX8Wrapper::Set_DX8_Texture_Stage_State(stage, D3DTSS_MINFILTER, D3DTEXF_LINEAR);
		DX8Wrapper::Set_DX8_Texture_Stage_State(stage, D3DTSS_MAGFILTER, D3DTEXF_LINEAR);
	}

	DX8Wrapper::Set_DX8_Render_State(D3DRS_ZENABLE, FALSE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_ZWRITEENABLE, FALSE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_LIGHTING, FALSE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_ALPHABLENDENABLE, FALSE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_ALPHATESTENABLE, FALSE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_CULLMODE, D3DCULL_NONE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_FOGENABLE, FALSE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_STENCILENABLE, FALSE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_COLORWRITEENABLE, 0xF);

	if (pixelShader)
		pDev->SetPixelShader(pixelShader);
	else
		pDev->SetPixelShader(0);

	PostQuadVertex4 quad[4] = {
		// Top-Left (0, 0)
		{ x0, y0, 0.0f, 1.0f,
		  0.0f - 1.5f * offsetU, 0.0f - 1.5f * offsetV,
		  0.0f - 0.5f * offsetU, 0.0f - 0.5f * offsetV,
		  0.0f + 0.5f * offsetU, 0.0f + 0.5f * offsetV,
		  0.0f + 1.5f * offsetU, 0.0f + 1.5f * offsetV },

		// Top-Right (1, 0)
		{ x1, y0, 0.0f, 1.0f,
		  1.0f - 1.5f * offsetU, 0.0f - 1.5f * offsetV,
		  1.0f - 0.5f * offsetU, 0.0f - 0.5f * offsetV,
		  1.0f + 0.5f * offsetU, 0.0f + 0.5f * offsetV,
		  1.0f + 1.5f * offsetU, 0.0f + 1.5f * offsetV },

		// Bottom-Left (0, 1)
		{ x0, y1, 0.0f, 1.0f,
		  0.0f - 1.5f * offsetU, 1.0f - 1.5f * offsetV,
		  0.0f - 0.5f * offsetU, 1.0f - 0.5f * offsetV,
		  0.0f + 0.5f * offsetU, 1.0f + 0.5f * offsetV,
		  0.0f + 1.5f * offsetU, 1.0f + 1.5f * offsetV },

		// Bottom-Right (1, 1)
		{ x1, y1, 0.0f, 1.0f,
		  1.0f - 1.5f * offsetU, 1.0f - 1.5f * offsetV,
		  1.0f - 0.5f * offsetU, 1.0f - 0.5f * offsetV,
		  1.0f + 0.5f * offsetU, 1.0f + 0.5f * offsetV,
		  1.0f + 1.5f * offsetU, 1.0f + 1.5f * offsetV }
	};

	pDev->SetVertexShader(D3DFVF_XYZRHW | D3DFVF_TEX4);
	pDev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, quad, sizeof(PostQuadVertex4));

	pDev->SetPixelShader(0);
	for (int stage = 0; stage < 4; ++stage)
		pDev->SetTexture(stage, nullptr);
	// GeneralsX @feature dhaap 27/11/2026 raw PS/VS calls above bypass the DX8Wrapper shader cache
	DX8Wrapper::Invalidate_Shader_Cache();
}

static int getEnvInt(const char *name, int &cache);	// GeneralsX @feature dhaap 30/11/2026 (defined with the ModernAO tuning)

// GeneralsX @feature dhaap 27/11/2026 Fullscreen SM3 pass: vs_3_0 (clip-space quad) + ps_3_0 color grade.
void W3DPostProcess::renderColorGradeSM3(IDirect3DTexture8 *src)
{
	LPDIRECT3DDEVICE8 pDev = DX8Wrapper::_Get_D3D_Device8();
	if (!pDev || !src)
		return;

	struct GradeVertex { float x, y, z, w, u, v; };
	const GradeVertex quad[4] = {
		{ -1.0f,  1.0f, 0.0f, 1.0f, 0.0f, 0.0f },
		{  1.0f,  1.0f, 0.0f, 1.0f, 1.0f, 0.0f },
		{ -1.0f, -1.0f, 0.0f, 1.0f, 0.0f, 1.0f },
		{  1.0f, -1.0f, 0.0f, 1.0f, 1.0f, 1.0f }
	};

	// c0.xy: D3D9 half-pixel offset in clip space
	const float halfPixel[4] = { -1.0f / (float)m_sceneWidth, 1.0f / (float)m_sceneHeight, 0.0f, 0.0f };
	// Subtle "modern" grade: a touch more saturation/contrast, cool shadows, warm highlights, soft vignette
	float params[4] = { 1.12f, 1.06f, 1.0f, 0.35f };   // saturation, contrast, exposure, vignette
	// GeneralsX @feature dhaap 30/11/2026 ModernTonemap: the scene highlights are already rolled off; rebalance exposure /
	// contrast for the compressed range and end on a soft shoulder (c3) instead of re-clipping them.
	float soft[4] = { 0.0f, 0.8f, 1.15f, 0.0f };
	if (ShaderProgramClass::Is_Tonemap())
	{
		ShaderProgramClass::Get_Tonemap_Grade(params[2], params[1], soft[1], soft[2]);
		soft[0] = 1.0f;
	}
	params[2] *= powf(2.0f, W3DNukeFX::flashEV() + W3DParticleCannonFX::flashEV());	// GeneralsX @feature dhaap 25/12/2026 ModernNuke
	float lift[4]   = { 0.008f, 0.010f, 0.020f, 0.0f };
	float gain[4]   = { 1.020f, 1.000f, 0.970f, 0.0f };
	// GeneralsX @feature dhaap 30/11/2026 ModernTerrainVariation: less global saturation (the ground was mustard) and a
	// slightly stronger warm-highlight / cool-shadow split so units and buildings separate from the ground.
	if (TheGlobalData && TheGlobalData->isModernTerrainVariation())
	{
		// GX_TERRAINVAR_GRADESAT tuning override, read once (not every frame)
		static const float gradeSat = []() {
			const char *env = getenv("GX_TERRAINVAR_GRADESAT");
			return (env != nullptr && *env != 0) ? (float)atof(env) : 1.05f;
		}();
		params[0] = gradeSat;
		lift[0] = 0.004f; lift[1] = 0.010f; lift[2] = 0.026f;
		gain[0] = 1.030f; gain[1] = 1.000f; gain[2] = 0.955f;
	}

	{
		// GeneralsX @feature dhaap 25/12/2026 ModernNuke: the brightest moment burns out to white (exposure alone keeps the tint of the ground)
		const float burn = std::min(0.9f, W3DNukeFX::flashEV() / 5.5f);
		for (int i = 0; i < 3; ++i)
			lift[i] += (1.0f - lift[i]) * burn * burn;
		params[3] *= 1.0f - burn;
	}
	pDev->SetTexture(0, src);
	pDev->SetTexture(1, nullptr);
	DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_ADDRESSU, D3DTADDRESS_CLAMP);
	DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_ADDRESSV, D3DTADDRESS_CLAMP);
	DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_MINFILTER, D3DTEXF_LINEAR);
	DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_MAGFILTER, D3DTEXF_LINEAR);

	DX8Wrapper::Set_DX8_Render_State(D3DRS_ZENABLE, FALSE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_ZWRITEENABLE, FALSE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_LIGHTING, FALSE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_ALPHABLENDENABLE, FALSE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_ALPHATESTENABLE, FALSE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_CULLMODE, D3DCULL_NONE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_FOGENABLE, FALSE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_STENCILENABLE, FALSE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_COLORWRITEENABLE, 0xF);

	pDev->SetVertexShaderConstant(0, halfPixel, 1);
	pDev->SetPixelShaderConstant(0, params, 1);
	pDev->SetPixelShaderConstant(1, lift, 1);
	pDev->SetPixelShaderConstant(2, gain, 1);
	pDev->SetPixelShaderConstant(3, soft, 1);
	// GeneralsX @feature dhaap 30/11/2026 ModernBloom composite (c4, s1); c4.y = 0 keeps the old grade exactly
	float bloomP[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
	if (m_mbValid && m_mbTex[0])
	{
		static float s_intensity = -1.0f;
		if (s_intensity < 0.0f)
		{
			const char *env = getenv("GX_BLOOM_INTENSITY");
			s_intensity = (env && *env) ? (float)atof(env) : 0.15f;
		}
		static int s_debug = -10000;
		bloomP[0] = s_intensity;
		bloomP[1] = 1.0f;
		bloomP[2] = (float)getEnvInt("GX_BLOOM_DEBUG", s_debug);
		pDev->SetTexture(1, m_mbTex[0]);
		DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_ADDRESSU, D3DTADDRESS_CLAMP);
		DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_ADDRESSV, D3DTADDRESS_CLAMP);
		DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_MINFILTER, D3DTEXF_LINEAR);
		DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_MAGFILTER, D3DTEXF_LINEAR);
		DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_MIPFILTER, D3DTEXF_NONE);
	}
	pDev->SetPixelShaderConstant(4, bloomP, 1);

	pDev->SetVertexShader(m_vsFullscreenSM3);
	pDev->SetPixelShader(m_psColorGradeSM3);
	pDev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, quad, sizeof(GradeVertex));

	// Leave the device in the same state the legacy quad helpers do
	pDev->SetPixelShader(0);
	pDev->SetVertexShader(D3DFVF_XYZRHW | D3DFVF_TEX1);
	pDev->SetTexture(0, nullptr);
	if (bloomP[1] > 0.0f)
		pDev->SetTexture(1, nullptr);	// GeneralsX @feature dhaap 30/11/2026 ModernBloom
	// GeneralsX @feature dhaap 27/11/2026 raw PS/VS calls above bypass the DX8Wrapper shader cache
	DX8Wrapper::Invalidate_Shader_Cache();
}

// GeneralsX @feature dhaap 30/11/2026 Fullscreen quad for SM3 passes (FullscreenQuad VS, clip-space quad, D3D9 half-pixel offset).
void W3DPostProcess::drawFullscreenSM3(DWORD pixelShader, int width, int height, bool blend, DWORD writeMask)
{
	LPDIRECT3DDEVICE8 pDev = DX8Wrapper::_Get_D3D_Device8();
	struct QuadVertex { float x, y, z, w, u, v; };
	const QuadVertex quad[4] = {
		{ -1.0f,  1.0f, 0.0f, 1.0f, 0.0f, 0.0f },
		{  1.0f,  1.0f, 0.0f, 1.0f, 1.0f, 0.0f },
		{ -1.0f, -1.0f, 0.0f, 1.0f, 0.0f, 1.0f },
		{  1.0f, -1.0f, 0.0f, 1.0f, 1.0f, 1.0f }
	};
	const float halfPixel[4] = { -1.0f / (float)width, 1.0f / (float)height, 0.0f, 0.0f };

	DX8Wrapper::Set_DX8_Render_State(D3DRS_ZENABLE, FALSE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_ZWRITEENABLE, FALSE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_LIGHTING, FALSE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_ALPHABLENDENABLE, blend ? TRUE : FALSE);	// GeneralsX @feature dhaap 30/11/2026 blend: caller set SRC/DESTBLEND
	DX8Wrapper::Set_DX8_Render_State(D3DRS_ALPHATESTENABLE, FALSE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_CULLMODE, D3DCULL_NONE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_FOGENABLE, FALSE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_STENCILENABLE, FALSE);
	// GeneralsX @feature dhaap 30/11/2026 blended passes (in-scene AO) keep the destination alpha
	DX8Wrapper::Set_DX8_Render_State(D3DRS_COLORWRITEENABLE, writeMask ? writeMask : (blend ? (D3DCOLORWRITEENABLE_RED | D3DCOLORWRITEENABLE_GREEN | D3DCOLORWRITEENABLE_BLUE) : 0xF));

	pDev->SetVertexShaderConstant(0, halfPixel, 1);
	pDev->SetVertexShader(m_vsFullscreenSM3);
	pDev->SetPixelShader(pixelShader);
	pDev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, quad, sizeof(QuadVertex));
	pDev->SetPixelShader(0);
	pDev->SetVertexShader(D3DFVF_XYZRHW | D3DFVF_TEX1);
	DX8Wrapper::Invalidate_Shader_Cache();
}

// GeneralsX @feature dhaap 30/11/2026 ModernAO tuning (world units; RTS scale: map cell MAP_XY_FACTOR = 10, infantry ~10,
// tanks ~10-15 tall), shared by the in-scene multiply and the post composite.
static const float AO_RADIUS = 9.0f;			// world radius of the occlusion search
static const float AO_MAX_RADIUS_UV = 0.06f;	// screen cap (close-ups)
static const float AO_INTENSITY = 3.0f;
static const float AO_BIAS = 0.12f;			// cosine bias: flat/gently curved ground stays unoccluded
static const float AO_STRENGTH = 0.9f;		// lerp(1, ao, strength), post composite (weakened by up to 35% on bright pixels)
static const float AO_STRENGTH_IN_SCENE = 0.78f;	// in-scene multiply cannot read the scene luma: ~the post strength at mid luma
static const float FADE_START = 1400.0f;		// world distance where AO/cavity start fading out
static const float FADE_RANGE = 600.0f;
static const float CAVITY_STEP = 2.0f;			// full-res texels, integer (point taps on texel centres; 1.5 striped)
static const float CAVITY_WIDE_STEP = 5.0f;	// second, wider scale (rounded bevel look)
static const float CAVITY_HIGHLIGHT = 0.26f;
static const float CAVITY_DARKEN = 0.30f;
static const float CAVITY_GAIN = 0.45f;
static const float CAVITY_DEADZONE = 0.12f;
static const float BILATERAL_SHARPNESS = 60.0f;
// GeneralsX @feature dhaap 30/11/2026 ModernFacadeLighting footprint contact ring (SceneAOPS c4)
static const float AO_CONTACT_RADIUS = 26.0f;
static const float AO_CONTACT_INTENSITY = 2.2f;
static const float AO_CONTACT_BIAS = 0.2f;

static int getAODebugMode()
{
	static int s_debug = -1;
	if (s_debug < 0)
	{
		const char *env = getenv("GX_AO_DEBUG");
		s_debug = env ? atoi(env) : 0;
	}
	return s_debug;
}

// GeneralsX @feature dhaap 30/11/2026 ModernAO half-res AO target (+ the full-res post composite target when needOut).
bool W3DPostProcess::ensureAOTargets(bool needOut)
{
	if (m_aoTargetsFailed)
		return false;
	LPDIRECT3DDEVICE8 pDev = DX8Wrapper::_Get_D3D_Device8();
	const int halfW = (m_sceneWidth + 1) / 2;
	const int halfH = (m_sceneHeight + 1) / 2;
	HRESULT hr = S_OK;
	if (!m_aoHalfSurface)
	{
		hr = pDev->CreateTexture(halfW, halfH, 1, D3DUSAGE_RENDERTARGET, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &m_aoHalfTexture);
		if (SUCCEEDED(hr)) hr = m_aoHalfTexture->GetSurfaceLevel(0, &m_aoHalfSurface);
		if (SUCCEEDED(hr))
			fprintf(stderr, "[POST_PROCESS] ModernAO active (AO %dx%d, scene %dx%d)\n", halfW, halfH, m_sceneWidth, m_sceneHeight);
	}
	if (SUCCEEDED(hr) && needOut && !m_aoOutSurface)
	{
		// GeneralsX @feature dhaap 07/12/2026 ModernHDR: the post AO result replaces the scene, keep its format (headroom)
		hr = pDev->CreateTexture(m_sceneWidth, m_sceneHeight, 1, D3DUSAGE_RENDERTARGET, m_sceneHDR ? (D3DFORMAT)113 : D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &m_aoOutTexture);
		if (SUCCEEDED(hr)) hr = m_aoOutTexture->GetSurfaceLevel(0, &m_aoOutSurface);
	}
	if (FAILED(hr))
	{
		fprintf(stderr, "[POST_PROCESS] ModernAO targets unavailable (hr=0x%08x)\n", (unsigned)hr);
		if (m_aoHalfSurface) { m_aoHalfSurface->Release(); m_aoHalfSurface = nullptr; }
		if (m_aoHalfTexture) { m_aoHalfTexture->Release(); m_aoHalfTexture = nullptr; }
		if (m_aoOutSurface) { m_aoOutSurface->Release(); m_aoOutSurface = nullptr; }
		if (m_aoOutTexture) { m_aoOutTexture->Release(); m_aoOutTexture = nullptr; }
		m_aoTargetsFailed = true;
		return false;
	}
	return true;
}

// GeneralsX @feature dhaap 30/11/2026 SSAO, half res: scene depth -> m_aoHalfSurface. Also sets the point/clamp sampling of
// stages 0-2 used by the composite passes. Changes the render target and viewport.
void W3DPostProcess::renderAOHalf()
{
	LPDIRECT3DDEVICE8 pDev = DX8Wrapper::_Get_D3D_Device8();
	const int halfW = (m_sceneWidth + 1) / 2;
	const int halfH = (m_sceneHeight + 1) / 2;
	const Vector4 &recon = SceneDepthClass::Get_Reconstruct();
	const float zfar = SceneDepthClass::Get_Far();

	DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
	for (int stage = 0; stage < 3; ++stage)
	{
		DX8Wrapper::Set_DX8_Texture_Stage_State(stage, D3DTSS_ADDRESSU, D3DTADDRESS_CLAMP);
		DX8Wrapper::Set_DX8_Texture_Stage_State(stage, D3DTSS_ADDRESSV, D3DTADDRESS_CLAMP);
		DX8Wrapper::Set_DX8_Texture_Stage_State(stage, D3DTSS_MINFILTER, D3DTEXF_POINT);
		DX8Wrapper::Set_DX8_Texture_Stage_State(stage, D3DTSS_MAGFILTER, D3DTEXF_POINT);
		DX8Wrapper::Set_DX8_Texture_Stage_State(stage, D3DTSS_MIPFILTER, D3DTEXF_NONE);
	}

	pDev->SetRenderTarget(m_aoHalfSurface, nullptr);
	D3DVIEWPORT8 vp = {0, 0, (DWORD)halfW, (DWORD)halfH, 0.0f, 1.0f};
	pDev->SetViewport(&vp);
	pDev->SetTexture(0, SceneDepthClass::Peek_Texture());
	const float c0[4] = { recon.X, recon.Y, recon.Z, recon.W };
	const float c1[4] = { zfar, AO_RADIUS, AO_MAX_RADIUS_UV, AO_INTENSITY };
	const float c2[4] = { 1.0f / (float)m_sceneWidth, 1.0f / (float)m_sceneHeight, (float)halfW, (float)halfH };
	const float c3[4] = { AO_BIAS, 1.0f / (AO_RADIUS * AO_RADIUS), FADE_START, 1.0f / FADE_RANGE };
	pDev->SetPixelShaderConstant(0, c0, 1);
	pDev->SetPixelShaderConstant(1, c1, 1);
	pDev->SetPixelShaderConstant(2, c2, 1);
	pDev->SetPixelShaderConstant(3, c3, 1);
	// GeneralsX @feature dhaap 30/11/2026 ModernFacadeLighting footprint contact (c4.y = 0 = off: the old AO)
	const bool contact = TheGlobalData && TheGlobalData->isModernFacadeLighting();
	const float c4[4] = { AO_CONTACT_RADIUS, contact ? AO_CONTACT_INTENSITY : 0.0f,
		1.0f / (AO_CONTACT_RADIUS * AO_CONTACT_RADIUS), AO_CONTACT_BIAS };
	pDev->SetPixelShaderConstant(4, c4, 1);
	// GeneralsX @feature dhaap 07/12/2026 ModernGBuffer: s3 + c5-c8 (c8.x = 0 without a G-buffer: depth normals only)
	bindGBufferStage(3);
	setGBufferConstants(5, 8);
	drawFullscreenSM3(m_psSceneAO, halfW, halfH);
	pDev->SetTexture(3, nullptr);
}

// Composite constants c0-c3 of SceneAOCompositePS / SceneAOMultiplyPS.
static void setAOCompositeConstants(LPDIRECT3DDEVICE8 pDev, int width, int height, float strength, int debug)
{
	const int halfW = (width + 1) / 2;
	const int halfH = (height + 1) / 2;
	const Vector4 &recon = SceneDepthClass::Get_Reconstruct();
	const float zfar = SceneDepthClass::Get_Far();
	const float pixelAngle = fabsf(recon.Z) / (float)height;
	const float c0[4] = { 1.0f / (float)width, 1.0f / (float)height, (float)halfW, (float)halfH };
	const float c1[4] = { strength, CAVITY_HIGHLIGHT, CAVITY_DARKEN, (float)debug };
	const float c2[4] = { CAVITY_STEP, 1.0f / (CAVITY_STEP * WWMath::Max(pixelAngle, 1e-6f)), FADE_START / zfar, zfar / FADE_RANGE };
	const float c3[4] = { BILATERAL_SHARPNESS, CAVITY_DEADZONE, CAVITY_GAIN, CAVITY_WIDE_STEP };
	pDev->SetPixelShaderConstant(0, c0, 1);
	pDev->SetPixelShaderConstant(1, c1, 1);
	pDev->SetPixelShaderConstant(2, c2, 1);
	pDev->SetPixelShaderConstant(3, c3, 1);
}

// GeneralsX @bugfix dhaap 30/11/2026 Invalidate_Cached_Render_States leaves 0x12345678 in the render state cache, and the
// scene-global states below are only sent once per scene (Set_Fog / light environment). Mid-scene (in-scene AO) the
// MeshLit path of the translucent meshes that follow reads fog start/end/mode from the cache: re-seed it from the device.
static void reseedSceneGlobalRenderStates(LPDIRECT3DDEVICE8 pDev)
{
	static const D3DRENDERSTATETYPE s_globalStates[] = {
		D3DRS_FOGSTART, D3DRS_FOGEND, D3DRS_FOGCOLOR, D3DRS_FOGTABLEMODE, D3DRS_FOGVERTEXMODE, D3DRS_RANGEFOGENABLE, D3DRS_AMBIENT };
	for (size_t i = 0; i < sizeof(s_globalStates) / sizeof(s_globalStates[0]); ++i)
	{
		DWORD value = 0;
		if (SUCCEEDED(pDev->GetRenderState(s_globalStates[i], &value)))
			DX8Wrapper::Set_DX8_Render_State(s_globalStates[i], value);
	}
}

// GeneralsX @bugfix dhaap 30/11/2026 device value when the cache was invalidated (see reseedSceneGlobalRenderStates)
static DWORD getSceneRenderState(LPDIRECT3DDEVICE8 pDev, D3DRENDERSTATETYPE state)
{
	DWORD value = DX8Wrapper::Get_DX8_Render_State(state);
	if (value == 0x12345678)
	{
		DWORD deviceValue = 0;
		if (SUCCEEDED(pDev->GetRenderState(state, &deviceValue)))
			value = deviceValue;
	}
	return value;
}

// GeneralsX @feature dhaap 30/11/2026 ModernContactShadows tuning (world units, see ContactShadowPS)
static const float CS_RAY_LENGTH = 14.0f;		// ~ an infantry height: contact range, the shadow map covers the rest
static const float CS_THICKNESS = 5.0f;		// assumed thickness of a depth-buffer surface (+ 0.25 x distance)
static const float CS_BIAS = 0.3f;				// start offset along the normal (+ 0.002 x view depth)
static const float CS_STRENGTH_SHADOWMAP = 0.5f;	// darkening of a contact-shadowed sunlit pixel (shadow map active)
static const float CS_STRENGTH_NO_SHADOWMAP = 0.4f;
static const float CS_FULL_NDL = 0.25f;		// N.L for full strength (grazing sun: the lighting is dim already)
// GeneralsX @feature dhaap 30/11/2026 ModernSSGI tuning (see SSGIPS / SSGICompositePS)
static const float GI_RAY_LENGTH = 40.0f;
static const float GI_THICKNESS = 12.0f;
static const float GI_MAX_RAY_UV = 0.12f;
static const float GI_STRENGTH = 0.9f;
static const float GI_MAX_ADD = 0.16f;
static const float GI_FADE_START = 1300.0f;
static const float GI_FADE_RANGE = 500.0f;

static int getEnvInt(const char *name, int &cache)
{
	if (cache < -1000)
	{
		const char *env = getenv(name);
		cache = env ? atoi(env) : 0;
	}
	return cache;
}

// GeneralsX @feature dhaap 30/11/2026 sun direction (towards the sun) in the view space of the depth pass camera
static Vector3 getSunViewDirection()
{
	Vector3 toSun(0.0f, 0.0f, 1.0f);
	if (TheGlobalData)
	{
		const GlobalData::TerrainLighting &sunLight = TheGlobalData->m_terrainLighting[(Int)TheGlobalData->m_timeOfDay][0];
		toSun.Set(-sunLight.lightPos.x, -sunLight.lightPos.y, -sunLight.lightPos.z);
		if (toSun.Length2() < 1e-6f)
			toSun.Set(0.0f, 0.0f, 1.0f);
		toSun.Normalize();
	}
	const Matrix3D &cam = SceneDepthClass::Get_Camera_Transform();
	return Vector3(
		cam[0][0] * toSun.X + cam[1][0] * toSun.Y + cam[2][0] * toSun.Z,
		cam[0][1] * toSun.X + cam[1][1] * toSun.Y + cam[2][1] * toSun.Z,
		cam[0][2] * toSun.X + cam[1][2] * toSun.Y + cam[2][2] * toSun.Z);
}

bool W3DPostProcess::wantsSceneSplit()
{
	return TheGlobalData && (TheGlobalData->isModernAO() || TheGlobalData->isModernContactShadows() ||
		TheGlobalData->isModernSSGI() || TheGlobalData->isModernSSR() || TheGlobalData->isModernTAA());	// GeneralsX @feature dhaap 07/12/2026 + ModernTAA
}

// GeneralsX @feature dhaap 30/11/2026 ModernContactShadows: ContactShadowPS into m_aoHalfSurface. After SceneAOPS only the
// green channel is written (R keeps the AO); without AO all channels (R = 1 = no AO). Uses the stage 0 point/clamp sampling
// set by renderAOHalf or sets it itself.
void W3DPostProcess::renderContactHalf(bool afterAO)
{
	LPDIRECT3DDEVICE8 pDev = DX8Wrapper::_Get_D3D_Device8();
	const int halfW = (m_sceneWidth + 1) / 2;
	const int halfH = (m_sceneHeight + 1) / 2;
	const Vector4 &recon = SceneDepthClass::Get_Reconstruct();
	const float zfar = SceneDepthClass::Get_Far();
	const Matrix3D &cam = SceneDepthClass::Get_Camera_Transform();
	const Vector3 sunView = getSunViewDirection();
	static int s_debug = -10000;
	// GX_CS_DEBUG=1: full strength without the shadow map test (shows what the march finds)
	const bool shadowMap = SunShadowMapClass::Is_Active() && getEnvInt("GX_CS_DEBUG", s_debug) == 0;

	if (!afterAO)
	{
		DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
		for (int stage = 0; stage < 3; ++stage)
		{
			DX8Wrapper::Set_DX8_Texture_Stage_State(stage, D3DTSS_ADDRESSU, D3DTADDRESS_CLAMP);
			DX8Wrapper::Set_DX8_Texture_Stage_State(stage, D3DTSS_ADDRESSV, D3DTADDRESS_CLAMP);
			DX8Wrapper::Set_DX8_Texture_Stage_State(stage, D3DTSS_MINFILTER, D3DTEXF_POINT);
			DX8Wrapper::Set_DX8_Texture_Stage_State(stage, D3DTSS_MAGFILTER, D3DTEXF_POINT);
			DX8Wrapper::Set_DX8_Texture_Stage_State(stage, D3DTSS_MIPFILTER, D3DTEXF_NONE);
		}
		pDev->SetRenderTarget(m_aoHalfSurface, nullptr);
		D3DVIEWPORT8 vp = {0, 0, (DWORD)halfW, (DWORD)halfH, 0.0f, 1.0f};
		pDev->SetViewport(&vp);
	}
	pDev->SetTexture(0, SceneDepthClass::Peek_Texture());
	if (shadowMap)
		SunShadowMapClass::Apply_Receiver();	// c2-c9 + s7

	const float c0[4] = { recon.X, recon.Y, recon.Z, recon.W };
	const float c1[4] = { zfar, CS_RAY_LENGTH, CS_THICKNESS, CS_BIAS };
	const float c10[4] = { 1.0f / (float)m_sceneWidth, 1.0f / (float)m_sceneHeight, (float)halfW, (float)halfH };
	const float c11[4] = { sunView.X, sunView.Y, sunView.Z, shadowMap ? 1.0f : 0.0f };
	const float c12[12] = {
		cam[0][0], cam[0][1], cam[0][2], cam[0][3],
		cam[1][0], cam[1][1], cam[1][2], cam[1][3],
		cam[2][0], cam[2][1], cam[2][2], cam[2][3] };
	const float c15[4] = { FADE_START, 1.0f / FADE_RANGE, 1.0f / CS_FULL_NDL, 0.0f };
	pDev->SetPixelShaderConstant(0, c0, 1);
	pDev->SetPixelShaderConstant(1, c1, 1);
	pDev->SetPixelShaderConstant(10, c10, 1);
	pDev->SetPixelShaderConstant(11, c11, 1);
	pDev->SetPixelShaderConstant(12, c12, 3);
	pDev->SetPixelShaderConstant(15, c15, 1);
	bindGBufferStage(1);	// GeneralsX @feature dhaap 07/12/2026 ModernGBuffer: s1 + c16 (camera rows are c12-c14 already)
	setGBufferConstants(-1, 16);
	drawFullscreenSM3(m_psContactShadow, halfW, halfH, false, afterAO ? D3DCOLORWRITEENABLE_GREEN : 0xF);
	pDev->SetTexture(1, nullptr);
	if (shadowMap)
		SunShadowMapClass::Unbind();
}

// GeneralsX @feature dhaap 30/11/2026 ModernSSGI / ModernSSR: full-res opaque copy (scene target format, no MSAA) and, for
// SSGI, the half-res bounce target.
bool W3DPostProcess::ensureSplitTargets(D3DFORMAT format, bool needGI)
{
	if (m_splitTargetsFailed)
		return false;
	LPDIRECT3DDEVICE8 pDev = DX8Wrapper::_Get_D3D_Device8();
	HRESULT hr = S_OK;
	if (m_opaqueSurface)
	{
		D3DSURFACE_DESC d;
		if (SUCCEEDED(m_opaqueSurface->GetDesc(&d)) && d.Format != format)
		{
			m_opaqueSurface->Release(); m_opaqueSurface = nullptr;
			m_opaqueTexture->Release(); m_opaqueTexture = nullptr;
		}
	}
	if (!m_opaqueSurface)
	{
		hr = pDev->CreateTexture(m_sceneWidth, m_sceneHeight, 1, D3DUSAGE_RENDERTARGET, format, D3DPOOL_DEFAULT, &m_opaqueTexture);
		if (SUCCEEDED(hr)) hr = m_opaqueTexture->GetSurfaceLevel(0, &m_opaqueSurface);
		if (SUCCEEDED(hr))
			fprintf(stderr, "[POST_PROCESS] opaque scene copy %dx%d (ModernSSGI/ModernSSR)\n", m_sceneWidth, m_sceneHeight);
	}
	if (SUCCEEDED(hr) && needGI && !m_giHalfSurface)
	{
		hr = pDev->CreateTexture((m_sceneWidth + 1) / 2, (m_sceneHeight + 1) / 2, 1, D3DUSAGE_RENDERTARGET, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &m_giHalfTexture);
		if (SUCCEEDED(hr)) hr = m_giHalfTexture->GetSurfaceLevel(0, &m_giHalfSurface);
	}
	if (FAILED(hr))
	{
		fprintf(stderr, "[POST_PROCESS] ModernSSGI/ModernSSR targets unavailable (hr=0x%08x)\n", (unsigned)hr);
		if (m_opaqueSurface) { m_opaqueSurface->Release(); m_opaqueSurface = nullptr; }
		if (m_opaqueTexture) { m_opaqueTexture->Release(); m_opaqueTexture = nullptr; }
		if (m_giHalfSurface) { m_giHalfSurface->Release(); m_giHalfSurface = nullptr; }
		if (m_giHalfTexture) { m_giHalfTexture->Release(); m_giHalfTexture = nullptr; }
		m_splitTargetsFailed = true;
		return false;
	}
	return true;
}

// GeneralsX @feature dhaap 30/11/2026 ModernSSGI: bounce at half res from depth + the opaque copy, then the bilateral upsample
// added (ONE, ONE) onto the scene target. GX_SSGI_DEBUG=1 adds the raw bounce.
void W3DPostProcess::renderSSGIHalf()
{
	LPDIRECT3DDEVICE8 pDev = DX8Wrapper::_Get_D3D_Device8();
	const int halfW = (m_sceneWidth + 1) / 2;
	const int halfH = (m_sceneHeight + 1) / 2;
	const Vector4 &recon = SceneDepthClass::Get_Reconstruct();
	const float zfar = SceneDepthClass::Get_Far();

	DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
	for (int stage = 0; stage < 3; ++stage)
	{
		DX8Wrapper::Set_DX8_Texture_Stage_State(stage, D3DTSS_ADDRESSU, D3DTADDRESS_CLAMP);
		DX8Wrapper::Set_DX8_Texture_Stage_State(stage, D3DTSS_ADDRESSV, D3DTADDRESS_CLAMP);
		DX8Wrapper::Set_DX8_Texture_Stage_State(stage, D3DTSS_MINFILTER, D3DTEXF_POINT);
		DX8Wrapper::Set_DX8_Texture_Stage_State(stage, D3DTSS_MAGFILTER, D3DTEXF_POINT);
		DX8Wrapper::Set_DX8_Texture_Stage_State(stage, D3DTSS_MIPFILTER, D3DTEXF_NONE);
	}
	// the hit colour is read bilinear (half-res rays land between texels)
	DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_MINFILTER, D3DTEXF_LINEAR);
	DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_MAGFILTER, D3DTEXF_LINEAR);

	pDev->SetRenderTarget(m_giHalfSurface, nullptr);
	D3DVIEWPORT8 vpHalf = {0, 0, (DWORD)halfW, (DWORD)halfH, 0.0f, 1.0f};
	pDev->SetViewport(&vpHalf);
	pDev->SetTexture(0, SceneDepthClass::Peek_Texture());
	pDev->SetTexture(1, m_opaqueTexture);
	pDev->SetTexture(2, nullptr);
	const float c0[4] = { recon.X, recon.Y, recon.Z, recon.W };
	const float c1[4] = { zfar, GI_RAY_LENGTH, GI_THICKNESS, GI_MAX_RAY_UV };
	const float c2[4] = { 1.0f / (float)m_sceneWidth, 1.0f / (float)m_sceneHeight, (float)halfW, (float)halfH };
	const float c3[4] = { GI_FADE_START, 1.0f / GI_FADE_RANGE, 0.0f, 0.0f };
	pDev->SetPixelShaderConstant(0, c0, 1);
	pDev->SetPixelShaderConstant(1, c1, 1);
	pDev->SetPixelShaderConstant(2, c2, 1);
	pDev->SetPixelShaderConstant(3, c3, 1);
	bindGBufferStage(2);	// GeneralsX @feature dhaap 07/12/2026 ModernGBuffer: s2 + c4-c7
	setGBufferConstants(4, 7);
	drawFullscreenSM3(m_psSSGI, halfW, halfH);
	pDev->SetTexture(2, nullptr);
}

void W3DPostProcess::renderSSGIComposite(IDirect3DSurface8 *sceneTarget, IDirect3DSurface8 *sceneDepth)
{
	static int s_debug = -10000;
	LPDIRECT3DDEVICE8 pDev = DX8Wrapper::_Get_D3D_Device8();
	const int halfW = (m_sceneWidth + 1) / 2;
	const int halfH = (m_sceneHeight + 1) / 2;

	// the sampler states the march set (other passes may have run in between)
	DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
	for (int stage = 0; stage < 3; ++stage)
	{
		DX8Wrapper::Set_DX8_Texture_Stage_State(stage, D3DTSS_ADDRESSU, D3DTADDRESS_CLAMP);
		DX8Wrapper::Set_DX8_Texture_Stage_State(stage, D3DTSS_ADDRESSV, D3DTADDRESS_CLAMP);
		DX8Wrapper::Set_DX8_Texture_Stage_State(stage, D3DTSS_MINFILTER, D3DTEXF_POINT);
		DX8Wrapper::Set_DX8_Texture_Stage_State(stage, D3DTSS_MAGFILTER, D3DTEXF_POINT);
		DX8Wrapper::Set_DX8_Texture_Stage_State(stage, D3DTSS_MIPFILTER, D3DTEXF_NONE);
	}
	pDev->SetRenderTarget(sceneTarget, sceneDepth);
	D3DVIEWPORT8 vp = {0, 0, (DWORD)m_sceneWidth, (DWORD)m_sceneHeight, 0.0f, 1.0f};
	pDev->SetViewport(&vp);
	pDev->SetTexture(0, m_opaqueTexture);
	pDev->SetTexture(1, SceneDepthClass::Peek_Texture());
	pDev->SetTexture(2, m_giHalfTexture);
	const float k0[4] = { 1.0f / (float)m_sceneWidth, 1.0f / (float)m_sceneHeight, (float)halfW, (float)halfH };
	const float k1[4] = { GI_STRENGTH, BILATERAL_SHARPNESS, GI_MAX_ADD, (float)getEnvInt("GX_SSGI_DEBUG", s_debug) };
	pDev->SetPixelShaderConstant(0, k0, 1);
	pDev->SetPixelShaderConstant(1, k1, 1);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_SRCBLEND, D3DBLEND_ONE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_DESTBLEND, D3DBLEND_ONE);
	drawFullscreenSM3(m_psSSGIComposite, m_sceneWidth, m_sceneHeight, true);
}

// GeneralsX @feature dhaap 30/11/2026 ModernAO in the scene (see W3DPostProcess.h). The current render target is the scene
// target (MSAA colour + depth, or m_sceneSurface); the multiply quad covers it fully (depth 1 = sky -> factor 1), so the
// MSAA samples keep their coverage and only get scaled. Destination alpha is left untouched.
// GeneralsX @feature dhaap 30/11/2026 + ModernContactShadows (joins the multiply), then the opaque copy (ModernSSGI /
// ModernSSR) and the ModernSSGI bounce (added).
bool W3DPostProcess::applySceneAOInScene()
{
	GXBridge::Set_SRGB_Mask(0);	// GeneralsX @feature dhaap 07/12/2026 ModernHDR: raw passes below never sample with sRGB decode
	static int s_forcePost = -1;
	if (s_forcePost < 0)
	{
		const char *env = getenv("GX_AO_POST");
		s_forcePost = (env && atoi(env) != 0) ? 1 : 0;
	}
	if (!m_isSceneActive || !TheGlobalData)
		return false;
	if (!m_vsFullscreenSM3 || !SceneDepthClass::Is_Valid())
		return false;
	if (SceneDepthClass::Get_Width() != m_sceneWidth || SceneDepthClass::Get_Height() != m_sceneHeight)
		return false;
	// AO forced to post (GX_AO_POST / GX_AO_DEBUG): the in-scene multiply (AO + contact shadows) is skipped
	const bool multiplyOk = !s_forcePost && getAODebugMode() <= 0 && m_psSceneAOMultiply;
	const bool doAO = multiplyOk && TheGlobalData->isModernAO() && m_psSceneAO;
	const bool doContact = multiplyOk && TheGlobalData->isModernContactShadows() && m_psContactShadow;
	const bool doSSGI = TheGlobalData->isModernSSGI() && m_psSSGI && m_psSSGIComposite;
	// GeneralsX @feature dhaap 07/12/2026 ModernReflections: metal / glass SSR reads the opaque copy too
	const bool doMetalSSR = m_envValid && wantMetalSSR() && getGBufferTexture() != nullptr;
	const bool doWet = (wantWeatherWet() || wantWeatherSnow()) && getGBufferTexture() != nullptr;	// GeneralsX @feature dhaap 10/12/2026 ModernWeather: wet surfaces / puddles reflect the opaque copy
	const bool doGroundBlend = wantGroundBlend() && getGBufferTexture() != nullptr;	// GeneralsX @feature dhaap 10/12/2026 ModernGroundBlend: reads the opaque copy (surface detail)
	const bool doWeathering = wantWeathering() && getGBufferTexture() != nullptr;	// GeneralsX @feature dhaap 10/12/2026 ModernWeathering: runs in the copy branch with the ground blend
	const bool doCopy = doSSGI || TheGlobalData->isModernSSR() || doMetalSSR || doWet || doGroundBlend || doWeathering;
	const bool doTAA = m_taaJitterActive;	// GeneralsX @feature dhaap 07/12/2026 ModernTAA (beginTAAFrame turned the jitter on for this scene)
	if (!doAO && !doContact && !doCopy && !doTAA)
		return false;
	const bool doMultiply = (doAO || doContact) && ensureAOTargets(false);

	LPDIRECT3DDEVICE8 pDev = DX8Wrapper::_Get_D3D_Device8();
	IDirect3DSurface8 *sceneTarget = nullptr;
	IDirect3DSurface8 *sceneDepth = nullptr;
	if (FAILED(pDev->GetRenderTarget(&sceneTarget)) || !sceneTarget)
		return false;
	D3DSURFACE_DESC desc;
	if (FAILED(sceneTarget->GetDesc(&desc)) || (int)desc.Width != m_sceneWidth || (int)desc.Height != m_sceneHeight)
	{
		sceneTarget->Release();
		return false;
	}
	const bool copyOk = doCopy && ensureSplitTargets(desc.Format, doSSGI);
	if (!doMultiply && !copyOk && !doTAA)
	{
		sceneTarget->Release();
		return false;
	}
	if (FAILED(pDev->GetDepthStencilSurface(&sceneDepth)))
		sceneDepth = nullptr;
	D3DVIEWPORT8 savedVp;
	pDev->GetViewport(&savedVp);
	// raw device values of every state the passes below change, restored before the scene continues
	static const D3DRENDERSTATETYPE s_savedStateTypes[] = {
		D3DRS_ZENABLE, D3DRS_ZWRITEENABLE, D3DRS_LIGHTING, D3DRS_ALPHABLENDENABLE, D3DRS_ALPHATESTENABLE, D3DRS_CULLMODE,
		D3DRS_FOGENABLE, D3DRS_STENCILENABLE, D3DRS_COLORWRITEENABLE, D3DRS_SRCBLEND, D3DRS_DESTBLEND };
	const int numSaved = (int)(sizeof(s_savedStateTypes) / sizeof(s_savedStateTypes[0]));
	DWORD savedStates[sizeof(s_savedStateTypes) / sizeof(s_savedStateTypes[0])];
	for (int i = 0; i < numSaved; ++i)
	{
		savedStates[i] = 0;
		pDev->GetRenderState(s_savedStateTypes[i], &savedStates[i]);
	}

	if (!doMultiply)
		flushPendingSky();	// GeneralsX @perf dhaap 27/12/2026 the scene target is still bound: before the copy / TAA below
	if (doMultiply)
	{
		if (doAO)
			renderAOHalf();
		if (doContact)
			renderContactHalf(doAO);

		pDev->SetRenderTarget(sceneTarget, sceneDepth);
		// GeneralsX @perf dhaap 27/12/2026 ModernSky joins this render pass (it was a pass of its own before the depth prepass)
		pDev->SetViewport(&savedVp);
		flushPendingSky();
		D3DVIEWPORT8 vp = {0, 0, (DWORD)m_sceneWidth, (DWORD)m_sceneHeight, 0.0f, 1.0f};
		pDev->SetViewport(&vp);
		pDev->SetTexture(0, nullptr);
		pDev->SetTexture(1, SceneDepthClass::Peek_Texture());
		pDev->SetTexture(2, m_aoHalfTexture);
		setAOCompositeConstants(pDev, m_sceneWidth, m_sceneHeight, AO_STRENGTH_IN_SCENE, 0);
		bindGBufferStage(3);	// GeneralsX @feature dhaap 07/12/2026 ModernGBuffer: s3 + c5-c9
		setGBufferConstants(5, 8);
		if (!doAO)
		{
			// contact shadows only: AO and cavity neutral
			const float c1[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
			pDev->SetPixelShaderConstant(1, c1, 1);
		}
		static int s_csDebug = -10000;
		float csStrength = SunShadowMapClass::Is_Active() ? CS_STRENGTH_SHADOWMAP : CS_STRENGTH_NO_SHADOWMAP;
		if (getEnvInt("GX_CS_DEBUG", s_csDebug) != 0)
			csStrength = 1.0f;
		const float c4[4] = { csStrength, doContact ? 1.0f : 0.0f, 0.0f, 0.0f };
		pDev->SetPixelShaderConstant(4, c4, 1);
		// 2x modulate: dst * src + src * dst = dst * (AO x cavity); cavity highlights (> 1) survive because src = factor / 2.
		DX8Wrapper::Set_DX8_Render_State(D3DRS_SRCBLEND, D3DBLEND_DESTCOLOR);
		DX8Wrapper::Set_DX8_Render_State(D3DRS_DESTBLEND, D3DBLEND_SRCCOLOR);
		drawFullscreenSM3(m_psSceneAOMultiply, m_sceneWidth, m_sceneHeight, true);
		for (int stage = 0; stage < 4; ++stage)	// GeneralsX @feature dhaap 07/12/2026 + the G-buffer on stage 3
			pDev->SetTexture(stage, nullptr);
	}

	if (copyOk)
	{
		// resolve/copy of the opaque lit scene (DXVK: StretchRect, resolves MSAA), then the SSGI bounce on top
		if (SUCCEEDED(pDev->CopyRects(sceneTarget, nullptr, 0, m_opaqueSurface, nullptr)))
		{
			m_opaqueCopyValid = true;
			if (doSSGI)
				renderSSGIHalf();	// GeneralsX @perf dhaap 27/12/2026 reads the copy, the depth and the G-buffer only: before the scene target is bound again
			if (doGroundBlend)
				renderGroundBlend(sceneTarget, sceneDepth);	// GeneralsX @feature dhaap 10/12/2026 ModernGroundBlend (before SSR / SSGI / weather: they see the grounded bases)
			if (doWeathering)
				renderWeathering(sceneTarget, sceneDepth);	// GeneralsX @feature dhaap 10/12/2026 ModernWeathering
			if (doMetalSSR)
				renderMetalSSR(sceneTarget, sceneDepth);	// GeneralsX @feature dhaap 07/12/2026 ModernReflections
			if (doSSGI)
				renderSSGIComposite(sceneTarget, sceneDepth);
			if (doWet)
			{
				renderWeatherWet(sceneTarget, sceneDepth);
				renderWeatherSnow(sceneTarget, sceneDepth);	// GeneralsX @feature dhaap 10/12/2026 ModernWeather snow cover
			}	// GeneralsX @feature dhaap 10/12/2026 ModernWeather (before TAA, water and particles)
		}
		else
		{
			fprintf(stderr, "[POST_PROCESS] opaque scene copy failed; ModernSSGI/ModernSSR disabled\n");
			m_splitTargetsFailed = true;
		}
		for (int stage = 0; stage < 3; ++stage)
			pDev->SetTexture(stage, nullptr);
	}

	// GeneralsX @feature dhaap 07/12/2026 ModernTAA: accumulate the finished opaque world (after AO / contact shadows / SSR / SSGI)
	if (doTAA)
	{
		resolveTAA(sceneTarget, sceneDepth);
		for (int stage = 0; stage < 4; ++stage)
			pDev->SetTexture(stage, nullptr);
	}

	pDev->SetRenderTarget(sceneTarget, sceneDepth);
	pDev->SetViewport(&savedVp);
	for (int i = 0; i < numSaved; ++i)
		pDev->SetRenderState(s_savedStateTypes[i], savedStates[i]);
	sceneTarget->Release();
	if (sceneDepth) sceneDepth->Release();
	// The scene continues (water, translucent, particles): drop every cached state the raw calls above went around.
	DX8Wrapper::Invalidate_Cached_Render_States();
	reseedSceneGlobalRenderStates(pDev);	// GeneralsX @bugfix dhaap 30/11/2026 map fog of the meshes drawn after this
	// GeneralsX @feature dhaap 07/12/2026 ModernTAA: water, translucent meshes, particles and the UI are drawn without the jitter
	if (doTAA)
		endTAAJitter();

	m_aoAppliedInScene = doMultiply && doAO;
	static bool s_logged = false;
	if (!s_logged)
	{
		s_logged = true;
		fprintf(stderr, "[POST_PROCESS] in-scene lighting at the AO split: AO %d, contact shadows %d (shadow map %d), opaque copy %d, SSGI %d\n",
			(doMultiply && doAO) ? 1 : 0, (doMultiply && doContact) ? 1 : 0, SunShadowMapClass::Is_Active() ? 1 : 0,
			m_opaqueCopyValid ? 1 : 0, (m_opaqueCopyValid && doSSGI) ? 1 : 0);
	}
	return m_aoAppliedInScene;
}

// GeneralsX @feature dhaap 30/11/2026 ModernAO in post (fallback when the in-scene multiply did not run, and GX_AO_DEBUG):
// screen-space AO (half res) and the AO + cavity composite (full res) from the camera depth prepass (SceneDepthClass,
// rendered by RTS3DScene). Result in m_aoOutTexture. GX_AO_DEBUG=1 shows AO x cavity only, 2 AO, 3 cavity.
bool W3DPostProcess::renderSceneAO()
{
	if (!m_vsFullscreenSM3 || !m_psSceneAO || !m_psSceneAOComposite || m_aoTargetsFailed || !SceneDepthClass::Is_Valid())
		return false;
	if (SceneDepthClass::Get_Width() != m_sceneWidth || SceneDepthClass::Get_Height() != m_sceneHeight)
		return false;
	if (!ensureAOTargets(true))
		return false;

	LPDIRECT3DDEVICE8 pDev = DX8Wrapper::_Get_D3D_Device8();

	// 1. SSAO, half res: depth -> m_aoHalfSurface
	renderAOHalf();

	// 2. Composite, full res: scene x AO (bilateral upsample) x cavity -> m_aoOutSurface
	{
		pDev->SetRenderTarget(m_aoOutSurface, nullptr);
		D3DVIEWPORT8 vp = {0, 0, (DWORD)m_sceneWidth, (DWORD)m_sceneHeight, 0.0f, 1.0f};
		pDev->SetViewport(&vp);
		pDev->SetTexture(0, m_sceneTexture);
		pDev->SetTexture(1, SceneDepthClass::Peek_Texture());
		pDev->SetTexture(2, m_aoHalfTexture);
		setAOCompositeConstants(pDev, m_sceneWidth, m_sceneHeight, AO_STRENGTH, getAODebugMode());
		bindGBufferStage(3);	// GeneralsX @feature dhaap 07/12/2026 ModernGBuffer: s3 + c5-c9
		setGBufferConstants(5, 8);
		drawFullscreenSM3(m_psSceneAOComposite, m_sceneWidth, m_sceneHeight);
	}

	for (int stage = 0; stage < 4; ++stage)
		pDev->SetTexture(stage, nullptr);
	DX8Wrapper::Invalidate_Cached_Render_States();
	return true;
}

// GeneralsX @feature dhaap 30/11/2026 ModernAtmosphere tuning (world units, see AtmospherePS). The default RTS camera sees
// the near (bottom) edge of the view at roughly the start distance; the haze grows toward the top of the screen.
static const float ATM_EXTINCTION = 1.0f / 1100.0f;	// per world unit past the start, at the reference height
static const float ATM_MAX_HAZE = 0.6f;				// cap of (1 - transmittance)
static const float ATM_START_SCALE = 0.95f;			// start = this x ground distance at the bottom-centre of the view
static const float ATM_START_RAMP = 250.0f;			// haze eases in over this distance past the start
static const float ATM_SCALE_HEIGHT = 120.0f;			// height falloff (thicker in valleys, thinner on hill tops/towers)
static const float ATM_HEIGHT_MIN = 0.6f;
static const float ATM_HEIGHT_MAX = 1.6f;
static const float ATM_HG_G = 0.45f;				// forward-scatter anisotropy
static const float ATM_SUN_WEIGHT = 0.22f;			// sun lobe share of the inscatter colour

// GeneralsX @feature dhaap 08/12/2026 ModernHeightFog tuning (AtmosphereFogPS c8-c9). Reference = low ground of the map
// (10th height percentile + 15% of the way to the median); density at the reference = HFOG_DENSITY_SCALE / scale height,
// i.e. a steep RTS view ray crossing the layer down to the reference gets an optical depth of about HFOG_DENSITY_SCALE.
static float HFOG_DENSITY_SCALE = 0.035f;
static float HFOG_MAX = 0.25f;				// cap of the fog amount (deep pits, grazing views)
static const float HFOG_SUN_WEIGHT = 0.2f;
static const float HFOG_SCALE_MIN = 16.0f;
static const float HFOG_SCALE_MAX = 40.0f;

static int getAtmosphereDebugMode()
{
	static int s_debug = -1;
	if (s_debug < 0)
	{
		const char *env = getenv("GX_ATM_DEBUG");
		s_debug = env ? atoi(env) : 0;
	}
	return s_debug;
}

// GeneralsX @bugfix dhaap 24/12/2026 shroud texture + view position -> shroud uv for ShroudView.hlsli (c10-c12). The mapping is
// the one of ShroudTextureShader::set. Without a shroud (or usable depth) c12.x = 0 and the passes behave as if all was clear.
void W3DPostProcess::bindShroud(int stage)
{
	LPDIRECT3DDEVICE8 pDev = DX8Wrapper::_Get_D3D_Device8();
	float c[3][4] = { { 0.0f, 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f, 0.0f } };
	W3DShroud *shroud = TheTerrainRenderObject ? TheTerrainRenderObject->getShroud() : nullptr;
	TextureClass *tex = shroud ? shroud->getShroudTexture() : nullptr;
	static const bool s_off = getenv("GX_NOSHROUDPOST") != nullptr;	// dev: the look before the fix
	IDirect3DBaseTexture8 *d3dTex = (tex && !s_off && SceneDepthClass::Is_Valid()) ? tex->Peek_D3D_Base_Texture() : nullptr;
	if (d3dTex && TheTerrainRenderObject->getMap() && shroud->getTextureWidth() > 0 && shroud->getTextureHeight() > 0 && TheGlobalData->m_fogAlpha > 0)
	{
		const Matrix3D &cam = SceneDepthClass::Get_Camera_Transform();
		const float su = 1.0f / (shroud->getCellWidth() * shroud->getTextureWidth());
		const float sv = 1.0f / (shroud->getCellHeight() * shroud->getTextureHeight());
		for (int i = 0; i < 4; ++i)
		{
			c[0][i] = cam[0][i] * su;
			c[1][i] = cam[1][i] * sv;
		}
		c[0][3] += (shroud->getCellWidth() - (float)shroud->getDrawOriginX()) * su;
		c[1][3] += (shroud->getCellHeight() - (float)shroud->getDrawOriginY()) * sv;
		c[2][0] = 1.0f;
		c[2][1] = 255.0f / (float)TheGlobalData->m_fogAlpha;
	}
	DX8Wrapper::Set_DX8_Texture_Stage_State(stage, D3DTSS_ADDRESSU, D3DTADDRESS_CLAMP);
	DX8Wrapper::Set_DX8_Texture_Stage_State(stage, D3DTSS_ADDRESSV, D3DTADDRESS_CLAMP);
	DX8Wrapper::Set_DX8_Texture_Stage_State(stage, D3DTSS_MINFILTER, D3DTEXF_LINEAR);
	DX8Wrapper::Set_DX8_Texture_Stage_State(stage, D3DTSS_MAGFILTER, D3DTEXF_LINEAR);
	DX8Wrapper::Set_DX8_Texture_Stage_State(stage, D3DTSS_MIPFILTER, D3DTEXF_NONE);
	pDev->SetTexture(stage, c[2][0] > 0.0f ? d3dTex : nullptr);
	for (int r = 0; r < 3; ++r)
		pDev->SetPixelShaderConstant(10 + r, c[r], 1);
}

void W3DPostProcess::unbindShroud(int stage)
{
	DX8Wrapper::_Get_D3D_Device8()->SetTexture(stage, nullptr);
	DX8Wrapper::Set_DX8_Texture_Stage_State(stage, D3DTSS_MINFILTER, D3DTEXF_POINT);
	DX8Wrapper::Set_DX8_Texture_Stage_State(stage, D3DTSS_MAGFILTER, D3DTEXF_POINT);
}

// GeneralsX @feature dhaap 30/11/2026 ModernAtmosphere: aerial-perspective haze (AtmospherePS) from the camera depth prepass,
// blended (ONE, SRCALPHA) onto target, the post chain's current source (resolved scene or the post AO result). Opaque depth
// only: water, particles and translucent meshes get the haze of the opaque surface behind them; the sky (nothing in the
// depth) is untouched. Colour from the map's time-of-day lights, a warm forward-scatter lobe toward the sun, and the
// D3D map fog (if a map enables it) is respected (haze covers only what the fog did not, colour blended toward the fog's).
// GeneralsX @bugfix dhaap 26/12/2026 inScene: the caller restores the render states; the same air goes to the soft particles
bool W3DPostProcess::applyAtmosphere(IDirect3DSurface8 *target, IDirect3DSurface8 *depth, bool inScene)
{
	if (!target || !m_vsFullscreenSM3 || !SceneDepthClass::Is_Valid() || !TheGlobalData)
		return false;
	if (SceneDepthClass::Get_Width() != m_sceneWidth || SceneDepthClass::Get_Height() != m_sceneHeight)
		return false;
	// GeneralsX @feature dhaap 08/12/2026 ModernHeightFog: the fog variant also carries the haze (zero extinction when ModernAtmosphere is off)
	const bool doHaze = TheGlobalData->isModernAtmosphere();
	const bool doFog = TheGlobalData->isModernHeightFog() && m_psAtmosphereFog != 0;
	const DWORD ps = doFog ? m_psAtmosphereFog : (doHaze ? m_psAtmosphere : 0);
	if (!ps)
		return false;

	LPDIRECT3DDEVICE8 pDev = DX8Wrapper::_Get_D3D_Device8();
	const Vector4 &recon = SceneDepthClass::Get_Reconstruct();
	const float zfar = SceneDepthClass::Get_Far();
	const Matrix3D &cam = SceneDepthClass::Get_Camera_Transform();
	const Vector3 camPos = cam.Get_Translation();

	// haze height reference: terrain height around the camera pivot, eased so scrolling over cliffs does not pump the haze
	float pivotHeight = TheTacticalView ? TheTacticalView->getTerrainHeightAtPivot() : 0.0f;
	if (!m_atmRefValid || fabsf(pivotHeight - m_atmRefHeight) > 400.0f)
		m_atmRefHeight = pivotHeight;
	else
		m_atmRefHeight += (pivotHeight - m_atmRefHeight) * 0.08f;
	m_atmRefValid = true;
	const float camAbove = camPos.Z - m_atmRefHeight;

	// world up in view space (third row of the camera -> world rotation)
	const Vector3 upView(cam[2][0], cam[2][1], cam[2][2]);

	// start distance: where the bottom-centre view ray meets the reference height
	const Vector3 bottomRay(0.5f * recon.X + recon.Y, recon.Z + recon.W, -1.0f);	// per unit of view depth
	const float drop = Vector3::Dot_Product(upView, bottomRay);
	float start = 0.3f * zfar;
	if (drop < -1e-3f && camAbove > 1.0f)
		start = (camAbove / -drop) * bottomRay.Length();
	start *= ATM_START_SCALE;

	// sun: GlobalData lightPos is the light's travel direction, so the direction to the sun is -lightPos
	const Int tod = (Int)TheGlobalData->m_timeOfDay;
	const GlobalData::TerrainLighting &sunLight = TheGlobalData->m_terrainLighting[tod][0];
	Vector3 toSun(-sunLight.lightPos.x, -sunLight.lightPos.y, -sunLight.lightPos.z);
	if (toSun.Length2() < 1e-6f)
		toSun.Set(0.0f, 0.0f, 1.0f);
	toSun.Normalize();
	const Vector3 sunView(
		cam[0][0] * toSun.X + cam[1][0] * toSun.Y + cam[2][0] * toSun.Z,
		cam[0][1] * toSun.X + cam[1][1] * toSun.Y + cam[2][1] * toSun.Z,
		cam[0][2] * toSun.X + cam[1][2] * toSun.Y + cam[2][2] * toSun.Z);

	// sky colour from the time of day: ambient + some sun, pulled toward a pale sky blue at the same luminance
	const Vector3 amb(sunLight.ambient.red, sunLight.ambient.green, sunLight.ambient.blue);
	const Vector3 dif(sunLight.diffuse.red, sunLight.diffuse.green, sunLight.diffuse.blue);
	Vector3 sky = amb * 0.85f + dif * 0.40f;
	float lum = 0.30f * sky.X + 0.59f * sky.Y + 0.11f * sky.Z;
	lum = WWMath::Clamp(lum, 0.06f, 0.72f);
	const Vector3 paleBlue(0.93f, 0.98f, 1.07f);
	Vector3 skyNorm = sky;
	{
		const float l0 = 0.30f * sky.X + 0.59f * sky.Y + 0.11f * sky.Z;
		skyNorm = (l0 > 1e-4f) ? sky * (lum / l0) : Vector3(lum, lum, lum);
	}
	Vector3 haze = skyNorm * 0.4f + paleBlue * (lum * 0.6f);
	// warm forward-scatter colour: the sun colour, warmed, at the haze luminance
	Vector3 sunTint(dif.X * 1.0f, dif.Y * 0.84f, dif.Z * 0.62f);
	{
		const float ls = 0.30f * sunTint.X + 0.59f * sunTint.Y + 0.11f * sunTint.Z;
		sunTint = (ls > 1e-4f) ? sunTint * (lum * 1.1f / ls) : Vector3(0.0f, 0.0f, 0.0f);
	}
	W3DTimeOfDay::shapeHaze(haze, sunTint);	// GeneralsX @feature dhaap 08/12/2026 ModernTimeOfDay: dusk / moonlit air (same as ModernSky)

	// D3D map fog (scene fog; GeneralsX maps normally have it off): no double fog, colour blended toward it
	float fogOn = 0.0f, fogStart = 0.0f, fogInvRange = 0.0f;
	if (DX8Wrapper::Get_Fog_Enable())
	{
		const D3DCOLOR fc = DX8Wrapper::Get_Fog_Color();
		const Vector3 fogColor(((fc >> 16) & 0xFF) / 255.0f, ((fc >> 8) & 0xFF) / 255.0f, (fc & 0xFF) / 255.0f);
		haze = haze * 0.5f + fogColor * 0.5f;
		sunTint = sunTint * 0.5f;
		// GeneralsX @bugfix dhaap 30/11/2026 the post AO composite just invalidated the render state cache
		fogStart = std::bit_cast<float>(getSceneRenderState(pDev, D3DRS_FOGSTART));
		const float fogEnd = std::bit_cast<float>(getSceneRenderState(pDev, D3DRS_FOGEND));
		fogInvRange = 1.0f / WWMath::Max(fogEnd - fogStart, 1.0f);
		fogOn = 1.0f;
	}

	const float c0[4] = { recon.X, recon.Y, recon.Z, recon.W };
	const float c1[4] = { zfar, camAbove, 1.0f / ATM_SCALE_HEIGHT, doHaze ? ATM_EXTINCTION * ColourTune::get().hazeDensity : 0.0f };
	const float c2[4] = { upView.X, upView.Y, upView.Z, start };
	const float c3[4] = { sunView.X, sunView.Y, sunView.Z, ATM_HG_G };
	const float c4[4] = { haze.X * (1.0f - ATM_SUN_WEIGHT), haze.Y * (1.0f - ATM_SUN_WEIGHT), haze.Z * (1.0f - ATM_SUN_WEIGHT), ColourTune::get().hazeMax };
	const float c5[4] = { sunTint.X, sunTint.Y, sunTint.Z, ATM_SUN_WEIGHT };
	const float c6[4] = { fogOn, fogStart, fogInvRange, 1.0f / ATM_START_RAMP };
	const float c7[4] = { ATM_HEIGHT_MIN, ATM_HEIGHT_MAX, getAtmosphereDebugMode() > 0 ? 1.0f : 0.0f, 0.0f };
	// GeneralsX @feature dhaap 08/12/2026 ModernHeightFog constants (c8-c9): pale sky / ambient tint, a little sun lobe
	float c8[4] = { 0.0f, 0.04f, 0.0f, 0.0f };
	float c9[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
	if (doFog)
	{
		updateFogReference();
		const Vector3 fogTint = haze * 0.7f + Vector3(lum, lum, lum * 1.04f) * 0.38f;
		c8[0] = camPos.Z - m_fogRefZ;
		c8[1] = 1.0f / m_fogScaleH;
		c8[2] = HFOG_DENSITY_SCALE * ColourTune::get().fogDensity / m_fogScaleH;
		c8[3] = WWMath::Min(HFOG_MAX, ColourTune::get().fogMax);
		c9[0] = fogTint.X * (1.0f - HFOG_SUN_WEIGHT);
		c9[1] = fogTint.Y * (1.0f - HFOG_SUN_WEIGHT);
		c9[2] = fogTint.Z * (1.0f - HFOG_SUN_WEIGHT);
		c9[3] = HFOG_SUN_WEIGHT;
		static bool s_fogLogged = false;
		if (!s_fogLogged)
		{
			s_fogLogged = true;
			fprintf(stderr, "[POST_PROCESS] ModernHeightFog active (ref z %.1f, scale height %.1f, cam above ref %.0f, haze %d)\n",
				m_fogRefZ, m_fogScaleH, c8[0], (int)doHaze);
		}
	}

	static bool s_logged = false;
	if (!s_logged)
	{
		s_logged = true;
		fprintf(stderr, "[POST_PROCESS] ModernAtmosphere active (zfar %.0f, cam above ref %.0f, start %.0f, haze %.2f %.2f %.2f, sun %.2f %.2f %.2f, fog %d)\n",
			zfar, camAbove, start, haze.X, haze.Y, haze.Z, sunTint.X, sunTint.Y, sunTint.Z, (int)fogOn);
	}

	DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_ADDRESSU, D3DTADDRESS_CLAMP);
	DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_ADDRESSV, D3DTADDRESS_CLAMP);
	DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_MINFILTER, D3DTEXF_POINT);
	DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_MAGFILTER, D3DTEXF_POINT);
	DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_MIPFILTER, D3DTEXF_NONE);

	if (inScene)
	{
		const Vector4 air[9] = {
			Vector4(camAbove, c1[2], c1[3], start), Vector4(upView.X, upView.Y, upView.Z, c6[3]), Vector4(c3[0], c3[1], c3[2], c3[3]),
			Vector4(c4[0], c4[1], c4[2], c4[3]), Vector4(c5[0], c5[1], c5[2], c5[3]), Vector4(c7[0], c7[1], fogStart, fogInvRange),
			Vector4(c8[0], c8[1], c8[2], c8[3]), Vector4(c9[0], c9[1], c9[2], c9[3]), Vector4(1.0f, fogOn, 0.0f, 0.0f) };
		SoftParticlesClass::Set_Air(air);
	}
	pDev->SetRenderTarget(target, depth);
	D3DVIEWPORT8 vp = {0, 0, (DWORD)m_sceneWidth, (DWORD)m_sceneHeight, 0.0f, 1.0f};
	pDev->SetViewport(&vp);
	pDev->SetTexture(0, SceneDepthClass::Peek_Texture());
	pDev->SetTexture(1, nullptr);
	pDev->SetPixelShaderConstant(0, c0, 1);
	pDev->SetPixelShaderConstant(1, c1, 1);
	pDev->SetPixelShaderConstant(2, c2, 1);
	pDev->SetPixelShaderConstant(3, c3, 1);
	pDev->SetPixelShaderConstant(4, c4, 1);
	pDev->SetPixelShaderConstant(5, c5, 1);
	pDev->SetPixelShaderConstant(6, c6, 1);
	pDev->SetPixelShaderConstant(7, c7, 1);
	if (doFog)
	{
		pDev->SetPixelShaderConstant(8, c8, 1);
		pDev->SetPixelShaderConstant(9, c9, 1);
	}
	// scene * (1 - haze) + inscatter * haze
	DX8Wrapper::Set_DX8_Render_State(D3DRS_SRCBLEND, D3DBLEND_ONE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_DESTBLEND, D3DBLEND_SRCALPHA);
	bindShroud(1);
	drawFullscreenSM3(ps, m_sceneWidth, m_sceneHeight, true);
	unbindShroud(1);

	pDev->SetTexture(0, nullptr);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_ALPHABLENDENABLE, FALSE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_COLORWRITEENABLE, 0xF);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_SRCBLEND, D3DBLEND_ONE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_DESTBLEND, D3DBLEND_ZERO);
	return true;
}

// GeneralsX @bugfix dhaap 26/12/2026 the haze goes over the opaque world, water and translucent meshes, before the particles: drawn
// over the finished picture it cut hard-edged holes into smoke in front of far buildings. Only with soft particles, whose
// shaders add the haze of each particle's own distance (ParticleAir.hlsli); otherwise the pass stays in endSceneAndApply.
void W3DPostProcess::renderAtmosphereInScene()
{
	static const bool s_late = getenv("GX_ATM_LATE") != nullptr;	// dev: the look before the fix
	if (s_late || !m_isSceneActive || m_airInScene || !TheGlobalData || !TheGlobalData->isModernSoftParticles() || getAtmosphereDebugMode() > 0 ||
		(!TheGlobalData->isModernAtmosphere() && !TheGlobalData->isModernHeightFog()) || ShaderClass::Is_Backface_Culling_Inverted())
		return;
	if (TheGlobalData->isModernAO() && !m_aoAppliedInScene)
		return;	// the post AO would darken the haze
	LPDIRECT3DDEVICE8 pDev = DX8Wrapper::_Get_D3D_Device8();
	IDirect3DSurface8 *target = nullptr;
	if (FAILED(pDev->GetRenderTarget(&target)) || !target)
		return;
	D3DSURFACE_DESC desc;
	if (FAILED(target->GetDesc(&desc)) || (int)desc.Width != m_sceneWidth || (int)desc.Height != m_sceneHeight)
	{
		target->Release();
		return;
	}
	GXBridge::Set_SRGB_Mask(0);
	IDirect3DSurface8 *depth = nullptr;
	if (FAILED(pDev->GetDepthStencilSurface(&depth)))
		depth = nullptr;
	D3DVIEWPORT8 savedVp;
	pDev->GetViewport(&savedVp);
	static const D3DRENDERSTATETYPE s_states[] = {
		D3DRS_ZENABLE, D3DRS_ZWRITEENABLE, D3DRS_LIGHTING, D3DRS_ALPHABLENDENABLE, D3DRS_ALPHATESTENABLE, D3DRS_CULLMODE,
		D3DRS_FOGENABLE, D3DRS_STENCILENABLE, D3DRS_COLORWRITEENABLE, D3DRS_SRCBLEND, D3DRS_DESTBLEND };
	const int numStates = (int)(sizeof(s_states) / sizeof(s_states[0]));
	DWORD saved[sizeof(s_states) / sizeof(s_states[0])];
	for (int i = 0; i < numStates; ++i)
	{
		saved[i] = 0;
		pDev->GetRenderState(s_states[i], &saved[i]);
	}
	m_airInScene = applyAtmosphere(target, depth, true);
	pDev->SetRenderTarget(target, depth);
	pDev->SetViewport(&savedVp);
	for (int i = 0; i < numStates; ++i)
		pDev->SetRenderState(s_states[i], saved[i]);
	target->Release();
	if (depth) depth->Release();
	DX8Wrapper::Invalidate_Cached_Render_States();
	reseedSceneGlobalRenderStates(pDev);
}

// GeneralsX @feature dhaap 28/12/2026 ModernParticleCannon: the particle cannon passes (W3DParticleCannonFX.cpp) draw into the scene target
// GeneralsX @feature dhaap 29/12/2026 ModernEffekseer: only called while a soft effect plays (one full-screen pass into R32F)
IDirect3DTexture8 *W3DPostProcess::effekseerDepth(float a, float b)
{
	if (!m_isSceneActive || !m_vsFullscreenSM3 || !m_psEffekseerDepth || !SceneDepthClass::Is_Valid()
		|| SceneDepthClass::Get_Width() != m_sceneWidth || SceneDepthClass::Get_Height() != m_sceneHeight)
		return nullptr;
	LPDIRECT3DDEVICE8 pDev = DX8Wrapper::_Get_D3D_Device8();
	if (m_efkDepthTexture == nullptr
		&& FAILED(pDev->CreateTexture(m_sceneWidth, m_sceneHeight, 1, D3DUSAGE_RENDERTARGET, (D3DFORMAT)114 /* R32F */, D3DPOOL_DEFAULT, &m_efkDepthTexture)))
	{
		m_efkDepthTexture = nullptr;
		return nullptr;
	}
	IDirect3DSurface8 *target = nullptr, *depth = nullptr, *out = nullptr;
	if (FAILED(pDev->GetRenderTarget(&target)) || !target)
		return nullptr;
	if (FAILED(pDev->GetDepthStencilSurface(&depth)))
		depth = nullptr;
	D3DVIEWPORT8 savedVp;
	pDev->GetViewport(&savedVp);
	bool done = false;
	if (SUCCEEDED(m_efkDepthTexture->GetSurfaceLevel(0, &out)) && SUCCEEDED(pDev->SetRenderTarget(out, nullptr)))
	{
		static const D3DRENDERSTATETYPE s_states[] = {
			D3DRS_ZENABLE, D3DRS_ZWRITEENABLE, D3DRS_LIGHTING, D3DRS_ALPHABLENDENABLE, D3DRS_ALPHATESTENABLE, D3DRS_CULLMODE,
			D3DRS_FOGENABLE, D3DRS_STENCILENABLE, D3DRS_COLORWRITEENABLE };
		static const DWORD s_wanted[] = { FALSE, FALSE, FALSE, FALSE, FALSE, D3DCULL_NONE, FALSE, FALSE, 0xF };
		const int numStates = (int)(sizeof(s_states) / sizeof(s_states[0]));
		DWORD saved[sizeof(s_states) / sizeof(s_states[0])];
		for (int i = 0; i < numStates; ++i)
		{
			saved[i] = 0;
			pDev->GetRenderState(s_states[i], &saved[i]);
			pDev->SetRenderState(s_states[i], s_wanted[i]);
		}
		GXBridge::Set_SRGB_Mask(0);
		pDev->SetTexture(0, SceneDepthClass::Peek_Texture());
		pDev->SetTextureStageState(0, D3DTSS_MINFILTER, D3DTEXF_POINT);
		pDev->SetTextureStageState(0, D3DTSS_MAGFILTER, D3DTEXF_POINT);
		pDev->SetTextureStageState(0, D3DTSS_MIPFILTER, D3DTEXF_NONE);
		pDev->SetTextureStageState(0, D3DTSS_ADDRESSU, D3DTADDRESS_CLAMP);
		pDev->SetTextureStageState(0, D3DTSS_ADDRESSV, D3DTADDRESS_CLAMP);
		const float proj[4] = { SceneDepthClass::Get_Far(), a, b, 0.0f };
		pDev->SetPixelShaderConstant(0, proj, 1);
		drawCannonQuad(m_psEffekseerDepth, -1.0f, -1.0f, 1.0f, 1.0f, 0xF);
		pDev->SetPixelShader(0);
		pDev->SetVertexShader(0);
		pDev->SetTexture(0, nullptr);
		pDev->SetRenderTarget(target, depth);
		for (int i = 0; i < numStates; ++i)
			pDev->SetRenderState(s_states[i], saved[i]);
		done = true;
	}
	if (out) out->Release();
	pDev->SetViewport(&savedVp);
	target->Release();
	if (depth) depth->Release();
	DX8Wrapper::Invalidate_Cached_Render_States();
	reseedSceneGlobalRenderStates(pDev);
	return done ? m_efkDepthTexture : nullptr;
}

void W3DPostProcess::renderParticleCannonInScene(bool beams)
{
	if (!m_isSceneActive || ShaderClass::Is_Backface_Culling_Inverted() || !wantParticleCannon(beams))
		return;
	LPDIRECT3DDEVICE8 pDev = DX8Wrapper::_Get_D3D_Device8();
	IDirect3DSurface8 *target = nullptr;
	if (FAILED(pDev->GetRenderTarget(&target)) || !target)
		return;
	D3DSURFACE_DESC desc;
	if (FAILED(target->GetDesc(&desc)) || (int)desc.Width != m_sceneWidth || (int)desc.Height != m_sceneHeight)
	{
		target->Release();
		return;
	}
	GXBridge::Set_SRGB_Mask(0);
	IDirect3DSurface8 *depth = nullptr;
	if (FAILED(pDev->GetDepthStencilSurface(&depth)))
		depth = nullptr;
	D3DVIEWPORT8 savedVp;
	pDev->GetViewport(&savedVp);
	static const D3DRENDERSTATETYPE s_states[] = {
		D3DRS_ZENABLE, D3DRS_ZWRITEENABLE, D3DRS_LIGHTING, D3DRS_ALPHABLENDENABLE, D3DRS_ALPHATESTENABLE, D3DRS_CULLMODE,
		D3DRS_FOGENABLE, D3DRS_STENCILENABLE, D3DRS_COLORWRITEENABLE, D3DRS_SRCBLEND, D3DRS_DESTBLEND };
	const int numStates = (int)(sizeof(s_states) / sizeof(s_states[0]));
	DWORD saved[sizeof(s_states) / sizeof(s_states[0])];
	for (int i = 0; i < numStates; ++i)
	{
		saved[i] = 0;
		pDev->GetRenderState(s_states[i], &saved[i]);
	}
	// the targets stay bound (no new render pass); full viewport, as the camera depth is read by the shaders
	D3DVIEWPORT8 full = savedVp;
	full.X = full.Y = 0;
	full.Width = m_sceneWidth;
	full.Height = m_sceneHeight;
	pDev->SetViewport(&full);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_ZENABLE, FALSE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_ZWRITEENABLE, FALSE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_LIGHTING, FALSE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_ALPHABLENDENABLE, TRUE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_ALPHATESTENABLE, FALSE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_CULLMODE, D3DCULL_NONE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_FOGENABLE, FALSE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_STENCILENABLE, FALSE);
	if (beams)
		drawParticleCannonBeams();
	else
		drawParticleCannonGround();
	pDev->SetPixelShader(0);
	pDev->SetVertexShader(0);
	pDev->SetViewport(&savedVp);
	for (int i = 0; i < numStates; ++i)
		pDev->SetRenderState(s_states[i], saved[i]);
	target->Release();
	if (depth) depth->Release();
	DX8Wrapper::Invalidate_Cached_Render_States();
	reseedSceneGlobalRenderStates(pDev);
}

// GeneralsX @feature dhaap 08/12/2026 ModernHeightFog: low-ground reference of the loaded map from its heightmap (computed
// once per map): 10th height percentile + 35% of the way to the median, so river beds, shores and lowlands sit in the fog
// layer and hills / plateaus rise above it. Scale height from the same spread (flat maps: a thin layer).
// GX_HFOG=offset,scaleHeight[,density,max] overrides (offset added to the reference, scale height > 0 replaces it).
void W3DPostProcess::updateFogReference()
{
	WorldHeightMap *map = TheTerrainRenderObject ? TheTerrainRenderObject->getMap() : nullptr;
	if (!map || !map->getDataPtr())
		return;
	const int w = map->getXExtent();
	const int h = map->getYExtent();
	if (map == m_fogRefMap && w == m_fogRefW && h == m_fogRefH)
		return;
	m_fogRefMap = map;
	m_fogRefW = w;
	m_fogRefH = h;
	// playable area only (the border is often a flat skirt)
	const int border = map->getBorderSizeInline();
	int hist[256] = {};
	int count = 0;
	for (int y = border; y < h - border; y += 2)
		for (int x = border; x < w - border; x += 2)
		{
			++hist[map->getHeight(x, y)];
			++count;
		}
	float p10 = 0.0f, p50 = 0.0f;
	if (count > 0)
	{
		int acc = 0;
		bool have10 = false;
		for (int i = 0; i < 256; ++i)
		{
			acc += hist[i];
			if (!have10 && acc >= count / 10) { p10 = (float)i; have10 = true; }
			if (acc >= count / 2) { p50 = (float)i; break; }
		}
	}
	p10 *= MAP_HEIGHT_SCALE;
	p50 *= MAP_HEIGHT_SCALE;
	m_fogRefZ = p10 + 0.15f * (p50 - p10);
	m_fogScaleH = WWMath::Clamp(HFOG_SCALE_MIN + 0.25f * (p50 - p10), HFOG_SCALE_MIN, HFOG_SCALE_MAX);
	if (const char *env = getenv("GX_HFOG"))
	{
		float off = 0.0f, sh = 0.0f;
		if (sscanf(env, "%f,%f,%f,%f", &off, &sh, &HFOG_DENSITY_SCALE, &HFOG_MAX) >= 1)
		{
			m_fogRefZ += off;
			if (sh > 0.0f)
				m_fogScaleH = sh;
		}
	}
	fprintf(stderr, "[POST_PROCESS] fog reference: p10 %.1f, p50 %.1f -> ref %.1f, scale height %.1f\n", p10, p50, m_fogRefZ, m_fogScaleH);
}

// GeneralsX @feature dhaap 08/12/2026 ModernSunShafts tuning (SunShaftsMaskPS / SunShaftsPS). The air layer uses the
// ModernHeightFog reference for the sky (computed here too when that option is off); elsewhere a slab above the surface.
static float SHAFT_SLAB = 90.0f;				// air slab above the visible surface (~ the height range of the casters)
static const float SHAFT_DENSITY = 0.0028f;		// per world unit at the bottom of the slab
static const float SHAFT_FULL_AIR = 0.15f;			// optical depth that counts as a full air amount
static const float SHAFT_STRENGTH = 0.03f;			// sunlit air -> added colour (x sun colour x phase)
static const float SHAFT_DARKEN = 0.45f;			// fully shadowed air -> darkening (alpha)
static const float SHAFT_MAX_ADD = 0.10f;			// cap of the added colour (never washes the frame)
static const float SHAFT_BLUR_PX = 44.0f;			// blur half length along the sun rays (full-res pixels)
static const float SHAFT_HG_G = 0.5f;

static float shaftSmoothStep(float a, float b, float x)
{
	const float t = WWMath::Clamp((x - a) / (b - a), 0.0f, 1.0f);
	return t * t * (3.0f - 2.0f * t);
}

// GeneralsX @feature dhaap 08/12/2026 ModernSunShafts: (1) half-res mask, SunShaftsMaskPS: sunlit / total scattering of the
// low air along each view ray through this frame's sun shadow map (light through the gaps between buildings, cliffs and
// trees, on or off screen); (2) full-res SunShaftsPS: tent blur along the screen direction of the sun rays + composite
// (ONE, SRCALPHA) onto target: sun colour x HG phase x sunlit scattering added, shadowed air slightly darkened.
// Faded at low (< 3 degrees) and high sun. Needs the sun shadow map (ModernSunShadows): without it nothing is drawn.
// GX_SHAFTS_DEBUG=1 shows the blurred mask (r sunlit, g total, b shadowed). GX_SHAFTS=strength,darken,density,blurPx,slab.
bool W3DPostProcess::applySunShafts(IDirect3DSurface8 *target)
{
	if (!target || !m_vsFullscreenSM3 || !m_psSunShaftsMask || !m_psSunShafts || m_shaftTargetFailed || !TheGlobalData)
		return false;
	if (!SceneDepthClass::Is_Valid() || SceneDepthClass::Get_Width() != m_sceneWidth || SceneDepthClass::Get_Height() != m_sceneHeight)
		return false;
	if (!SunShadowMapClass::Is_Frame_Map())
		return false;

	static float s_strength = SHAFT_STRENGTH, s_darken = SHAFT_DARKEN, s_density = SHAFT_DENSITY, s_blur = SHAFT_BLUR_PX;
	// GeneralsX @feature dhaap 11/12/2026 ModernCloudGaps: under a broken deck most air is cloud-shaded, so the lit columns
	// under the gaps get more scatter and the shaded air less darkening (the deck already dims the ground)
	static float s_gapGain = 1.3f, s_gapDarken = 0.35f;	// play test 2026-12-11: was 1.6 / 0.55 (too dark)
	static int s_debug = -1;
	if (s_debug < 0)
	{
		const char *dbg = getenv("GX_SHAFTS_DEBUG");
		s_debug = dbg ? atoi(dbg) : 0;
		if (const char *env = getenv("GX_SHAFTS"))
			sscanf(env, "%f,%f,%f,%f,%f", &s_strength, &s_darken, &s_density, &s_blur, &SHAFT_SLAB);
		if (const char *env = getenv("GX_SHAFTS_GAPS"))	// GeneralsX @feature dhaap 11/12/2026 ModernCloudGaps
			sscanf(env, "%f,%f", &s_gapGain, &s_gapDarken);
	}

	// sun: GlobalData lightPos is the light's travel direction (as applyAtmosphere)
	const Int tod = (Int)TheGlobalData->m_timeOfDay;
	const GlobalData::TerrainLighting &sunLight = TheGlobalData->m_terrainLighting[tod][0];
	Vector3 toSun(-sunLight.lightPos.x, -sunLight.lightPos.y, -sunLight.lightPos.z);
	if (toSun.Length2() < 1e-6f)
		return false;
	toSun.Normalize();
	const float elevFade = shaftSmoothStep(0.05f, 0.2f, toSun.Z) * (1.0f - 0.6f * shaftSmoothStep(0.65f, 0.95f, toSun.Z));
	if (elevFade <= 0.001f)
		return false;

	LPDIRECT3DDEVICE8 pDev = DX8Wrapper::_Get_D3D_Device8();
	const int halfW = (m_sceneWidth + 1) / 2;
	const int halfH = (m_sceneHeight + 1) / 2;
	if (!m_shaftSurface)
	{
		HRESULT hr = pDev->CreateTexture(halfW, halfH, 1, D3DUSAGE_RENDERTARGET, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &m_shaftTexture);
		if (SUCCEEDED(hr)) hr = m_shaftTexture->GetSurfaceLevel(0, &m_shaftSurface);
		if (FAILED(hr))
		{
			fprintf(stderr, "[POST_PROCESS] ModernSunShafts target unavailable (hr=0x%08x)\n", (unsigned)hr);
			if (m_shaftSurface) { m_shaftSurface->Release(); m_shaftSurface = nullptr; }
			if (m_shaftTexture) { m_shaftTexture->Release(); m_shaftTexture = nullptr; }
			m_shaftTargetFailed = true;
			return false;
		}
	}

	updateFogReference();
	const Vector4 &recon = SceneDepthClass::Get_Reconstruct();
	const float zfar = SceneDepthClass::Get_Far();
	const Matrix3D &cam = SceneDepthClass::Get_Camera_Transform();
	const Vector3 camPos = cam.Get_Translation();
	const Vector4 *rc = SunShadowMapClass::Get_Receiver_Consts();	// c2-c9: [0] params, [2..4] rows, [5] fade

	// ---- pass 1: half-res scattering mask ----
	const float m0[4] = { recon.X, recon.Y, recon.Z, recon.W };
	const float m1[4] = { zfar, camPos.Z - m_fogRefZ, 0.0f, SHAFT_SLAB };
	const float m2[4] = { cam[0][0], cam[0][1], cam[0][2], cam[0][3] };
	const float m3[4] = { cam[1][0], cam[1][1], cam[1][2], cam[1][3] };
	const float m4[4] = { cam[2][0], cam[2][1], cam[2][2], cam[2][3] };
	const float m5[4] = { rc[2].X, rc[2].Y, rc[2].Z, rc[2].W };
	const float m6[4] = { rc[3].X, rc[3].Y, rc[3].Z, rc[3].W };
	const float m7[4] = { rc[4].X, rc[4].Y, rc[4].Z, rc[4].W };
	const float m8[4] = { rc[5].X, 2.0f * rc[0].Y, s_density, 0.0f };
	const float gapAir = W3DCloudShadows::gapAirShade();	// GeneralsX @feature dhaap 11/12/2026 ModernCloudGaps (0 = off)
	const float m9[4] = { (float)halfW, (float)halfH, gapAir, 0.0f };

	for (int st = 0; st < 2; ++st)
	{
		DX8Wrapper::Set_DX8_Texture_Stage_State(st, D3DTSS_ADDRESSU, D3DTADDRESS_CLAMP);
		DX8Wrapper::Set_DX8_Texture_Stage_State(st, D3DTSS_ADDRESSV, D3DTADDRESS_CLAMP);
		DX8Wrapper::Set_DX8_Texture_Stage_State(st, D3DTSS_MINFILTER, D3DTEXF_POINT);
		DX8Wrapper::Set_DX8_Texture_Stage_State(st, D3DTSS_MAGFILTER, D3DTEXF_POINT);
		DX8Wrapper::Set_DX8_Texture_Stage_State(st, D3DTSS_MIPFILTER, D3DTEXF_NONE);
	}
	pDev->SetRenderTarget(m_shaftSurface, nullptr);
	D3DVIEWPORT8 vpHalf = {0, 0, (DWORD)halfW, (DWORD)halfH, 0.0f, 1.0f};
	pDev->SetViewport(&vpHalf);
	pDev->SetTexture(0, SceneDepthClass::Peek_Texture());
	pDev->SetTexture(1, SunShadowMapClass::Peek_Texture());
	pDev->SetPixelShaderConstant(0, m0, 1);
	pDev->SetPixelShaderConstant(1, m1, 1);
	pDev->SetPixelShaderConstant(2, m2, 1);
	pDev->SetPixelShaderConstant(3, m3, 1);
	pDev->SetPixelShaderConstant(4, m4, 1);
	pDev->SetPixelShaderConstant(5, m5, 1);
	pDev->SetPixelShaderConstant(6, m6, 1);
	pDev->SetPixelShaderConstant(7, m7, 1);
	pDev->SetPixelShaderConstant(8, m8, 1);
	pDev->SetPixelShaderConstant(9, m9, 1);
	SunShadowMapClass::Apply_Cloud_Shadow();	// GeneralsX @feature dhaap 08/12/2026 ModernCloudShadows: c60-62 + s8 (strength 0 = off)
	bindShroud(2);
	drawFullscreenSM3(m_psSunShaftsMask, halfW, halfH, false);
	unbindShroud(2);
	pDev->SetTexture(1, nullptr);

	// ---- pass 2: blur along the sun rays + composite ----
	const Vector3 sunView(
		cam[0][0] * toSun.X + cam[1][0] * toSun.Y + cam[2][0] * toSun.Z,
		cam[0][1] * toSun.X + cam[1][1] * toSun.Y + cam[2][1] * toSun.Z,
		cam[0][2] * toSun.X + cam[1][2] * toSun.Y + cam[2][2] * toSun.Z);
	// sun colour: the map's sun diffuse, warmed a little (dusk / night maps are dimmer by themselves)
	const Vector3 dif(sunLight.diffuse.red, sunLight.diffuse.green, sunLight.diffuse.blue);
	// GeneralsX @feature dhaap 08/12/2026 ModernTimeOfDay; 10/12/2026 ModernWeather: shafts fade out under the rain cloud deck
	const float clear = 1.0f - W3DWeather::overcast();
	const bool gapsOn = gapAir > 0.0f;
	const float k = s_strength * elevFade * W3DTimeOfDay::shaftScale() * clear * (gapsOn ? s_gapGain : 1.0f);
	const float c0[4] = { recon.X, recon.Y, recon.Z, recon.W };
	const float c1[4] = { sunView.X, sunView.Y, sunView.Z, SHAFT_HG_G };
	const float c2[4] = { dif.X * k, dif.Y * 0.93f * k, dif.Z * 0.80f * k, SHAFT_MAX_ADD };
	const float c3[4] = { s_darken * elevFade * clear * (gapsOn ? s_gapDarken : 1.0f), s_blur, (float)m_sceneWidth, (float)m_sceneHeight };
	const float c4[4] = { s_debug > 0 ? 1.0f : 0.0f, 1.0f / SHAFT_FULL_AIR, 0.0f, 0.0f };

	static bool s_logged = false;
	if (!s_logged)
	{
		s_logged = true;
		fprintf(stderr, "[POST_PROCESS] ModernSunShafts active (mask %dx%d, sun elev %.2f fade %.2f, ref z %.1f, cam above ref %.0f)\n",
			halfW, halfH, toSun.Z, elevFade, m_fogRefZ, camPos.Z - m_fogRefZ);
	}

	DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_MINFILTER, D3DTEXF_LINEAR);
	DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_MAGFILTER, D3DTEXF_LINEAR);
	pDev->SetRenderTarget(target, nullptr);
	D3DVIEWPORT8 vp = {0, 0, (DWORD)m_sceneWidth, (DWORD)m_sceneHeight, 0.0f, 1.0f};
	pDev->SetViewport(&vp);
	pDev->SetTexture(0, m_shaftTexture);
	pDev->SetPixelShaderConstant(0, c0, 1);
	pDev->SetPixelShaderConstant(1, c1, 1);
	pDev->SetPixelShaderConstant(2, c2, 1);
	pDev->SetPixelShaderConstant(3, c3, 1);
	pDev->SetPixelShaderConstant(4, c4, 1);
	if (s_debug > 0)
		drawFullscreenSM3(m_psSunShafts, m_sceneWidth, m_sceneHeight, false);
	else
	{
		DX8Wrapper::Set_DX8_Render_State(D3DRS_SRCBLEND, D3DBLEND_ONE);
		DX8Wrapper::Set_DX8_Render_State(D3DRS_DESTBLEND, D3DBLEND_SRCALPHA);
		drawFullscreenSM3(m_psSunShafts, m_sceneWidth, m_sceneHeight, true);
	}

	pDev->SetTexture(0, nullptr);
	DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_MINFILTER, D3DTEXF_POINT);
	DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_MAGFILTER, D3DTEXF_POINT);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_ALPHABLENDENABLE, FALSE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_COLORWRITEENABLE, 0xF);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_SRCBLEND, D3DBLEND_ONE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_DESTBLEND, D3DBLEND_ZERO);
	return true;
}

// GeneralsX @feature dhaap 08/12/2026 ModernHeatHaze ------------------------------------------------------------------
// Screen-space heat shimmer above fires / exhausts / explosions and a turbulent refraction band inside the shockwave
// fronts (sources: W3DHeatHaze). Pass 1 writes a half-res mask (HeatHazeMaskPS) from the sources projected with the
// depth prepass camera; pass 2 (HeatHazePS) copies the scene into m_hazeTexture with noise-driven UV offsets where the
// mask is non-zero (exact copy elsewhere). Runs after the whole scene and the fog, before exposure / grade (UI untouched,
// TAA history unaffected). Skipped (no cost) when no source is on screen.
// Tuning (read once): GX_HEATHAZE=ampScale,wavelengthPx,riseSpeed  GX_HEATHAZE_DEBUG=1 (mask view)
static const float HAZE_WAVELENGTH_PX = 13.0f;	// noise cell at 1080p
static const float HAZE_RISE = 2.4f;			// noise cells per second
static const float HAZE_EDGE_FADE = 0.04f;		// uv
static const float HAZE_DEPTH_GUARD = 0.04f;	// relative view depth
static const float HAZE_MAX_AMP_PX = 5.0f;		// per source (close zoom); mask range is 8 px (shimmer), 16 px (ring)
static const float HAZE_MAX_RING_PX = 15.0f;

void W3DPostProcess::releaseHeatHazeTargets()
{
	if (m_hazeMaskSurface) { m_hazeMaskSurface->Release(); m_hazeMaskSurface = nullptr; }
	if (m_hazeMaskTexture) { m_hazeMaskTexture->Release(); m_hazeMaskTexture = nullptr; }
	if (m_hazeSurface) { m_hazeSurface->Release(); m_hazeSurface = nullptr; }
	if (m_hazeTexture) { m_hazeTexture->Release(); m_hazeTexture = nullptr; }
	m_hazeFormat = D3DFMT_UNKNOWN;
	m_hazeTargetFailed = false;
}

IDirect3DTexture8 *W3DPostProcess::applyHeatHaze(IDirect3DTexture8 *src)
{
	if (!src || !m_vsFullscreenSM3 || !m_psHeatHazeMask || !m_psHeatHaze || m_hazeTargetFailed)
		return src;
	if (!SceneDepthClass::Is_Valid() || SceneDepthClass::Get_Width() != m_sceneWidth || SceneDepthClass::Get_Height() != m_sceneHeight)
		return src;
	const W3DHeatHaze::Haze *haze = nullptr;
	const W3DHeatHaze::Ring *rings = nullptr;
	const int numHaze = W3DHeatHaze::getHaze(haze);
	const int numRings = W3DHeatHaze::getRings(rings);

	static float s_ampScale = 1.0f, s_wavePx = HAZE_WAVELENGTH_PX, s_rise = HAZE_RISE;
	static int s_debug = -1;
	if (s_debug < 0)
	{
		const char *dbg = getenv("GX_HEATHAZE_DEBUG");
		s_debug = dbg ? atoi(dbg) : 0;
		if (const char *env = getenv("GX_HEATHAZE"))
			sscanf(env, "%f,%f,%f", &s_ampScale, &s_wavePx, &s_rise);
	}

	// ---- project the sources (Westwood view space looks down -Z; SceneDepthClass reconstruct inverted) ----
	const Vector4 &recon = SceneDepthClass::Get_Reconstruct();
	const float zfar = SceneDepthClass::Get_Far();
	const Matrix3D &cam = SceneDepthClass::Get_Camera_Transform();
	const Vector3 camPos = cam.Get_Translation();
	const float W = (float)m_sceneWidth, H = (float)m_sceneHeight;
	if (fabsf(recon.X) < 1e-6f || fabsf(recon.Z) < 1e-6f || zfar <= 1.0f)
		return src;
	auto project = [&](const Vector3 &w, float &px, float &py, float &depth) -> bool
	{
		const Vector3 d = w - camPos;
		const float vx = cam[0][0] * d.X + cam[1][0] * d.Y + cam[2][0] * d.Z;
		const float vy = cam[0][1] * d.X + cam[1][1] * d.Y + cam[2][1] * d.Z;
		const float vz = cam[0][2] * d.X + cam[1][2] * d.Y + cam[2][2] * d.Z;
		depth = -vz;
		if (depth < 2.0f)
			return false;
		px = ((vx / depth - recon.Y) / recon.X) * W;
		py = ((vy / depth - recon.W) / recon.Z) * H;
		return true;
	};
	const float ppuK = W / fabsf(recon.X);	// pixels per world unit = ppuK / depth

	float hc[32][4];
	memset(hc, 0, sizeof(hc));
	int live = 0;
	for (int i = 0; i < numHaze; ++i)
	{
		const W3DHeatHaze::Haze &h = haze[i];
		float bx, by, bd, tx, ty, td;
		if (!project(h.base, bx, by, bd) || !project(h.base + Vector3(0.0f, 0.0f, h.height), tx, ty, td))
			continue;
		const float ppu = ppuK / bd;
		const float width = h.radius * ppu;
		const float amp = WWMath::Min(h.amp * ppu * s_ampScale, HAZE_MAX_AMP_PX);
		if (width < 1.0f || amp < 0.05f)
			continue;
		if (bx < -3.0f * width || bx > W + 3.0f * width || by < -4.0f * width || by > H + 6.0f * width)
			continue;
		float ux = tx - bx, uy = ty - by;
		const float ul = sqrtf(ux * ux + uy * uy);
		if (ul < width)
		{
			// looking straight down the column: keep a short upward axis so the profile stays a soft disc
			if (ul > 1e-3f) { ux *= width / ul; uy *= width / ul; }
			else { ux = 0.0f; uy = -width; }
		}
		float *a = hc[2 * live];
		float *b = hc[2 * live + 1];
		a[0] = bx; a[1] = by; a[2] = ux; a[3] = uy;
		b[0] = width; b[1] = amp; b[2] = bd / zfar; b[3] = zfar / WWMath::Max(1.5f * h.radius, 1.0f);
		++live;
	}
	float rc[8][4];
	memset(rc, 0, sizeof(rc));
	int liveRings = 0;
	for (int i = 0; i < numRings; ++i)
	{
		const W3DHeatHaze::Ring &r = rings[i];
		float cx, cy, cd;
		if (!project(r.centre, cx, cy, cd))
			continue;
		const float ppu = ppuK / cd;
		const float amp = WWMath::Min(r.amp * ppu * s_ampScale, HAZE_MAX_RING_PX);
		const float width = WWMath::Max(r.width * ppu, 2.0f);
		if (amp < 0.1f)
			continue;
		float *a = rc[2 * liveRings];
		float *b = rc[2 * liveRings + 1];
		a[0] = cx; a[1] = cy; a[2] = r.radius * ppu; a[3] = 1.0f / width;
		b[0] = amp; b[1] = cd / zfar; b[2] = zfar / WWMath::Max(2.0f * r.radius, 1.0f);	// whole ring passes, only things far in front stay sharp b[3] = 0.0f;
		++liveRings;
	}
	if (live == 0 && liveRings == 0 && s_debug <= 0)
		return src;

	// ---- targets ----
	LPDIRECT3DDEVICE8 pDev = DX8Wrapper::_Get_D3D_Device8();
	D3DSURFACE_DESC srcDesc;
	if (FAILED(src->GetLevelDesc(0, &srcDesc)))
		return src;
	const int halfW = (m_sceneWidth + 1) / 2;
	const int halfH = (m_sceneHeight + 1) / 2;
	if (m_hazeSurface && m_hazeFormat != srcDesc.Format)
	{
		m_hazeSurface->Release(); m_hazeSurface = nullptr;
		m_hazeTexture->Release(); m_hazeTexture = nullptr;
	}
	if (!m_hazeMaskSurface || !m_hazeSurface)
	{
		HRESULT hr = S_OK;
		if (!m_hazeMaskSurface)
		{
			hr = pDev->CreateTexture(halfW, halfH, 1, D3DUSAGE_RENDERTARGET, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &m_hazeMaskTexture);
			if (SUCCEEDED(hr)) hr = m_hazeMaskTexture->GetSurfaceLevel(0, &m_hazeMaskSurface);
		}
		if (SUCCEEDED(hr) && !m_hazeSurface)
		{
			hr = pDev->CreateTexture(m_sceneWidth, m_sceneHeight, 1, D3DUSAGE_RENDERTARGET, srcDesc.Format, D3DPOOL_DEFAULT, &m_hazeTexture);
			if (SUCCEEDED(hr)) hr = m_hazeTexture->GetSurfaceLevel(0, &m_hazeSurface);
			m_hazeFormat = srcDesc.Format;
		}
		if (FAILED(hr))
		{
			fprintf(stderr, "[POST_PROCESS] ModernHeatHaze targets unavailable (hr=0x%08x)\n", (unsigned)hr);
			releaseHeatHazeTargets();
			m_hazeTargetFailed = true;
			return src;
		}
	}

	static bool s_logged = false;
	if (!s_logged)
	{
		s_logged = true;
		fprintf(stderr, "[POST_PROCESS] ModernHeatHaze active (mask %dx%d, format %d, haze %d, rings %d)\n",
			halfW, halfH, (int)srcDesc.Format, live, liveRings);
	}

	// ---- pass 1: half-res mask ----
	for (int st = 0; st < 3; ++st)
	{
		DX8Wrapper::Set_DX8_Texture_Stage_State(st, D3DTSS_ADDRESSU, D3DTADDRESS_CLAMP);
		DX8Wrapper::Set_DX8_Texture_Stage_State(st, D3DTSS_ADDRESSV, D3DTADDRESS_CLAMP);
		DX8Wrapper::Set_DX8_Texture_Stage_State(st, D3DTSS_MIPFILTER, D3DTEXF_NONE);
		const DWORD filter = (st == 1) ? D3DTEXF_LINEAR : D3DTEXF_POINT;	// s1 mask linear, depth point (s0 is set per pass)
		DX8Wrapper::Set_DX8_Texture_Stage_State(st, D3DTSS_MINFILTER, filter);
		DX8Wrapper::Set_DX8_Texture_Stage_State(st, D3DTSS_MAGFILTER, filter);
	}
	DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_MINFILTER, D3DTEXF_POINT);	// depth in pass 1
	DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_MAGFILTER, D3DTEXF_POINT);
	pDev->SetRenderTarget(m_hazeMaskSurface, nullptr);
	D3DVIEWPORT8 vpHalf = {0, 0, (DWORD)halfW, (DWORD)halfH, 0.0f, 1.0f};
	pDev->SetViewport(&vpHalf);
	pDev->SetTexture(0, SceneDepthClass::Peek_Texture());
	const float m0[4] = { W, H, (float)live, (float)liveRings };
	pDev->SetPixelShaderConstant(0, m0, 1);
	pDev->SetPixelShaderConstant(1, &hc[0][0], 32);
	pDev->SetPixelShaderConstant(33, &rc[0][0], 8);
	drawFullscreenSM3(m_psHeatHazeMask, halfW, halfH, false);
	pDev->SetTexture(0, nullptr);

	// ---- pass 2: offset copy of the scene ----
	const float resScale = H / 1080.0f;
	const float c0[4] = { 1.0f / W, 1.0f / H, W, H };
	const float c1[4] = { W3DHeatHaze::getTime(), 1.0f / WWMath::Max(s_wavePx * resScale, 1.0f), s_rise, HAZE_EDGE_FADE };
	const float c2[4] = { HAZE_DEPTH_GUARD, s_debug > 0 ? 1.0f : 0.0f, 0.0f, 0.0f };
	DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_MINFILTER, D3DTEXF_LINEAR);
	DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_MAGFILTER, D3DTEXF_LINEAR);
	pDev->SetRenderTarget(m_hazeSurface, nullptr);
	D3DVIEWPORT8 vp = {0, 0, (DWORD)m_sceneWidth, (DWORD)m_sceneHeight, 0.0f, 1.0f};
	pDev->SetViewport(&vp);
	pDev->SetTexture(0, src);
	pDev->SetTexture(1, m_hazeMaskTexture);
	pDev->SetTexture(2, SceneDepthClass::Peek_Texture());
	pDev->SetPixelShaderConstant(0, c0, 1);
	pDev->SetPixelShaderConstant(1, c1, 1);
	pDev->SetPixelShaderConstant(2, c2, 1);
	drawFullscreenSM3(m_psHeatHaze, m_sceneWidth, m_sceneHeight, false);
	for (int st = 0; st < 3; ++st)
		pDev->SetTexture(st, nullptr);
	DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_MINFILTER, D3DTEXF_POINT);
	DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_MAGFILTER, D3DTEXF_POINT);
	return m_hazeTexture;
}

// GeneralsX @feature dhaap 08/12/2026 ModernReadability ---------------------------------------------------------------
// One full-res pass (ReadabilityPS) from the graded image into m_readTexture: contrast-adaptive sharpening after TAA and a
// subtle contour on unit silhouettes from the G-buffer unit flag (class + 4). Tuning lives in the shader (hot reloadable).
// Without a valid G-buffer this frame only the sharpening runs.
void W3DPostProcess::releaseReadabilityTargets()
{
	if (m_readSurface) { m_readSurface->Release(); m_readSurface = nullptr; }
	if (m_readTexture) { m_readTexture->Release(); m_readTexture = nullptr; }
	m_readFormat = D3DFMT_UNKNOWN;
	m_readTargetFailed = false;
}

// GeneralsX @feature dhaap 09/12/2026 ModernReadability rim variant selector
static int s_rimVariant = -1;	// -1 = not read yet

int W3DPostProcess_GetRimVariant()
{
	if (s_rimVariant < 0)
	{
		const char *env = getenv("GX_RIM");
		s_rimVariant = env ? atoi(env) : 3;	// GeneralsX @tweak dhaap 09/12/2026 default variant 3 (user pick)
		if (s_rimVariant < 0 || s_rimVariant > 6)
			s_rimVariant = 3;
	}
	return s_rimVariant;
}

void W3DPostProcess_SetRimVariant(int variant)
{
	s_rimVariant = (variant >= 0 && variant <= 6) ? variant : 3;
}

IDirect3DTexture8 *W3DPostProcess::applyReadability(IDirect3DTexture8 *src)
{
	if (!src || !m_vsFullscreenSM3 || !m_psReadability || m_readTargetFailed)
		return src;
	LPDIRECT3DDEVICE8 pDev = DX8Wrapper::_Get_D3D_Device8();
	if (!pDev)
		return src;

	D3DSURFACE_DESC srcDesc;
	if (FAILED(src->GetLevelDesc(0, &srcDesc)))
		return src;
	if (m_readSurface && m_readFormat != srcDesc.Format)
		releaseReadabilityTargets();
	if (!m_readSurface)
	{
		HRESULT hr = pDev->CreateTexture(m_sceneWidth, m_sceneHeight, 1, D3DUSAGE_RENDERTARGET, srcDesc.Format, D3DPOOL_DEFAULT, &m_readTexture);
		if (SUCCEEDED(hr)) hr = m_readTexture->GetSurfaceLevel(0, &m_readSurface);
		if (FAILED(hr))
		{
			fprintf(stderr, "[POST_PROCESS] ModernReadability target unavailable (hr=0x%08x)\n", (unsigned)hr);
			releaseReadabilityTargets();
			m_readTargetFailed = true;
			return src;
		}
		m_readFormat = srcDesc.Format;
	}

	IDirect3DTexture8 *gbuf = getGBufferTexture();
	static bool s_logged = false;
	if (!s_logged)
	{
		s_logged = true;
		fprintf(stderr, "[POST_PROCESS] ModernReadability active (CAS on, unit contour %s)\n", gbuf ? "on" : "off: no G-buffer this frame");
	}

	const float c0[4] = { 1.0f / (float)m_sceneWidth, 1.0f / (float)m_sceneHeight, 1.0f, gbuf ? 1.0f : 0.0f };
	const float c1[4] = { (float)m_sceneHeight / 1080.0f, (float)W3DPostProcess_GetRimVariant(), 0.0f, 0.0f };	// y = rim variant

	DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_ADDRESSU, D3DTADDRESS_CLAMP);
	DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_ADDRESSV, D3DTADDRESS_CLAMP);
	DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_MINFILTER, D3DTEXF_POINT);
	DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_MAGFILTER, D3DTEXF_POINT);
	DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_MIPFILTER, D3DTEXF_NONE);
	DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_ADDRESSU, D3DTADDRESS_CLAMP);
	DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_ADDRESSV, D3DTADDRESS_CLAMP);
	DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_MINFILTER, D3DTEXF_LINEAR);
	DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_MAGFILTER, D3DTEXF_LINEAR);
	DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_MIPFILTER, D3DTEXF_NONE);

	pDev->SetRenderTarget(m_readSurface, nullptr);
	D3DVIEWPORT8 vp = {0, 0, (DWORD)m_sceneWidth, (DWORD)m_sceneHeight, 0.0f, 1.0f};
	pDev->SetViewport(&vp);
	pDev->SetTexture(0, src);
	pDev->SetTexture(1, gbuf);
	pDev->SetPixelShaderConstant(0, c0, 1);
	pDev->SetPixelShaderConstant(1, c1, 1);
	drawFullscreenSM3(m_psReadability, m_sceneWidth, m_sceneHeight, false);
	pDev->SetTexture(0, nullptr);
	pDev->SetTexture(1, nullptr);
	DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_MINFILTER, D3DTEXF_POINT);
	DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_MAGFILTER, D3DTEXF_POINT);
	return m_readTexture;
}

// GeneralsX @feature dhaap 30/11/2026 ModernBloom ----------------------------------------------------------------------
// The scene target is 8-bit (effects clip at 1), so the bloom is driven by an emissive mask instead of a plain
// luminance threshold: after the opaque world and the water, the scene alpha is cleared and only additive draws
// (explosions, muzzle flashes, tracers, laser/microwave beams) write it (ShaderClass::Set_Emissive_Capture; soft
// particles write their own brightness). The masked colour is boosted into HDR in an RGBA16F half-res bright pass,
// blurred by a 5-level dual-filter down/up chain and added in the SM3 colour grade before its soft shoulder.
// Tuning (read once): GX_BLOOM_BOOST, GX_BLOOM_THRESHOLD, GX_BLOOM_KNEE, GX_BLOOM_MASKGAIN, GX_BLOOM_INTENSITY,
// GX_BLOOM_SPREAD, GX_BLOOM_DEBUG=1 (bloom only) / 2 (emissive mask).
static float getEnvFloatOnce(const char *name, float defaultVal, float &cache, bool &read)
{
	if (!read)
	{
		read = true;
		const char *env = getenv(name);
		cache = (env && *env) ? (float)atof(env) : defaultVal;
	}
	return cache;
}

void W3DPostProcess::releaseModernBloomTargets()
{
	for (int i = 0; i < MB_LEVELS; ++i)
	{
		if (m_mbSurf[i]) { m_mbSurf[i]->Release(); m_mbSurf[i] = nullptr; }
		if (m_mbTex[i]) { m_mbTex[i]->Release(); m_mbTex[i] = nullptr; }
	}
	m_mbLevels = 0;
	m_mbFailed = false;
	m_mbValid = false;
	m_mbCaptured = false;
}

bool W3DPostProcess::ensureModernBloomTargets()
{
	if (m_mbLevels > 0)
		return true;
	if (m_mbFailed)
		return false;
	LPDIRECT3DDEVICE8 pDev = DX8Wrapper::_Get_D3D_Device8();
	// D3DFMT_A16B16G16R16F is a D3D9 format; the GeneralsX DXVK d3d8 path passes it through to d3d9.
	const D3DFORMAT fmt16f = (D3DFORMAT)113;
	D3DFORMAT fmt = fmt16f;
	int w = (m_sceneWidth + 1) / 2;
	int h = (m_sceneHeight + 1) / 2;
	int levels = 0;
	for (int i = 0; i < MB_LEVELS && w >= 4 && h >= 4; ++i)
	{
		HRESULT hr = pDev->CreateTexture(w, h, 1, D3DUSAGE_RENDERTARGET, fmt, D3DPOOL_DEFAULT, &m_mbTex[i]);
		if (FAILED(hr) && i == 0 && fmt == fmt16f)
		{
			fmt = D3DFMT_A8R8G8B8;
			hr = pDev->CreateTexture(w, h, 1, D3DUSAGE_RENDERTARGET, fmt, D3DPOOL_DEFAULT, &m_mbTex[i]);
		}
		if (FAILED(hr) || FAILED(m_mbTex[i]->GetSurfaceLevel(0, &m_mbSurf[i])))
		{
			if (m_mbTex[i]) { m_mbTex[i]->Release(); m_mbTex[i] = nullptr; }
			break;
		}
		m_mbW[i] = w;
		m_mbH[i] = h;
		++levels;
		w = (w + 1) / 2;
		h = (h + 1) / 2;
	}
	if (levels < 3)
	{
		releaseModernBloomTargets();
		m_mbFailed = true;
		fprintf(stderr, "[POST_PROCESS] ModernBloom targets unavailable; bloom disabled\n");
		return false;
	}
	m_mbLevels = levels;
	fprintf(stderr, "[POST_PROCESS] ModernBloom: %d levels from %dx%d (%s)\n", levels, m_mbW[0], m_mbH[0],
		fmt == fmt16f ? "RGBA16F" : "A8R8G8B8 fallback");
	return true;
}

void W3DPostProcess::beginBloomCapture()
{
	GXBridge::Set_SRGB_Mask(0);	// GeneralsX @feature dhaap 07/12/2026 ModernHDR: raw pass below
	if (!m_isSceneActive || m_mbCaptured || !TheGlobalData || !TheGlobalData->isModernBloom())
		return;
	if (!m_vsFullscreenSM3 || !m_psBloomClear || !m_psBloomPrefilter || !m_psBloomDown || !m_psBloomUp)
		return;
	if (ShaderClass::Is_Backface_Culling_Inverted() || !ensureModernBloomTargets())
		return;
	LPDIRECT3DDEVICE8 pDev = DX8Wrapper::_Get_D3D_Device8();
	IDirect3DSurface8 *sceneTarget = nullptr;
	if (FAILED(pDev->GetRenderTarget(&sceneTarget)) || !sceneTarget)
		return;
	D3DSURFACE_DESC desc;
	const bool sizeOk = SUCCEEDED(sceneTarget->GetDesc(&desc)) && (int)desc.Width == m_sceneWidth && (int)desc.Height == m_sceneHeight &&
		(desc.Format == D3DFMT_A8R8G8B8 || (m_sceneHDR && desc.Format == (D3DFORMAT)113));	// GeneralsX @feature dhaap 07/12/2026 ModernHDR
	if (!sizeOk)
	{
		sceneTarget->Release();
		return;
	}
	D3DVIEWPORT8 savedVp;
	pDev->GetViewport(&savedVp);
	static const D3DRENDERSTATETYPE s_states[] = {
		D3DRS_ZENABLE, D3DRS_ZWRITEENABLE, D3DRS_LIGHTING, D3DRS_ALPHABLENDENABLE, D3DRS_ALPHATESTENABLE, D3DRS_CULLMODE,
		D3DRS_FOGENABLE, D3DRS_STENCILENABLE, D3DRS_COLORWRITEENABLE };
	const int numStates = (int)(sizeof(s_states) / sizeof(s_states[0]));
	DWORD saved[sizeof(s_states) / sizeof(s_states[0])];
	for (int i = 0; i < numStates; ++i)
	{
		saved[i] = 0;
		pDev->GetRenderState(s_states[i], &saved[i]);
	}
	D3DVIEWPORT8 vp = {0, 0, (DWORD)m_sceneWidth, (DWORD)m_sceneHeight, 0.0f, 1.0f};
	pDev->SetViewport(&vp);
	drawFullscreenSM3(m_psBloomClear, m_sceneWidth, m_sceneHeight, false, D3DCOLORWRITEENABLE_ALPHA);
	pDev->SetViewport(&savedVp);
	for (int i = 0; i < numStates; ++i)
		pDev->SetRenderState(s_states[i], saved[i]);
	sceneTarget->Release();
	DX8Wrapper::Invalidate_Cached_Render_States();
	reseedSceneGlobalRenderStates(pDev);
	ShaderClass::Invalidate();
	ShaderClass::Set_Emissive_Capture(true);
	m_mbCaptured = true;
}

bool W3DPostProcess::renderModernBloom()
{
	if (m_mbLevels <= 0 || !m_sceneTexture)
		return false;
	LPDIRECT3DDEVICE8 pDev = DX8Wrapper::_Get_D3D_Device8();
	static float s_boost, s_thr, s_knee, s_mask;
	static bool r0, r1, r2, r3;
	const float boost = getEnvFloatOnce("GX_BLOOM_BOOST", 3.0f, s_boost, r0);
	const float thr = getEnvFloatOnce("GX_BLOOM_THRESHOLD", 1.0f, s_thr, r1);
	const float knee = getEnvFloatOnce("GX_BLOOM_KNEE", 0.5f, s_knee, r2);
	const float maskGain = getEnvFloatOnce("GX_BLOOM_MASKGAIN", 2.0f, s_mask, r3);
	// weight of each coarser level as it is added back: > 1 widens the halo (at RTS zoom an effect is only a few
	// dozen pixels, so the wide levels carry the glow past the sprite edges)
	static float s_spread;
	static bool r4;
	const float spread = getEnvFloatOnce("GX_BLOOM_SPREAD", 1.6f, s_spread, r4);

	DX8Wrapper::Set_DX8_Render_State(D3DRS_SRCBLEND, D3DBLEND_ONE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_DESTBLEND, D3DBLEND_ZERO);
	DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_ADDRESSU, D3DTADDRESS_CLAMP);
	DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_ADDRESSV, D3DTADDRESS_CLAMP);
	DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_MINFILTER, D3DTEXF_LINEAR);
	DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_MAGFILTER, D3DTEXF_LINEAR);
	DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_MIPFILTER, D3DTEXF_NONE);
	pDev->SetTexture(1, nullptr);

	// bright pass: full-res scene (rgb + emissive mask in alpha) -> level 0
	pDev->SetRenderTarget(m_mbSurf[0], nullptr);
	D3DVIEWPORT8 vp = {0, 0, (DWORD)m_mbW[0], (DWORD)m_mbH[0], 0.0f, 1.0f};
	pDev->SetViewport(&vp);
	pDev->SetTexture(0, m_sceneTexture);
	const float t0[4] = { 1.0f / (float)m_sceneWidth, 1.0f / (float)m_sceneHeight, 0.0f, 0.0f };
	const float c1[4] = { boost, thr, knee, maskGain };
	pDev->SetPixelShaderConstant(0, t0, 1);
	pDev->SetPixelShaderConstant(1, c1, 1);
	// GeneralsX @feature dhaap 07/12/2026 ModernHDR: bright pass on decoded linear values (mask + unmasked hot pixels), see BloomPrefilterHDRPS
	if (m_sceneHDR && m_psBloomPrefilterHDR)
	{
		const HDRTune &tune = getHDRTune();
		const float c1h[4] = { tune.bloomBoost, tune.bloomThreshold, knee, maskGain };
		const float c2[4] = { tune.hotThreshold, 1.0f / tune.hotRange, 0.0f, 0.0f };
		pDev->SetPixelShaderConstant(1, c1h, 1);
		pDev->SetPixelShaderConstant(2, c2, 1);
		drawFullscreenSM3(m_psBloomPrefilterHDR, m_mbW[0], m_mbH[0], false, 0xF);
	}
	else
		drawFullscreenSM3(m_psBloomPrefilter, m_mbW[0], m_mbH[0], false, 0xF);

	// downsample chain
	for (int i = 1; i < m_mbLevels; ++i)
	{
		pDev->SetRenderTarget(m_mbSurf[i], nullptr);
		D3DVIEWPORT8 vpi = {0, 0, (DWORD)m_mbW[i], (DWORD)m_mbH[i], 0.0f, 1.0f};
		pDev->SetViewport(&vpi);
		pDev->SetTexture(0, m_mbTex[i - 1]);
		const float t[4] = { 1.0f / (float)m_mbW[i - 1], 1.0f / (float)m_mbH[i - 1], 0.0f, 0.0f };
		pDev->SetPixelShaderConstant(0, t, 1);
		drawFullscreenSM3(m_psBloomDown, m_mbW[i], m_mbH[i], false, 0xF);
	}

	// upsample chain: level i += tent(level i + 1)
	DX8Wrapper::Set_DX8_Render_State(D3DRS_SRCBLEND, D3DBLEND_ONE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_DESTBLEND, D3DBLEND_ONE);
	for (int i = m_mbLevels - 2; i >= 0; --i)
	{
		pDev->SetRenderTarget(m_mbSurf[i], nullptr);
		D3DVIEWPORT8 vpi = {0, 0, (DWORD)m_mbW[i], (DWORD)m_mbH[i], 0.0f, 1.0f};
		pDev->SetViewport(&vpi);
		pDev->SetTexture(0, m_mbTex[i + 1]);
		const float t[4] = { 1.0f / (float)m_mbW[i + 1], 1.0f / (float)m_mbH[i + 1], 0.0f, 0.0f };
		const float up[4] = { spread, 0.0f, 0.0f, 0.0f };
		pDev->SetPixelShaderConstant(0, t, 1);
		pDev->SetPixelShaderConstant(1, up, 1);
		drawFullscreenSM3(m_psBloomUp, m_mbW[i], m_mbH[i], true, 0xF);
	}
	DX8Wrapper::Set_DX8_Render_State(D3DRS_ALPHABLENDENABLE, FALSE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_DESTBLEND, D3DBLEND_ZERO);
	pDev->SetTexture(0, nullptr);
	return true;
}

// GeneralsX @feature dhaap 07/12/2026 ModernHDR ----------------------------------------------------------------------------
// The scene renders into RGBA16F (MSAA like the 8-bit scene, resolved by CopyRects). The SM3 lighting shaders run their
// HDR_LINEAR variants (linear light, sRGB-decoded albedo via the D3D9 bridge) and store sRGB-encoded HDR values, so the
// fixed-function and gamma draws sharing the target (roads, decals, water, particles) keep their authored blending; the
// grade pass decodes to linear, adds the HDR bloom, applies the adapted exposure and the ACES fit, then encodes for the
// 8-bit back buffer.

bool W3DPostProcess::wantHDRScene() const
{
	static int s_disable = -10000;
	if (getEnvInt("GX_HDR_DISABLE", s_disable) != 0)
		return false;
	// GeneralsX @feature dhaap 24/12/2026 GraphicsMaster: the user's choice, whatever the view, so a switch never reallocates
	// the targets (the classic view has its own 8-bit set, selectSceneSet)
	return TheGlobalData && GraphicsMaster::userModern(TheGlobalData->m_modernHDR) && TheGlobalData->isPostProcessColorGrade() &&
		!m_hdrFailed && GXBridge::Is_Available() &&
		DX8Wrapper::Supports_SM3() && m_vsFullscreenSM3 && m_psColorGradeHDR;
}

void W3DPostProcess::releaseExposureTargets()
{
	if (m_expLumSurf) { m_expLumSurf->Release(); m_expLumSurf = nullptr; }
	if (m_expLumTex) { m_expLumTex->Release(); m_expLumTex = nullptr; }
	if (m_expRedSurf) { m_expRedSurf->Release(); m_expRedSurf = nullptr; }
	if (m_expRedTex) { m_expRedTex->Release(); m_expRedTex = nullptr; }
	for (int i = 0; i < 2; ++i)
	{
		if (m_expSurf[i]) { m_expSurf[i]->Release(); m_expSurf[i] = nullptr; }
		if (m_expTex[i]) { m_expTex[i]->Release(); m_expTex[i] = nullptr; }
	}
	m_expFailed = false;
	m_expSnap = true;
	m_expValid = false;
}

bool W3DPostProcess::ensureExposureTargets()
{
	if (m_expTex[0] && m_expTex[1] && m_expLumTex && m_expRedTex)
		return true;
	if (m_expFailed || !m_psExposureLum || !m_psExposureReduce || !m_psExposureAdapt)
		return false;
	LPDIRECT3DDEVICE8 pDev = DX8Wrapper::_Get_D3D_Device8();
	const D3DFORMAT fmt = (D3DFORMAT)113;
	HRESULT hr = pDev->CreateTexture(EXP_LUM_SIZE, EXP_LUM_SIZE, 1, D3DUSAGE_RENDERTARGET, fmt, D3DPOOL_DEFAULT, &m_expLumTex);
	if (SUCCEEDED(hr)) hr = m_expLumTex->GetSurfaceLevel(0, &m_expLumSurf);
	if (SUCCEEDED(hr)) hr = pDev->CreateTexture(EXP_RED_SIZE, EXP_RED_SIZE, 1, D3DUSAGE_RENDERTARGET, fmt, D3DPOOL_DEFAULT, &m_expRedTex);
	if (SUCCEEDED(hr)) hr = m_expRedTex->GetSurfaceLevel(0, &m_expRedSurf);
	for (int i = 0; i < 2 && SUCCEEDED(hr); ++i)
	{
		hr = pDev->CreateTexture(1, 1, 1, D3DUSAGE_RENDERTARGET, fmt, D3DPOOL_DEFAULT, &m_expTex[i]);
		if (SUCCEEDED(hr)) hr = m_expTex[i]->GetSurfaceLevel(0, &m_expSurf[i]);
	}
	if (FAILED(hr))
	{
		fprintf(stderr, "[POST_PROCESS] ModernHDR: exposure targets unavailable (hr=0x%08x); fixed exposure\n", (unsigned)hr);
		releaseExposureTargets();
		m_expFailed = true;
		return false;
	}
	m_expSnap = true;
	m_expCur = 0;
	return true;
}

// Scene -> 64x64 log luminance -> 8x8 -> 1x1 adapted exposure (ping-pong with the previous frame). GPU only, no readback.
bool W3DPostProcess::renderExposure()
{
	if (!ensureExposureTargets() || !m_sceneTexture)
		return false;
	LPDIRECT3DDEVICE8 pDev = DX8Wrapper::_Get_D3D_Device8();
	const HDRTune &tune = getHDRTune();

	const double now = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
	double dt = (m_expLastTime > 0.0) ? now - m_expLastTime : 0.0;
	m_expLastTime = now;
	if (GXDevShaders::Is_Frozen()) dt = 0.0;	// GeneralsX @feature dhaap 08/12/2026 GXDevControl freeze: exposure holds
	if (dt < 0.0) dt = 0.0;
	if (dt > 0.25) dt = 0.25;	// pause / load hitch: adapt at most a quarter second's worth

	DX8Wrapper::Set_DX8_Render_State(D3DRS_SRCBLEND, D3DBLEND_ONE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_DESTBLEND, D3DBLEND_ZERO);
	for (int st = 0; st < 2; ++st)
	{
		DX8Wrapper::Set_DX8_Texture_Stage_State(st, D3DTSS_ADDRESSU, D3DTADDRESS_CLAMP);
		DX8Wrapper::Set_DX8_Texture_Stage_State(st, D3DTSS_ADDRESSV, D3DTADDRESS_CLAMP);
		DX8Wrapper::Set_DX8_Texture_Stage_State(st, D3DTSS_MINFILTER, D3DTEXF_LINEAR);
		DX8Wrapper::Set_DX8_Texture_Stage_State(st, D3DTSS_MAGFILTER, D3DTEXF_LINEAR);
		DX8Wrapper::Set_DX8_Texture_Stage_State(st, D3DTSS_MIPFILTER, D3DTEXF_NONE);
	}
	pDev->SetTexture(1, nullptr);

	// 1. log luminance
	pDev->SetRenderTarget(m_expLumSurf, nullptr);
	D3DVIEWPORT8 vpL = {0, 0, EXP_LUM_SIZE, EXP_LUM_SIZE, 0.0f, 1.0f};
	pDev->SetViewport(&vpL);
	pDev->SetTexture(0, m_sceneTexture);
	const float cell[4] = { 1.0f / EXP_LUM_SIZE, 1.0f / EXP_LUM_SIZE, 0.0f, 0.0f };
	pDev->SetPixelShaderConstant(0, cell, 1);
	{
		const Vector4 &recon = SceneDepthClass::Get_Reconstruct();
		const float rc[4] = { recon.X, recon.Y, recon.Z, recon.W };
		const float dp[4] = { SceneDepthClass::Get_Far(), 0.0f, 0.0f, 0.0f };
		pDev->SetPixelShaderConstant(1, rc, 1);
		pDev->SetPixelShaderConstant(2, dp, 1);
		DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_MINFILTER, D3DTEXF_POINT);
		DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_MAGFILTER, D3DTEXF_POINT);
		pDev->SetTexture(1, SceneDepthClass::Is_Valid() ? SceneDepthClass::Peek_Texture() : nullptr);
		bindShroud(2);
	}
	drawFullscreenSM3(m_psExposureLum, EXP_LUM_SIZE, EXP_LUM_SIZE, false, 0xF);
	unbindShroud(2);
	pDev->SetTexture(1, nullptr);

	// 2. 64 -> 8
	pDev->SetRenderTarget(m_expRedSurf, nullptr);
	D3DVIEWPORT8 vpR = {0, 0, EXP_RED_SIZE, EXP_RED_SIZE, 0.0f, 1.0f};
	pDev->SetViewport(&vpR);
	pDev->SetTexture(0, m_expLumTex);
	const float texL[4] = { 1.0f / EXP_LUM_SIZE, 1.0f / EXP_LUM_SIZE, 0.0f, 0.0f };
	pDev->SetPixelShaderConstant(0, texL, 1);
	drawFullscreenSM3(m_psExposureReduce, EXP_RED_SIZE, EXP_RED_SIZE, false, 0xF);

	// 3. 8 -> 1 + adaptation into the other 1x1 target
	const int next = m_expCur ^ 1;
	pDev->SetRenderTarget(m_expSurf[next], nullptr);
	D3DVIEWPORT8 vp1 = {0, 0, 1, 1, 0.0f, 1.0f};
	pDev->SetViewport(&vp1);
	pDev->SetTexture(0, m_expRedTex);
	pDev->SetTexture(1, m_expTex[m_expCur]);
	DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_MINFILTER, D3DTEXF_POINT);
	DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_MAGFILTER, D3DTEXF_POINT);
	const float texR[4] = { 1.0f / EXP_RED_SIZE, 1.0f / EXP_RED_SIZE, 0.0f, 0.0f };
	// GeneralsX @feature dhaap 08/12/2026 ModernTimeOfDay: time-of-day exposure key
	float todRef = 0.0f, todRange = 0.0f;
	W3DTimeOfDay::exposure(todRef, todRange);
	const float ref[4] = { tune.refLog + todRef, tune.adaptStrength, tune.rangeUpEV * ColourTune::get().exposureUp + todRange, m_expSnap ? 1.0f : 0.0f };
	// fraction of the way to the target this frame: 1 - exp(-dt x rate) (rates in 1/s, about EV/s for small steps)
	const float rate[4] = { 1.0f - (float)exp(-dt * tune.adaptDown), 1.0f - (float)exp(-dt * tune.adaptUp), tune.rangeDownEV, 0.0f };
	pDev->SetPixelShaderConstant(0, texR, 1);
	pDev->SetPixelShaderConstant(1, ref, 1);
	pDev->SetPixelShaderConstant(2, rate, 1);
	drawFullscreenSM3(m_psExposureAdapt, 1, 1, false, 0xF);
	pDev->SetTexture(0, nullptr);
	pDev->SetTexture(1, nullptr);
	m_expCur = next;
	m_expSnap = false;
	logExposure();
	return true;
}

// GX_HDR_LOG=1: every ~2 s, reads the adapted exposure + metered average through the D3D9 bridge (stalls; tuning only).
void W3DPostProcess::logExposure()
{
	static int s_log = -10000;
	if (getEnvInt("GX_HDR_LOG", s_log) == 0)
		return;
	static double s_last = 0.0;
	const double now = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
	if (now - s_last < 2.0)
		return;
	s_last = now;
	float v[4];
	if (GXBridge::Read_RGBA16F_Texel(m_expSurf[m_expCur], v))
		fprintf(stderr, "[HDR] exposure %.3f EV, metered log2 luminance %.3f\n", v[0], v[1]);
}

void W3DPostProcess::renderColorGradeHDR(IDirect3DTexture8 *src)
{
	LPDIRECT3DDEVICE8 pDev = DX8Wrapper::_Get_D3D_Device8();
	if (!pDev || !src)
		return;
	const HDRTune &tune = getHDRTune();

	// display-space grade: same values as renderColorGradeSM3 (without its exposure / soft shoulder)
	float params[4] = { 1.12f, 1.06f, 1.0f, 0.35f };
	float lift[4]   = { 0.008f, 0.010f, 0.020f, 0.0f };
	float gain[4]   = { 1.020f, 1.000f, 0.970f, 0.0f };
	if (TheGlobalData && TheGlobalData->isModernTerrainVariation())
	{
		static const float gradeSat = []() {
			const char *env = getenv("GX_TERRAINVAR_GRADESAT");
			return (env != nullptr && *env != 0) ? (float)atof(env) : 1.05f;
		}();
		params[0] = gradeSat;
		lift[0] = 0.004f; lift[1] = 0.010f; lift[2] = 0.026f;
		gain[0] = 1.030f; gain[1] = 1.000f; gain[2] = 0.955f;
	}
	const ColourTune &colour = ColourTune::get();
	for (int i = 0; i < 3; ++i)
		lift[i] *= colour.liftScale;	// GeneralsX @feature dhaap 25/12/2026 raised blacks greyed dark ground
	params[0] *= colour.gradeSat * (tune.saturation / 1.04f);	// a touch richer than the 8-bit grade (the toe gamma gives back a little saturation)
	{
		// GeneralsX @feature dhaap 25/12/2026 ModernNuke: the brightest moment burns out to white (exposure alone keeps the tint of the ground)
		const float burn = std::min(0.9f, W3DNukeFX::flashEV() / 5.5f);
		for (int i = 0; i < 3; ++i)
			lift[i] += (1.0f - lift[i]) * burn * burn;
		params[3] *= 1.0f - burn;
	}
	float nightP[4], nightTint[4];
	W3DTimeOfDay::grade(lift, gain, nightP, nightTint);	// GeneralsX @feature dhaap 08/12/2026 ModernTimeOfDay: dusk warmth, night look (c7 / c8)
	const float flash = powf(2.0f, W3DNukeFX::flashEV() + W3DParticleCannonFX::flashEV());	// GeneralsX @feature dhaap 25/12/2026 ModernNuke: the flash overexposes the picture
	const float tone[4] = { tune.exposure * flash * colour.exposure, tune.white / flash, tune.toe * (colour.toe / 0.72f), tune.hueKeep };	// (white / flash: the curve stays normalised to the usual white point)
	const float autoP[4] = { m_expValid ? 1.0f : 0.0f, 0.0f, 0.0f, 0.0f };
	float bloomP[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
	static int s_debug = -10000;
	static int s_bloomDebug = -10000;
	const int dbg = getEnvInt("GX_HDR_DEBUG", s_debug);
	bloomP[2] = (float)(dbg != 0 ? dbg : getEnvInt("GX_BLOOM_DEBUG", s_bloomDebug));

	const float halfPixel[4] = { -1.0f / (float)m_sceneWidth, 1.0f / (float)m_sceneHeight, 0.0f, 0.0f };
	struct GradeVertex { float x, y, z, w, u, v; };
	const GradeVertex quad[4] = {
		{ -1.0f,  1.0f, 0.0f, 1.0f, 0.0f, 0.0f },
		{  1.0f,  1.0f, 0.0f, 1.0f, 1.0f, 0.0f },
		{ -1.0f, -1.0f, 0.0f, 1.0f, 0.0f, 1.0f },
		{  1.0f, -1.0f, 0.0f, 1.0f, 1.0f, 1.0f }
	};

	pDev->SetTexture(0, src);
	pDev->SetTexture(1, nullptr);
	pDev->SetTexture(2, nullptr);
	for (int st = 0; st < 3; ++st)
	{
		DX8Wrapper::Set_DX8_Texture_Stage_State(st, D3DTSS_ADDRESSU, D3DTADDRESS_CLAMP);
		DX8Wrapper::Set_DX8_Texture_Stage_State(st, D3DTSS_ADDRESSV, D3DTADDRESS_CLAMP);
		DX8Wrapper::Set_DX8_Texture_Stage_State(st, D3DTSS_MINFILTER, st == 2 ? D3DTEXF_POINT : D3DTEXF_LINEAR);
		DX8Wrapper::Set_DX8_Texture_Stage_State(st, D3DTSS_MAGFILTER, st == 2 ? D3DTEXF_POINT : D3DTEXF_LINEAR);
		DX8Wrapper::Set_DX8_Texture_Stage_State(st, D3DTSS_MIPFILTER, D3DTEXF_NONE);
	}
	if (m_mbValid && m_mbTex[0])
	{
		bloomP[0] = tune.bloomIntensity;
		bloomP[1] = 1.0f;
		pDev->SetTexture(1, m_mbTex[0]);
	}
	if (m_expValid && m_expTex[m_expCur])
		pDev->SetTexture(2, m_expTex[m_expCur]);

	DX8Wrapper::Set_DX8_Render_State(D3DRS_ZENABLE, FALSE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_ZWRITEENABLE, FALSE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_LIGHTING, FALSE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_ALPHABLENDENABLE, FALSE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_ALPHATESTENABLE, FALSE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_CULLMODE, D3DCULL_NONE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_FOGENABLE, FALSE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_STENCILENABLE, FALSE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_COLORWRITEENABLE, 0xF);

	pDev->SetVertexShaderConstant(0, halfPixel, 1);
	pDev->SetPixelShaderConstant(0, params, 1);
	pDev->SetPixelShaderConstant(1, lift, 1);
	pDev->SetPixelShaderConstant(2, gain, 1);
	pDev->SetPixelShaderConstant(4, bloomP, 1);
	pDev->SetPixelShaderConstant(5, tone, 1);
	pDev->SetPixelShaderConstant(6, autoP, 1);
	pDev->SetPixelShaderConstant(7, nightP, 1);	// GeneralsX @feature dhaap 08/12/2026 ModernTimeOfDay
	pDev->SetPixelShaderConstant(8, nightTint, 1);
	pDev->SetVertexShader(m_vsFullscreenSM3);
	pDev->SetPixelShader(m_psColorGradeHDR);
	pDev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, quad, sizeof(GradeVertex));

	pDev->SetPixelShader(0);
	pDev->SetVertexShader(D3DFVF_XYZRHW | D3DFVF_TEX1);
	pDev->SetTexture(0, nullptr);
	pDev->SetTexture(1, nullptr);
	pDev->SetTexture(2, nullptr);
	DX8Wrapper::Invalidate_Shader_Cache();
}

// GeneralsX @feature dhaap 07/12/2026 ModernGBuffer -------------------------------------------------------------
// Tuning (read once): GX_GBUF="classMin,cavityGain,normalPower,absTolWorld,relTol"
//   classMin     lowest accepted material class (0.3: terrain + meshes, 0.55: meshes only, terrain keeps depth normals)
//   cavityGain   normal-divergence cavity (SceneAOCompositePS) relative to the depth Laplacian scale
//   normalPower  sharpness of the normal similarity weight of the AO upsample
//   absTolWorld / relTol  depth match between the G-buffer and the camera depth prepass (world units / fraction of depth)
// GX_GBUF_DISABLE=1 turns the G-buffer off without touching the options; GX_GBUF_DEBUG=1/2 debug views.
namespace
{
	struct GBufTune
	{
		float classMin = 0.3f;
		float cavityGain = 1.0f;
		float normalPower = 4.0f;
		float absTolWorld = 2.0f;
		float relTol = 0.02f;
	};
	const GBufTune &getGBufTune()
	{
		static GBufTune t;
		static bool read = false;
		if (!read)
		{
			read = true;
			if (const char *env = getenv("GX_GBUF"))
			{
				float v[5];
				const int n = sscanf(env, "%f,%f,%f,%f,%f", &v[0], &v[1], &v[2], &v[3], &v[4]);
				if (n > 0) t.classMin = v[0];
				if (n > 1) t.cavityGain = v[1];
				if (n > 2) t.normalPower = v[2];
				if (n > 3) t.absTolWorld = v[3];
				if (n > 4) t.relTol = v[4];
			}
		}
		return t;
	}
}

bool W3DPostProcess::ensureGBufferTargets()
{
	LPDIRECT3DDEVICE8 pDev = DX8Wrapper::_Get_D3D_Device8();
	if (!pDev)
		return false;
	const int samples = m_isSceneMSAA ? (int)DX8Wrapper::Get_Scene_MSAA_Mode() : 0;
	if (m_gbufTexture && m_gbufSamples == samples)
		return true;
	releaseGBufferTargets();
	const D3DFORMAT fmt = (D3DFORMAT)113;	// D3DFMT_A16B16G16R16F (passed through by the DXVK d3d8 layer)
	HRESULT hr = pDev->CreateTexture(m_sceneWidth, m_sceneHeight, 1, D3DUSAGE_RENDERTARGET, fmt, D3DPOOL_DEFAULT, &m_gbufTexture);
	if (SUCCEEDED(hr))
		hr = m_gbufTexture->GetSurfaceLevel(0, &m_gbufSurface);
	if (SUCCEEDED(hr) && samples > 0)
		hr = pDev->CreateRenderTarget(m_sceneWidth, m_sceneHeight, fmt, (D3DMULTISAMPLE_TYPE)samples, FALSE, &m_gbufMSAASurface);
	if (FAILED(hr))
	{
		fprintf(stderr, "[POST_PROCESS] ModernGBuffer: RGBA16F G-buffer unavailable (samples=%d, hr=0x%08x); depth-reconstructed normals for the session\n",
			samples, (unsigned)hr);
		releaseGBufferTargets();
		m_gbufFailed = true;
		return false;
	}
	m_gbufSamples = samples;
	fprintf(stderr, "[POST_PROCESS] ModernGBuffer: RGBA16F normal target %dx%d (samples=%d) as MRT render target 1\n", m_sceneWidth, m_sceneHeight, samples);
	return true;
}

void W3DPostProcess::releaseGBufferTargets()
{
	if (m_gbufBound || GXBridge::Is_RT1_Bound())
		GXBridge::Unbind_RT1();
	m_gbufBound = false;
	m_gbufValid = false;
	ShaderProgramClass::Set_GBuffer(false);
	if (m_gbufMSAASurface) { m_gbufMSAASurface->Release(); m_gbufMSAASurface = nullptr; }
	if (m_gbufSurface) { m_gbufSurface->Release(); m_gbufSurface = nullptr; }
	if (m_gbufTexture) { m_gbufTexture->Release(); m_gbufTexture = nullptr; }
	if (m_efkDepthTexture) { m_efkDepthTexture->Release(); m_efkDepthTexture = nullptr; }	// GeneralsX @feature dhaap 29/12/2026 ModernEffekseer
	m_gbufSamples = -1;
}

bool W3DPostProcess::beginGBuffer(CameraClass &camera)
{
	m_gbufValid = false;
	if (!m_isSceneActive || m_gbufBound || m_gbufFailed || !TheGlobalData || !TheGlobalData->isModernGBuffer() ||
		!TheGlobalData->isSceneDepthNeeded() || !wantsSceneSplit() || !DX8Wrapper::Supports_SM3() || !GXBridge::Is_Available())
		return false;
	static int s_disable = -10000;
	if (getEnvInt("GX_GBUF_DISABLE", s_disable) != 0)
		return false;
	static int s_mrt = -1;
	if (s_mrt < 0)
	{
		s_mrt = GXBridge::Supports_MRT() ? 1 : 0;
		if (!s_mrt)
			fprintf(stderr, "[POST_PROCESS] ModernGBuffer: device has no MRT / independent write masks; depth-reconstructed normals\n");
	}
	if (!s_mrt)
		return false;

	LPDIRECT3DDEVICE8 pDev = DX8Wrapper::_Get_D3D_Device8();
	IDirect3DSurface8 *rt = nullptr;
	if (!pDev || FAILED(pDev->GetRenderTarget(&rt)) || !rt)
		return false;
	IDirect3DSurface8 *expected = m_isSceneMSAA ? m_msaaColorSurface : m_sceneSurface;
	rt->Release();
	if (rt != expected || !ensureGBufferTargets())
		return false;

	IDirect3DSurface8 *target = m_isSceneMSAA ? m_gbufMSAASurface : m_gbufSurface;
	if (!GXBridge::Color_Fill((IUnknown *)target, 0u) || !GXBridge::Bind_RT1((IUnknown *)target))
	{
		fprintf(stderr, "[POST_PROCESS] ModernGBuffer: clearing / binding render target 1 failed; off for the session\n");
		m_gbufFailed = true;
		releaseGBufferTargets();
		return false;
	}

	// world -> stored depth (linear view depth / zfar), as SceneDepthClass computes it for the same camera
	float znear, zfar;
	camera.Get_Clip_Planes(znear, zfar);
	m_gbufZFar = WWMath::Max(zfar, 1.0f);
	const Matrix3D &view = camera.Get_View_Matrix();
	const float k = -1.0f / m_gbufZFar;
	const float row[4] = { view[2][0] * k, view[2][1] * k, view[2][2] * k, view[2][3] * k };
	ShaderProgramClass::Set_GBuffer_Depth_Row(row);
	ShaderProgramClass::Set_GBuffer(true);
	m_gbufBound = true;
	return true;
}

void W3DPostProcess::endGBuffer(bool resolve)
{
	ShaderProgramClass::Set_GBuffer(false);
	if (!m_gbufBound)
		return;
	m_gbufBound = false;
	const bool interrupted = GXBridge::Was_RT1_Interrupted();
	GXBridge::Unbind_RT1();
	if (!resolve || interrupted)
	{
		static bool s_loggedInterrupt = false;
		if (interrupted && !s_loggedInterrupt)
		{
			s_loggedInterrupt = true;
			fprintf(stderr, "[POST_PROCESS] ModernGBuffer: render target changed while the G-buffer was bound; frame uses depth normals\n");
		}
		return;
	}
	if (m_gbufMSAASurface && !GXBridge::Resolve((IUnknown *)m_gbufMSAASurface, (IUnknown *)m_gbufSurface))
	{
		fprintf(stderr, "[POST_PROCESS] ModernGBuffer: MSAA resolve failed; off for the session\n");
		m_gbufFailed = true;
		return;
	}
	m_gbufValid = true;
	static bool s_logged = false;
	if (!s_logged)
	{
		s_logged = true;
		fprintf(stderr, "[POST_PROCESS] ModernGBuffer active (zfar %.0f, MSAA %d)\n", m_gbufZFar, m_gbufMSAASurface ? 1 : 0);
	}
}

void W3DPostProcess::getGBufferParams(float out[4]) const
{
	if (!m_gbufValid || !SceneDepthClass::Is_Valid())
	{
		out[0] = out[1] = out[2] = out[3] = 0.0f;
		return;
	}
	const GBufTune &t = getGBufTune();
	out[0] = 1.0f;
	out[1] = t.absTolWorld / WWMath::Max(SceneDepthClass::Get_Far(), 1.0f);
	out[2] = t.relTol;
	out[3] = t.classMin;
}

void W3DPostProcess::bindGBufferStage(int stage)
{
	LPDIRECT3DDEVICE8 pDev = DX8Wrapper::_Get_D3D_Device8();
	DX8Wrapper::Set_DX8_Texture_Stage_State(stage, D3DTSS_ADDRESSU, D3DTADDRESS_CLAMP);
	DX8Wrapper::Set_DX8_Texture_Stage_State(stage, D3DTSS_ADDRESSV, D3DTADDRESS_CLAMP);
	DX8Wrapper::Set_DX8_Texture_Stage_State(stage, D3DTSS_MINFILTER, D3DTEXF_POINT);
	DX8Wrapper::Set_DX8_Texture_Stage_State(stage, D3DTSS_MAGFILTER, D3DTEXF_POINT);
	DX8Wrapper::Set_DX8_Texture_Stage_State(stage, D3DTSS_MIPFILTER, D3DTEXF_NONE);
	pDev->SetTexture(stage, getGBufferTexture());
}

void W3DPostProcess::setGBufferConstants(int camReg, int paramReg)
{
	LPDIRECT3DDEVICE8 pDev = DX8Wrapper::_Get_D3D_Device8();
	if (camReg >= 0)
	{
		const Matrix3D &cam = SceneDepthClass::Get_Camera_Transform();
		const float rows[12] = {
			cam[0][0], cam[0][1], cam[0][2], cam[0][3],
			cam[1][0], cam[1][1], cam[1][2], cam[1][3],
			cam[2][0], cam[2][1], cam[2][2], cam[2][3] };
		pDev->SetPixelShaderConstant(camReg, rows, 3);
	}
	float gp[4];
	getGBufferParams(gp);
	pDev->SetPixelShaderConstant(paramReg, gp, 1);
	const GBufTune &t = getGBufTune();
	const float extra[4] = { t.cavityGain, t.normalPower, 0.0f, 0.0f };	// SceneAOCompositePS c9 (unused by the other passes)
	pDev->SetPixelShaderConstant(paramReg + 1, extra, 1);
}

// GX_GBUF_DEBUG: replaces the 3D view (after the chain, before the UI) with GBufDebugPS
void W3DPostProcess::renderGBufferDebug(int mode)
{
	if (!m_psGBufDebug || !m_vsFullscreenSM3 || !SceneDepthClass::Is_Valid() || !m_savedRenderTarget ||
		SceneDepthClass::Get_Width() != m_sceneWidth || SceneDepthClass::Get_Height() != m_sceneHeight)
		return;
	LPDIRECT3DDEVICE8 pDev = DX8Wrapper::_Get_D3D_Device8();
	pDev->SetRenderTarget(m_savedRenderTarget, nullptr);
	D3DVIEWPORT8 vp = {0, 0, (DWORD)m_sceneWidth, (DWORD)m_sceneHeight, 0.0f, 1.0f};
	pDev->SetViewport(&vp);
	DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
	bindGBufferStage(0);
	DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_ADDRESSU, D3DTADDRESS_CLAMP);
	DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_ADDRESSV, D3DTADDRESS_CLAMP);
	DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_MINFILTER, D3DTEXF_POINT);
	DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_MAGFILTER, D3DTEXF_POINT);
	DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_MIPFILTER, D3DTEXF_NONE);
	pDev->SetTexture(1, SceneDepthClass::Peek_Texture());
	const Vector4 &recon = SceneDepthClass::Get_Reconstruct();
	const float c0[4] = { recon.X, recon.Y, recon.Z, recon.W };
	const float c1[4] = { SceneDepthClass::Get_Far(), 1.0f / (float)m_sceneWidth, 1.0f / (float)m_sceneHeight, (float)mode };
	pDev->SetPixelShaderConstant(0, c0, 1);
	pDev->SetPixelShaderConstant(1, c1, 1);
	setGBufferConstants(5, 8);
	drawFullscreenSM3(m_psGBufDebug, m_sceneWidth, m_sceneHeight);
	pDev->SetTexture(0, nullptr);
	pDev->SetTexture(1, nullptr);
}

// GeneralsX @feature dhaap 08/12/2026 ModernSky: the sky behind the opaque world (see W3DPostProcess.h, SkyPS). Drawn into
// the bound scene target at depth 1 (viewport depth range [1, 1]) with LESSEQUAL and no depth write, so it lands only on
// pixels nothing was drawn on (cleared depth 1); RGB only (the destination alpha belongs to the water blend).
void W3DPostProcess::setPendingSky(const CameraClass *camera)
{
	m_pendingSkyCamera = camera;
	m_pendingSkySRGBMask = GXBridge::Get_SRGB_Mask();
}

void W3DPostProcess::flushPendingSky()
{
	if (m_pendingSkyCamera == nullptr)
		return;
	const CameraClass *camera = m_pendingSkyCamera;
	m_pendingSkyCamera = nullptr;
	// drawn with the sRGB sampler mask of the point where it was queued
	const unsigned mask = GXBridge::Get_SRGB_Mask();
	if (mask != m_pendingSkySRGBMask)
		GXBridge::Set_SRGB_Mask(m_pendingSkySRGBMask);
	renderModernSky(*camera);
	if (mask != m_pendingSkySRGBMask)
		GXBridge::Set_SRGB_Mask(mask);
}

void W3DPostProcess::renderModernSky(const CameraClass &camera)
{
	if (!m_isSceneActive || !m_psSky || !m_vsFullscreenSM3 || !W3DModernSky::isActive() || isEnvCapturing())
		return;
	LPDIRECT3DDEVICE8 pDev = DX8Wrapper::_Get_D3D_Device8();
	if (!pDev)
		return;

	D3DVIEWPORT8 vpSaved;
	pDev->GetViewport(&vpSaved);
	D3DVIEWPORT8 vpSky = vpSaved;
	vpSky.MinZ = 1.0f;
	vpSky.MaxZ = 1.0f;

	// viewport uv -> view plane (x/-z, y/-z) -> world direction (camera looks down its -Z)
	Vector2 planeMin, planeMax;
	camera.Get_View_Plane(planeMin, planeMax);
	const Matrix3D &tm = camera.Get_Transform();
	const Vector3 ax(tm[0][0], tm[1][0], tm[2][0]);
	const Vector3 ay(tm[0][1], tm[1][1], tm[2][1]);
	const Vector3 az(tm[0][2], tm[1][2], tm[2][2]);
	const Vector3 rayU = ax * (planeMax.X - planeMin.X);
	const Vector3 rayV = ay * -(planeMax.Y - planeMin.Y);
	const Vector3 ray0 = ax * planeMin.X + ay * planeMax.Y - az;
	const Vector3 camPos = tm.Get_Translation();
	const float c0[4] = { rayU.X, rayU.Y, rayU.Z, 0.0f };
	const float c1[4] = { rayV.X, rayV.Y, rayV.Z, 0.0f };
	const float c2[4] = { ray0.X, ray0.Y, ray0.Z, 0.0f };
	const float c3[4] = { camPos.X, camPos.Y, camPos.Z, 0.0f };
	pDev->SetPixelShaderConstant(0, c0, 1);
	pDev->SetPixelShaderConstant(1, c1, 1);
	pDev->SetPixelShaderConstant(2, c2, 1);
	pDev->SetPixelShaderConstant(3, c3, 1);
	DX8Wrapper::Set_PS_Constants(W3DModernSky::CONSTANT_REG, W3DModernSky::getConstants(), W3DModernSky::CONSTANT_COUNT);
	W3DModernSky::bindCloudTexture();

	struct QuadVertex { float x, y, z, w, u, v; };
	const QuadVertex quad[4] = {
		{ -1.0f,  1.0f, 0.0f, 1.0f, 0.0f, 0.0f },
		{  1.0f,  1.0f, 0.0f, 1.0f, 1.0f, 0.0f },
		{ -1.0f, -1.0f, 0.0f, 1.0f, 0.0f, 1.0f },
		{  1.0f, -1.0f, 0.0f, 1.0f, 1.0f, 1.0f }
	};
	const float halfPixel[4] = { -1.0f / (float)WWMath::Max((float)vpSaved.Width, 1.0f), 1.0f / (float)WWMath::Max((float)vpSaved.Height, 1.0f), 0.0f, 0.0f };

	pDev->SetViewport(&vpSky);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_ZENABLE, TRUE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_ZFUNC, D3DCMP_LESSEQUAL);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_ZWRITEENABLE, FALSE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_LIGHTING, FALSE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_ALPHABLENDENABLE, FALSE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_ALPHATESTENABLE, FALSE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_CULLMODE, D3DCULL_NONE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_FOGENABLE, FALSE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_STENCILENABLE, FALSE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_COLORWRITEENABLE, D3DCOLORWRITEENABLE_RED | D3DCOLORWRITEENABLE_GREEN | D3DCOLORWRITEENABLE_BLUE);
	pDev->SetVertexShaderConstant(0, halfPixel, 1);
	pDev->SetVertexShader(m_vsFullscreenSM3);
	pDev->SetPixelShader(m_psSky);
	pDev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, quad, sizeof(QuadVertex));
	pDev->SetPixelShader(0);
	pDev->SetVertexShader(D3DFVF_XYZRHW | D3DFVF_TEX1);
	pDev->SetViewport(&vpSaved);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_ZWRITEENABLE, TRUE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_COLORWRITEENABLE, 0xF);
	DX8Wrapper::Invalidate_Shader_Cache();

	static bool s_logged = false;
	if (!s_logged)
	{
		s_logged = true;
		fprintf(stderr, "[POST_PROCESS] ModernSky drawn (viewport %lux%lu, cam z %.0f)\n", (unsigned long)vpSaved.Width, (unsigned long)vpSaved.Height, camPos.Z);
	}
}

// GeneralsX @feature dhaap 08/12/2026 ModernLensFinish / ModernTiltShift tuning (LensFinishPS). Subtle on purpose.
static const float LENS_VIGNETTE = 0.20f;		// darkening at the screen corners
static const float LENS_VIGNETTE_START = 0.40f;	// radius (1 = corner) where the falloff starts
static const float LENS_VIGNETTE_END = 1.15f;	// radius where it would reach full strength (beyond the corners)
static const float LENS_CA_PX = 1.1f;			// red / blue fringe offset at the corners, in pixels at 1080p height
static const float TILT_BAND = 0.14f;			// relative depth distance from the focus that stays sharp
static const float TILT_GAIN = 2.2f;			// blur ramp per relative depth beyond the band
static const float TILT_MAX_PX = 2.6f;			// max blur radius, in pixels at 1080p height

// GX_LENS=vignette,caPx[,tiltMaxPx,tiltBand] overrides the tuning (testing aid).
static void getLensTuning(float &vignette, float &caPx, float &tiltMax, float &tiltBand)
{
	static bool s_init = false;
	static float s_v = LENS_VIGNETTE, s_ca = LENS_CA_PX, s_tm = TILT_MAX_PX, s_tb = TILT_BAND;
	if (!s_init)
	{
		s_init = true;
		if (const char *env = getenv("GX_LENS"))
			sscanf(env, "%f,%f,%f,%f", &s_v, &s_ca, &s_tm, &s_tb);
	}
	vignette = s_v;
	caPx = s_ca;
	tiltMax = s_tm;
	tiltBand = s_tb;
}

bool W3DPostProcess::renderLensFinish(IDirect3DTexture8 *src, IDirect3DSurface8 *target)
{
	if (!src || !target || !m_psLensFinish || !m_vsFullscreenSM3 || !TheGlobalData)
		return false;
	LPDIRECT3DDEVICE8 pDev = DX8Wrapper::_Get_D3D_Device8();

	float vignette, caPx, tiltMaxPx, tiltBand;
	getLensTuning(vignette, caPx, tiltMaxPx, tiltBand);
	const float w = (float)m_sceneWidth;
	const float h = (float)m_sceneHeight;
	const float resScale = h / 1080.0f;
	// CA: uv offset = centred uv * scale * r^2 (r = 1 at the corners), so the corner offset is caPx pixels
	const float halfDiagPx = 0.5f * sqrtf(w * w + h * h);
	const float caScale = (caPx * resScale) / WWMath::Max(halfDiagPx, 1.0f);

	// tilt-shift: focus on the terrain under the view centre (centre view ray meets the eased pivot height)
	DWORD ps = m_psLensFinish;
	float c2[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
	if (TheGlobalData->isModernTiltShift() && m_psLensFinishTilt && SceneDepthClass::Is_Valid() &&
		SceneDepthClass::Get_Width() == m_sceneWidth && SceneDepthClass::Get_Height() == m_sceneHeight)
	{
		const Vector4 &recon = SceneDepthClass::Get_Reconstruct();
		const float zfar = SceneDepthClass::Get_Far();
		const Matrix3D &cam = SceneDepthClass::Get_Camera_Transform();
		const float pivotHeight = TheTacticalView ? TheTacticalView->getTerrainHeightAtPivot() : 0.0f;
		if (!m_tiltRefValid || fabsf(pivotHeight - m_tiltRefHeight) > 400.0f)
			m_tiltRefHeight = pivotHeight;
		else
			m_tiltRefHeight += (pivotHeight - m_tiltRefHeight) * 0.08f;
		m_tiltRefValid = true;
		const float camAbove = cam.Get_Translation().Z - m_tiltRefHeight;
		const Vector3 upView(cam[2][0], cam[2][1], cam[2][2]);
		const Vector3 centreRay(0.5f * recon.X + recon.Y, 0.5f * recon.Z + recon.W, -1.0f);	// per unit of view depth
		const float drop = Vector3::Dot_Product(upView, centreRay);
		if (drop < -1e-3f && camAbove > 1.0f && zfar > 1.0f)
		{
			c2[0] = WWMath::Clamp((camAbove / -drop) / zfar, 1e-4f, 1.0f);
			c2[1] = tiltBand;
			c2[2] = TILT_GAIN;
			c2[3] = tiltMaxPx * resScale;
			ps = m_psLensFinishTilt;
		}
	}

	static bool s_logged = false;
	if (!s_logged)
	{
		s_logged = true;
		fprintf(stderr, "[POST_PROCESS] ModernLensFinish active (vignette %.2f, CA %.2f px, tilt-shift %d: focus %.4f, max %.2f px)\n",
			vignette, caPx * resScale, (int)(ps == m_psLensFinishTilt), c2[0], c2[3]);
	}

	const float c0[4] = { 1.0f / w, 1.0f / h, w / h, 0.0f };
	const float c1[4] = { vignette, LENS_VIGNETTE_START, LENS_VIGNETTE_END, caScale };

	DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_ADDRESSU, D3DTADDRESS_CLAMP);
	DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_ADDRESSV, D3DTADDRESS_CLAMP);
	DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_MINFILTER, D3DTEXF_LINEAR);
	DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_MAGFILTER, D3DTEXF_LINEAR);
	DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_MIPFILTER, D3DTEXF_NONE);
	DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_ADDRESSU, D3DTADDRESS_CLAMP);
	DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_ADDRESSV, D3DTADDRESS_CLAMP);
	DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_MINFILTER, D3DTEXF_POINT);
	DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_MAGFILTER, D3DTEXF_POINT);
	DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_MIPFILTER, D3DTEXF_NONE);

	pDev->SetRenderTarget(target, nullptr);
	D3DVIEWPORT8 vp = {0, 0, (DWORD)m_sceneWidth, (DWORD)m_sceneHeight, 0.0f, 1.0f};
	pDev->SetViewport(&vp);
	pDev->SetTexture(0, src);
	pDev->SetTexture(1, ps == m_psLensFinishTilt ? SceneDepthClass::Peek_Texture() : nullptr);
	pDev->SetPixelShaderConstant(0, c0, 1);
	pDev->SetPixelShaderConstant(1, c1, 1);
	pDev->SetPixelShaderConstant(2, c2, 1);
	drawFullscreenSM3(ps, m_sceneWidth, m_sceneHeight, false);
	pDev->SetTexture(0, nullptr);
	pDev->SetTexture(1, nullptr);
	return true;
}
