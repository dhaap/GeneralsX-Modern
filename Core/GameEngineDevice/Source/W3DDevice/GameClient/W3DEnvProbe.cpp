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

// GeneralsX @feature dhaap 07/12/2026 ModernReflections: environment probe + metal / glass SSR.
//  - Capture: a 64x64 cube (A8R8G8B8, render target) is rendered from a probe above the view pivot with the regular scene
//    path (terrain, roads, objects, trees, water; no particles, no sun shadow map) on top of an analytic sky backdrop
//    (EnvSkyPS). Faces are rendered with a normal right-handed WW3D camera; the cube is stored in "cube space" (world with
//    y mirrored, EnvCommon.hlsli) so every face lines up with the D3D face table. The first capture of a map renders all
//    six faces at once; recaptures (probe moved > recapture distance, time of day changed) render one face per frame and
//    keep the previous cube until the new one is complete.
//  - Prefilter: EnvPrefilterPS integrates the capture over GGX lobes into the ENV_LEVELS mips of m_envCube (roughness =
//    level / (levels - 1)).
//  - Use: DX8MeshRendererClass::Set_Env_Map hands the cube to the MeshLitMat programs (s4, c51-c52); renderMetalSSR runs at
//    the AO split on pixels whose G-buffer class carries a reflection weight.
// Tuning: GX_ENV=share,metalBoost,glass,energy,groundGain,skyGain,ssrStrength,probeHeight,recaptureDist,ssrRay,lacquer
// GX_ENV_DISABLE=1, GX_ENV_SSR_DISABLE=1, GX_ENV_DEBUG=1 (cube panoramas, mip 0 / mip 3), GX_ENV_SSR_DEBUG=1/2.

#include "W3DDevice/GameClient/W3DPostProcess.h"
#include "W3DDevice/GameClient/W3DShaderBytecode.h"
#include "W3DDevice/GameClient/BaseHeightMap.h"
#include "Common/GlobalData.h"
#include "GameClient/View.h"
#include "WW3D2/dx8wrapper.h"
#include "WW3D2/dx8renderer.h"
#include "WW3D2/ww3d.h"
#include "WW3D2/camera.h"
#include "WW3D2/scene.h"
#include "WW3D2/scenedepth.h"
#include "WW3D2/sunshadowmap.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

namespace
{
	struct EnvTune
	{
		float share;		// cube share of the MeshLitMat reflection (rest: the old two-colour gradient)
		float metalBoost;	// + metal reflection fraction
		float glass;		// glass (window) reflection strength
		float energy;		// diffuse energy taken by the dielectric reflection
		float groundGain;	// captured ground brightness (vs the old analytic ground colour)
		float skyGain;		// sky backdrop brightness
		float ssrStrength;	// metal / glass SSR
		float probeHeight;	// above the terrain at the view pivot
		float recapture;	// pivot distance that starts a new capture
		float ssrRay;		// SSR ray length (world)
		float lacquer;		// vehicle lacquer reflection (unit textures)
	};

	const EnvTune &getEnvTune()
	{
		static EnvTune t = { 1.0f, 0.8f, 0.8f, 1.0f, 0.55f, 1.15f, 1.0f, 30.0f, 450.0f, 110.0f, 1.0f };
		static bool read = false;
		if (!read)
		{
			read = true;
			const char *e = getenv("GX_ENV");
			if (e)
			{
				float *v = &t.share;
				float in[11];
				const int n = sscanf(e, "%f,%f,%f,%f,%f,%f,%f,%f,%f,%f,%f", &in[0], &in[1], &in[2], &in[3], &in[4], &in[5], &in[6],
					&in[7], &in[8], &in[9], &in[10]);
				for (int i = 0; i < n && i < 11; ++i)
					v[i] = in[i];
				fprintf(stderr, "[POST_PROCESS] ModernReflections tuning (GX_ENV): share %.2f metal %.2f glass %.2f energy %.2f ground %.2f sky %.2f ssr %.2f height %.0f recapture %.0f ray %.0f lacquer %.2f\n",
					t.share, t.metalBoost, t.glass, t.energy, t.groundGain, t.skyGain, t.ssrStrength, t.probeHeight, t.recapture, t.ssrRay, t.lacquer);
			}
		}
		return t;
	}

	int envFlag(const char *name, int &cache)
	{
		if (cache == -10000)
		{
			const char *e = getenv(name);
			cache = e ? atoi(e) : 0;
		}
		return cache;
	}

	int s_envDisable = -10000, s_envSSRDisable = -10000, s_envDebug = -10000, s_envSSRDebug = -10000;
	bool s_envCapturing = false;

	// D3D / Vulkan cube face table (cube space): major axis, u axis (+u = right), v axis (+v = down)
	const float kEnvFace[6][3][3] = {
		{ {  1.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, -1.0f }, { 0.0f, -1.0f, 0.0f } },	// +X
		{ { -1.0f, 0.0f, 0.0f }, { 0.0f, 0.0f,  1.0f }, { 0.0f, -1.0f, 0.0f } },	// -X
		{ { 0.0f,  1.0f, 0.0f }, { 1.0f, 0.0f,  0.0f }, { 0.0f, 0.0f,  1.0f } },	// +Y
		{ { 0.0f, -1.0f, 0.0f }, { 1.0f, 0.0f,  0.0f }, { 0.0f, 0.0f, -1.0f } },	// -Y
		{ { 0.0f, 0.0f,  1.0f }, { 1.0f, 0.0f,  0.0f }, { 0.0f, -1.0f, 0.0f } },	// +Z
		{ { 0.0f, 0.0f, -1.0f }, { -1.0f, 0.0f, 0.0f }, { 0.0f, -1.0f, 0.0f } },	// -Z
	};

	void setFaceConstants(LPDIRECT3DDEVICE8 pDev, int face)
	{
		float c[12];
		for (int a = 0; a < 3; ++a)
		{
			c[a * 4 + 0] = kEnvFace[face][a][0];
			c[a * 4 + 1] = kEnvFace[face][a][1];
			c[a * 4 + 2] = kEnvFace[face][a][2];
			c[a * 4 + 3] = 0.0f;
		}
		pDev->SetPixelShaderConstant(0, c, 3);
	}

	void setCubeSampling(int stage)
	{
		DX8Wrapper::Set_DX8_Texture_Stage_State(stage, D3DTSS_ADDRESSU, D3DTADDRESS_CLAMP);
		DX8Wrapper::Set_DX8_Texture_Stage_State(stage, D3DTSS_ADDRESSV, D3DTADDRESS_CLAMP);
		DX8Wrapper::Set_DX8_Texture_Stage_State(stage, D3DTSS_MINFILTER, D3DTEXF_LINEAR);
		DX8Wrapper::Set_DX8_Texture_Stage_State(stage, D3DTSS_MAGFILTER, D3DTEXF_LINEAR);
		DX8Wrapper::Set_DX8_Texture_Stage_State(stage, D3DTSS_MIPFILTER, D3DTEXF_LINEAR);
	}

	float clamp01(float v) { return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v); }
}

bool W3DPostProcess::isEnvCapturing()
{
	return s_envCapturing;
}

bool W3DPostProcess::ensureEnvTargets()
{
	if (m_envFailed)
		return false;
	if (m_envCube && m_envCaptureCube && m_envDepth && m_envCamera)
		return true;
	releaseEnvTargets();
	LPDIRECT3DDEVICE8 pDev = DX8Wrapper::_Get_D3D_Device8();
	if (!pDev)
		return false;
	D3DFORMAT depthFormat = D3DFMT_D24S8;
	IDirect3DSurface8 *mainDepth = nullptr;
	if (SUCCEEDED(pDev->GetDepthStencilSurface(&mainDepth)) && mainDepth)
	{
		D3DSURFACE_DESC d;
		if (SUCCEEDED(mainDepth->GetDesc(&d)))
			depthFormat = d.Format;
		mainDepth->Release();
	}
	HRESULT hr = pDev->CreateCubeTexture(ENV_SIZE, 1, D3DUSAGE_RENDERTARGET, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &m_envCaptureCube);
	if (SUCCEEDED(hr))
		hr = pDev->CreateCubeTexture(ENV_SIZE, ENV_LEVELS, D3DUSAGE_RENDERTARGET, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &m_envCube);
	if (SUCCEEDED(hr))
		hr = pDev->CreateDepthStencilSurface(ENV_SIZE, ENV_SIZE, depthFormat, D3DMULTISAMPLE_NONE, &m_envDepth);
	if (FAILED(hr))
	{
		fprintf(stderr, "[POST_PROCESS] ModernReflections: environment cube targets unavailable (hr=0x%08x); off for the session\n", (unsigned)hr);
		releaseEnvTargets();
		m_envFailed = true;
		return false;
	}
	m_envCamera = new CameraClass();
	fprintf(stderr, "[POST_PROCESS] ModernReflections: environment cube %d x %d, %d mips\n", ENV_SIZE, ENV_SIZE, ENV_LEVELS);
	return true;
}

void W3DPostProcess::releaseEnvTargets()
{
	if (m_envCaptureCube) { m_envCaptureCube->Release(); m_envCaptureCube = nullptr; }
	if (m_envCube) { m_envCube->Release(); m_envCube = nullptr; }
	if (m_envDepth) { m_envDepth->Release(); m_envDepth = nullptr; }
	if (m_envCamera) { m_envCamera->Release_Ref(); m_envCamera = nullptr; }
	m_envFace = -1;
	m_envValid = false;
	m_envMapId = nullptr;
	DX8MeshRendererClass::Set_Env_Map(nullptr, nullptr);
}

// Colours of the analytic sky backdrop, from the time-of-day object lighting as MeshLit's old reflection colours
// (dx8renderer.cpp, ModernMaterials: sky = ambient x sky tint + 0.3 sun, ground = ambient x ground tint x 0.7 + 0.12 sun).
void W3DPostProcess::computeEnvColors(float zenith[4], float horizon[4], float ground[4], float sunDir[4], float sunCol[4]) const
{
	const EnvTune &t = getEnvTune();
	const int tod = (int)TheGlobalData->m_timeOfDay;
	const GlobalData::TerrainLighting &L = TheGlobalData->m_terrainObjectsLighting[tod][0];
	Vector3 amb(L.ambient.red, L.ambient.green, L.ambient.blue);
	Vector3 sun(L.diffuse.red, L.diffuse.green, L.diffuse.blue);
	if (TheGlobalData->isModernSunShadows())
	{
		const Vector3 &as = SunShadowMapClass::Get_Ambient_Scale();
		const Vector3 &ss = SunShadowMapClass::Get_Sun_Scale();
		amb.Set(amb.X * as.X, amb.Y * as.Y, amb.Z * as.Z);
		sun.Set(sun.X * ss.X, sun.Y * ss.Y, sun.Z * ss.Z);
	}
	const Vector3 sky(amb.X * 1.18f + sun.X * 0.30f, amb.Y * 1.18f + sun.Y * 0.30f, amb.Z * 1.26f + sun.Z * 0.30f);
	const Vector3 gnd(amb.X * 0.80f * 0.7f + sun.X * 0.12f, amb.Y * 0.76f * 0.7f + sun.Y * 0.12f, amb.Z * 0.70f * 0.7f + sun.Z * 0.12f);
	zenith[0] = clamp01(sky.X * 0.78f * t.skyGain); zenith[1] = clamp01(sky.Y * 0.88f * t.skyGain); zenith[2] = clamp01(sky.Z * 1.08f * t.skyGain); zenith[3] = 0.0f;
	horizon[0] = clamp01(sky.X * 1.08f * t.skyGain); horizon[1] = clamp01(sky.Y * 1.08f * t.skyGain); horizon[2] = clamp01(sky.Z * 1.06f * t.skyGain); horizon[3] = 0.0f;
	ground[0] = clamp01(gnd.X * 1.1f); ground[1] = clamp01(gnd.Y * 1.1f); ground[2] = clamp01(gnd.Z * 1.1f); ground[3] = 0.0f;
	// towards the sun (world), from the shadow map when it ran, else from the light direction
	Vector3 toSun = SunShadowMapClass::Get_Sun_Direction();
	if (toSun.Length2() < 0.25f)
	{
		toSun.Set(-L.lightPos.x, -L.lightPos.y, -L.lightPos.z);
		if (toSun.Length2() < 1e-6f)
			toSun.Set(0.0f, 0.0f, 1.0f);
	}
	toSun.Normalize();
	sunDir[0] = toSun.X; sunDir[1] = -toSun.Y; sunDir[2] = toSun.Z; sunDir[3] = 1.0f;	// cube space
	sunCol[0] = clamp01(sun.X); sunCol[1] = clamp01(sun.Y); sunCol[2] = clamp01(sun.Z); sunCol[3] = 0.0f;
}

bool W3DPostProcess::captureEnvFace(int face, SceneClass *scene)
{
	LPDIRECT3DDEVICE8 pDev = DX8Wrapper::_Get_D3D_Device8();
	IDirect3DSurface8 *surf = nullptr;
	if (FAILED(m_envCaptureCube->GetCubeMapSurface((D3DCUBEMAP_FACES)face, 0, &surf)) || !surf)
		return false;

	// right-handed camera (looks down -Z, X right, Y up) whose image is the cube face in cube space (y mirrored)
	const float *mj = kEnvFace[face][0];
	const float *u = kEnvFace[face][1];
	const float *v = kEnvFace[face][2];
	const Vector3 X(u[0], -u[1], u[2]);
	const Vector3 Y(-v[0], v[1], -v[2]);
	const Vector3 Z(-mj[0], mj[1], -mj[2]);
	m_envCamera->Set_Transform(Matrix3D(X, Y, Z, Vector3(m_envPending[0], m_envPending[1], m_envPending[2])));
	m_envCamera->Set_View_Plane(1.5707963f, 1.5707963f);
	m_envCamera->Set_Clip_Planes(2.0f, 5000.0f);
	m_envCamera->Set_Viewport(Vector2(0.0f, 0.0f), Vector2(1.0f, 1.0f));

	float zenith[4], horizon[4], ground[4], sunDir[4], sunCol[4];
	computeEnvColors(zenith, horizon, ground, sunDir, sunCol);

	DX8Wrapper::Set_Render_Target(surf, m_envDepth);
	if (WW3D::Begin_Render(true, true, Vector3(horizon[0], horizon[1], horizon[2])) == WW3D_ERROR_OK)
	{
		// analytic sky / far ground backdrop (depth untouched: the scene draws over it)
		setFaceConstants(pDev, face);
		pDev->SetPixelShaderConstant(3, zenith, 1);
		pDev->SetPixelShaderConstant(4, horizon, 1);
		pDev->SetPixelShaderConstant(5, ground, 1);
		pDev->SetPixelShaderConstant(6, sunDir, 1);
		pDev->SetPixelShaderConstant(7, sunCol, 1);
		drawFullscreenSM3(m_psEnvSky, ENV_SIZE, ENV_SIZE);
		DX8Wrapper::Invalidate_Cached_Render_States();

		s_envCapturing = true;
		WW3D::Render(scene, m_envCamera);
		s_envCapturing = false;
		WW3D::End_Render(false);
	}
	DX8Wrapper::Set_Render_Target((IDirect3DSurface8 *)nullptr);
	surf->Release();
	return true;
}

void W3DPostProcess::prefilterEnv()
{
	LPDIRECT3DDEVICE8 pDev = DX8Wrapper::_Get_D3D_Device8();
	const EnvTune &t = getEnvTune();
	IDirect3DSurface8 *savedRT = nullptr;
	IDirect3DSurface8 *savedDS = nullptr;
	D3DVIEWPORT8 savedVp;
	pDev->GetRenderTarget(&savedRT);
	pDev->GetDepthStencilSurface(&savedDS);
	pDev->GetViewport(&savedVp);

	pDev->BeginScene();
	DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
	setCubeSampling(0);
	DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_MIPFILTER, D3DTEXF_NONE);
	pDev->SetTexture(0, m_envCaptureCube);
	for (int level = 0; level < ENV_LEVELS; ++level)
	{
		const int size = ENV_SIZE >> level;
		const float params[4] = { (float)level / (float)(ENV_LEVELS - 1), t.groundGain, 0.0f, 0.0f };
		for (int face = 0; face < 6; ++face)
		{
			IDirect3DSurface8 *surf = nullptr;
			if (FAILED(m_envCube->GetCubeMapSurface((D3DCUBEMAP_FACES)face, level, &surf)) || !surf)
				continue;
			pDev->SetRenderTarget(surf, nullptr);
			D3DVIEWPORT8 vp = { 0, 0, (DWORD)size, (DWORD)size, 0.0f, 1.0f };
			pDev->SetViewport(&vp);
			setFaceConstants(pDev, face);
			pDev->SetPixelShaderConstant(3, params, 1);
			drawFullscreenSM3(m_psEnvPrefilter, size, size);
			surf->Release();
		}
	}
	pDev->SetTexture(0, nullptr);
	pDev->EndScene();

	pDev->SetRenderTarget(savedRT, savedDS);
	pDev->SetViewport(&savedVp);
	if (savedRT) savedRT->Release();
	if (savedDS) savedDS->Release();
	DX8Wrapper::Invalidate_Cached_Render_States();
}

bool W3DPostProcess::wantMetalSSR() const
{
	return TheGlobalData && TheGlobalData->isModernGBuffer() && m_psMetalSSR && getEnvTune().ssrStrength > 0.0f &&
		envFlag("GX_ENV_SSR_DISABLE", s_envSSRDisable) == 0;
}

void W3DPostProcess::publishEnvMap()
{
	if (!m_envValid || !m_envCube)
	{
		DX8MeshRendererClass::Set_Env_Map(nullptr, nullptr);
		return;
	}
	const EnvTune &t = getEnvTune();
	const float params[8] = {
		1.0f, (float)(ENV_LEVELS - 1), t.share, t.metalBoost,
		t.glass, wantMetalSSR() ? 1.0f : 0.0f, t.energy, t.lacquer };
	DX8MeshRendererClass::Set_Env_Map(m_envCube, params);
}

void W3DPostProcess::updateEnvProbe(SceneClass *scene, CameraClass *viewCamera)
{
	const bool want = TheGlobalData && TheGlobalData->isModernReflections() && envFlag("GX_ENV_DISABLE", s_envDisable) == 0 &&
		DX8Wrapper::Supports_SM3() && m_vsFullscreenSM3 && m_psEnvSky && m_psEnvPrefilter && !m_envFailed && scene && viewCamera &&
		TheTerrainRenderObject && TheTerrainRenderObject->getMap() && TheTacticalView;
	if (!want || !ensureEnvTargets())
	{
		DX8MeshRendererClass::Set_Env_Map(nullptr, nullptr);
		return;
	}
	const EnvTune &t = getEnvTune();
	const Coord3D &pivot = TheTacticalView->getPosition();
	const float probe[3] = { pivot.x, pivot.y, TheTacticalView->getTerrainHeightAtPivot() + t.probeHeight };
	const void *mapId = TheTerrainRenderObject->getMap();
	const int tod = (int)TheGlobalData->m_timeOfDay;
	if (m_envFace < 0)
	{
		const float dx = probe[0] - m_envProbe[0];
		const float dy = probe[1] - m_envProbe[1];
		if (!m_envValid || mapId != m_envMapId || tod != m_envTimeOfDay || dx * dx + dy * dy > t.recapture * t.recapture ||
			t.recapture <= 0.0f)	// <= 0: continuous recapture (cost test)
		{
			m_envFace = 0;
			memcpy(m_envPending, probe, sizeof(probe));
			m_envMapId = mapId;
			m_envTimeOfDay = tod;
			if (!m_envValid)
				DX8MeshRendererClass::Set_Env_Map(nullptr, nullptr);	// the first capture must not sample an empty cube
		}
	}
	if (m_envFace >= 0)
	{
		// first capture of a map: all faces now; recaptures: one face per frame, the old cube stays in use meanwhile
		const int count = m_envValid ? 1 : 6;
		for (int i = 0; i < count && m_envFace < 6; ++i)
		{
			if (!captureEnvFace(m_envFace, scene))
			{
				fprintf(stderr, "[POST_PROCESS] ModernReflections: capture of face %d failed\n", m_envFace);
				m_envFace = -1;
				m_envValid = false;
				DX8MeshRendererClass::Set_Env_Map(nullptr, nullptr);
				return;
			}
			++m_envFace;
		}
		if (m_envFace >= 6)
		{
			prefilterEnv();
			memcpy(m_envProbe, m_envPending, sizeof(m_envProbe));
			m_envFace = -1;
			static int s_logged = 0;
			if (s_logged < 8)
			{
				++s_logged;
				fprintf(stderr, "[POST_PROCESS] ModernReflections: environment captured at (%.0f, %.0f, %.0f)%s\n",
					m_envProbe[0], m_envProbe[1], m_envProbe[2], m_envValid ? "" : " (first)");
			}
			m_envValid = true;
		}
	}
	publishEnvMap();
}

// GX_ENV_DEBUG: the environment cube as two panoramas at the top of the 3D view (mip 0, mip 3)
void W3DPostProcess::renderEnvDebug(int mode)
{
	if (!m_envValid || !m_envCube || !m_psEnvDebug || !m_vsFullscreenSM3 || !m_savedRenderTarget)
		return;
	LPDIRECT3DDEVICE8 pDev = DX8Wrapper::_Get_D3D_Device8();
	pDev->SetRenderTarget(m_savedRenderTarget, nullptr);
	DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
	setCubeSampling(0);
	pDev->SetTexture(0, m_envCube);
	const int w = (int)(m_sceneWidth * 0.45f);
	const int h = w / 2;
	for (int i = 0; i < 2; ++i)
	{
		D3DVIEWPORT8 vp = { (DWORD)(i * (w + 8)), 0, (DWORD)w, (DWORD)h, 0.0f, 1.0f };
		pDev->SetViewport(&vp);
		const float c0[4] = { i == 0 ? 0.0f : (mode > 1 ? 1.0f : 3.0f), 0.0f, 0.0f, 0.0f };
		pDev->SetPixelShaderConstant(0, c0, 1);
		drawFullscreenSM3(m_psEnvDebug, w, h);
	}
	pDev->SetTexture(0, nullptr);
	D3DVIEWPORT8 vpScene = { 0, 0, (DWORD)m_sceneWidth, (DWORD)m_sceneHeight, 0.0f, 1.0f };
	pDev->SetViewport(&vpScene);
}

// Metal / glass SSR at the AO split (after the opaque copy): MetalSSRPS replaces the cube reflection of reflective G-buffer
// pixels by the screen-space hit where one is found.
static const float SSR_THICKNESS = 6.0f;
static const float SSR_MAX_RAY_UV = 0.3f;
static const float SSR_FADE_START = 1500.0f;
static const float SSR_FADE_RANGE = 500.0f;
static const float SSR_ENV_MIP = 1.0f;

void W3DPostProcess::renderMetalSSR(IDirect3DSurface8 *sceneTarget, IDirect3DSurface8 *sceneDepth)
{
	if (!m_envValid || !m_envCube || !wantMetalSSR() || !getGBufferTexture() || !m_opaqueTexture)
		return;
	const EnvTune &t = getEnvTune();
	LPDIRECT3DDEVICE8 pDev = DX8Wrapper::_Get_D3D_Device8();
	const Vector4 &recon = SceneDepthClass::Get_Reconstruct();
	const float zfar = SceneDepthClass::Get_Far();

	DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
	for (int stage = 0; stage < 2; ++stage)
	{
		DX8Wrapper::Set_DX8_Texture_Stage_State(stage, D3DTSS_ADDRESSU, D3DTADDRESS_CLAMP);
		DX8Wrapper::Set_DX8_Texture_Stage_State(stage, D3DTSS_ADDRESSV, D3DTADDRESS_CLAMP);
		DX8Wrapper::Set_DX8_Texture_Stage_State(stage, D3DTSS_MINFILTER, stage == 1 ? D3DTEXF_LINEAR : D3DTEXF_POINT);
		DX8Wrapper::Set_DX8_Texture_Stage_State(stage, D3DTSS_MAGFILTER, stage == 1 ? D3DTEXF_LINEAR : D3DTEXF_POINT);
		DX8Wrapper::Set_DX8_Texture_Stage_State(stage, D3DTSS_MIPFILTER, D3DTEXF_NONE);
	}
	setCubeSampling(3);
	pDev->SetRenderTarget(sceneTarget, sceneDepth);
	D3DVIEWPORT8 vp = { 0, 0, (DWORD)m_sceneWidth, (DWORD)m_sceneHeight, 0.0f, 1.0f };
	pDev->SetViewport(&vp);
	pDev->SetTexture(0, SceneDepthClass::Peek_Texture());
	pDev->SetTexture(1, m_opaqueTexture);
	bindGBufferStage(2);
	pDev->SetTexture(3, m_envCube);
	const float c0[4] = { recon.X, recon.Y, recon.Z, recon.W };
	const float c1[4] = { zfar, t.ssrRay, SSR_THICKNESS, SSR_MAX_RAY_UV };
	const float c2[4] = { 1.0f / (float)m_sceneWidth, 1.0f / (float)m_sceneHeight, isHDRScene() ? 1.0f : 0.0f,
		(float)envFlag("GX_ENV_SSR_DEBUG", s_envSSRDebug) };
	const float c3[4] = { SSR_ENV_MIP, t.ssrStrength, SSR_FADE_START, 1.0f / SSR_FADE_RANGE };
	pDev->SetPixelShaderConstant(0, c0, 1);
	pDev->SetPixelShaderConstant(1, c1, 1);
	pDev->SetPixelShaderConstant(2, c2, 1);
	pDev->SetPixelShaderConstant(3, c3, 1);
	setGBufferConstants(4, 7);
	drawFullscreenSM3(m_psMetalSSR, m_sceneWidth, m_sceneHeight, false,
		D3DCOLORWRITEENABLE_RED | D3DCOLORWRITEENABLE_GREEN | D3DCOLORWRITEENABLE_BLUE);
	for (int stage = 0; stage < 4; ++stage)
		pDev->SetTexture(stage, nullptr);
	static bool s_logged = false;
	if (!s_logged)
	{
		s_logged = true;
		fprintf(stderr, "[POST_PROCESS] ModernReflections: metal / glass SSR active (HDR %d)\n", isHDRScene() ? 1 : 0);
	}
}

int W3DPostProcess_EnvDebugMode()
{
	return envFlag("GX_ENV_DEBUG", s_envDebug);
}
