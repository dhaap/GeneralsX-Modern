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

// GeneralsX @feature dhaap 07/12/2026 ModernTAA: temporal antialiasing of the opaque world.
//  - beginTAAFrame (RTS3DScene::Render, main scene, before the opaque world): remembers the unjittered camera matrices and
//    turns on a Halton (2,3) sub-pixel projection jitter (DX8Wrapper::Set_Projection_Jitter), so the opaque world, the
//    G-buffer and the camera depth prepass are all rendered with the same offset.
//  - resolveTAA (applySceneAOInScene, after AO / contact shadows / metal SSR / SSGI): resolved copy of the scene -> TAAPS
//    (reprojection + clip + rejections, TAAPS.ps_3_0.hlsl) into the history ping-pong (RGBA16F, alpha = signed view depth)
//    -> TAAOutPS (light sharpen) back into the (MSAA) scene target. Then the jitter is turned off and the camera re-applied,
//    so water, translucent meshes, particles and the UI are drawn unjittered on top of the stable image.
//  - endTAAFrame (after the scene's Flush): safety net (jitter off when the split did not run; no history next frame).
// Dev aids: GX_TAA_DISABLE=1, GX_TAA_DEBUG=1 (rejection mask) / 2 (motion), GX_TAA=currentWeight,clippedWeight,clipGamma,
// depthRelTol,depthAbsTol,sharpen,jitterScale (defaults 0.1, 0.35, 1.25, 0.012, 1.5, 0.6, 0.75).

#include "W3DDevice/GameClient/W3DPostProcess.h"
#include "W3DDevice/GameClient/W3DShaderBytecode.h"
#include "Common/GlobalData.h"
#include "WW3D2/dx8wrapper.h"
#include "WW3D2/camera.h"
#include "WW3D2/scenedepth.h"
#include "WW3D2/shader.h"
#include "WWMath/matrix4.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "WW3D2/gxdevshaders.h"	// GeneralsX @feature dhaap 08/12/2026 GXDevControl freeze

namespace
{
	struct TAATune
	{
		float curWeight = 0.1f;		// share of the current frame in the blend (history converges over ~10 frames)
		float clipWeight = 0.35f;	// share when the history was clipped far outside the neighbourhood
		float clipGamma = 1.25f;	// variance box half size in standard deviations
		float depthRel = 0.012f;	// depth rejection: relative tolerance of the expected previous view depth
		float depthAbs = 1.5f;		// + absolute tolerance (world units)
		float sharpen = 0.6f;		// TAAOutPS unsharp amount (counters the 1 px box of the jitter accumulation)
		float jitter = 0.75f;		// jitter scale (1 = +-0.5 px; 0.75 keeps textures crisper)
	};

	const TAATune &getTAATune()
	{
		static TAATune t;
		static bool read = false;
		if (!read)
		{
			read = true;
			const char *env = getenv("GX_TAA");
			if (env && *env)
			{
				float v[7] = { t.curWeight, t.clipWeight, t.clipGamma, t.depthRel, t.depthAbs, t.sharpen, t.jitter };
				const char *p = env;
				for (int i = 0; i < 7 && p && *p; ++i)
				{
					char *end = nullptr;
					const float f = strtof(p, &end);
					if (end != p)
						v[i] = f;
					p = end ? strchr(end, ',') : nullptr;
					if (p)
						++p;
				}
				t.curWeight = v[0]; t.clipWeight = v[1]; t.clipGamma = v[2]; t.depthRel = v[3]; t.depthAbs = v[4];
				t.sharpen = v[5]; t.jitter = v[6];
			}
			fprintf(stderr, "[POST_PROCESS] ModernTAA tuning: current %.2f, clipped %.2f, gamma %.2f, depth %.3f + %.1f, sharpen %.2f, jitter %.2f\n",
				t.curWeight, t.clipWeight, t.clipGamma, t.depthRel, t.depthAbs, t.sharpen, t.jitter);
		}
		return t;
	}

	int getEnvIntOnce(const char *name, int &cache)
	{
		if (cache == -10000)
		{
			const char *env = getenv(name);
			cache = (env && *env) ? atoi(env) : 0;
		}
		return cache;
	}

	float halton(int index, int base)
	{
		float f = 1.0f, r = 0.0f;
		while (index > 0)
		{
			f /= (float)base;
			r += f * (float)(index % base);
			index /= base;
		}
		return r;
	}

	void storeMatrix(float out[16], const Matrix4x4 &m)
	{
		for (int r = 0; r < 4; ++r)
			for (int c = 0; c < 4; ++c)
				out[r * 4 + c] = m[r][c];
	}

	Matrix4x4 loadMatrix(const float in[16])
	{
		Matrix4x4 m;
		for (int r = 0; r < 4; ++r)
			for (int c = 0; c < 4; ++c)
				m[r][c] = in[r * 4 + c];
		return m;
	}
}

bool W3DPostProcess::ensureTAATargets(D3DFORMAT curFormat)
{
	if (m_taaFailed)
		return false;
	LPDIRECT3DDEVICE8 pDev = DX8Wrapper::_Get_D3D_Device8();
	if (m_taaCurSurf && (m_taaW != m_sceneWidth || m_taaH != m_sceneHeight || m_taaCurFormat != curFormat))
		releaseTAATargets();
	if (m_taaCurSurf)
		return true;
	HRESULT hr = pDev->CreateTexture(m_sceneWidth, m_sceneHeight, 1, D3DUSAGE_RENDERTARGET, curFormat, D3DPOOL_DEFAULT, &m_taaCurTex);
	if (SUCCEEDED(hr)) hr = m_taaCurTex->GetSurfaceLevel(0, &m_taaCurSurf);
	for (int i = 0; i < 2 && SUCCEEDED(hr); ++i)
	{
		hr = pDev->CreateTexture(m_sceneWidth, m_sceneHeight, 1, D3DUSAGE_RENDERTARGET, (D3DFORMAT)113 /* A16B16G16R16F */,
			D3DPOOL_DEFAULT, &m_taaHistTex[i]);
		if (SUCCEEDED(hr)) hr = m_taaHistTex[i]->GetSurfaceLevel(0, &m_taaHistSurf[i]);
	}
	if (FAILED(hr))
	{
		fprintf(stderr, "[POST_PROCESS] ModernTAA targets unavailable (hr=0x%08x); off for the session\n", (unsigned)hr);
		releaseTAATargets();
		m_taaFailed = true;
		return false;
	}
	m_taaW = m_sceneWidth;
	m_taaH = m_sceneHeight;
	m_taaCurFormat = curFormat;
	m_taaHistValid = false;
	fprintf(stderr, "[POST_PROCESS] ModernTAA targets %dx%d (history RGBA16F)\n", m_sceneWidth, m_sceneHeight);
	return true;
}

void W3DPostProcess::releaseTAATargets()
{
	if (m_taaCurSurf) { m_taaCurSurf->Release(); m_taaCurSurf = nullptr; }
	if (m_taaCurTex) { m_taaCurTex->Release(); m_taaCurTex = nullptr; }
	for (int i = 0; i < 2; ++i)
	{
		if (m_taaHistSurf[i]) { m_taaHistSurf[i]->Release(); m_taaHistSurf[i] = nullptr; }
		if (m_taaHistTex[i]) { m_taaHistTex[i]->Release(); m_taaHistTex[i] = nullptr; }
	}
	m_taaHistValid = false;
}

bool W3DPostProcess::beginTAAFrame(CameraClass &camera)
{
	m_taaJitterActive = false;
	m_taaCamera = nullptr;
	if (!m_isSceneActive || m_taaFailed || !TheGlobalData || !TheGlobalData->isModernTAA() || !m_vsFullscreenSM3 ||
		!m_psTAA || !m_psTAAOut || !DX8Wrapper::Supports_SM3() || isEnvCapturing() || ShaderClass::Is_Backface_Culling_Inverted() ||
		!TheGlobalData->isSceneDepthNeeded())
	{
		m_taaHistValid = false;
		return false;
	}
	static int s_disable = -10000;
	if (getEnvIntOnce("GX_TAA_DISABLE", s_disable) != 0)
	{
		m_taaHistValid = false;
		return false;
	}
	LPDIRECT3DDEVICE8 pDev = DX8Wrapper::_Get_D3D_Device8();
	IDirect3DSurface8 *rt = nullptr;
	if (!pDev || FAILED(pDev->GetRenderTarget(&rt)) || !rt)
	{
		m_taaHistValid = false;
		return false;
	}
	IDirect3DSurface8 *expected = m_isSceneMSAA ? m_msaaColorSurface : m_sceneSurface;
	rt->Release();
	if (rt != expected)
	{
		m_taaHistValid = false;
		return false;
	}

	// unjittered camera of this frame (reprojection reference for the next one)
	DX8Wrapper::Set_Projection_Jitter(0.0f, 0.0f);
	camera.Apply();
	Matrix4x4 view, proj;
	DX8Wrapper::Get_Transform(D3DTS_VIEW, view);
	DX8Wrapper::Get_Transform(D3DTS_PROJECTION, proj);
	storeMatrix(m_taaCurVP, proj * view);
	D3DVIEWPORT8 vp;
	pDev->GetViewport(&vp);
	m_taaViewport[0] = (float)vp.Width / (float)WWMath::Max(m_sceneWidth, 1);
	m_taaViewport[1] = (float)vp.Height / (float)WWMath::Max(m_sceneHeight, 1);
	m_taaViewport[2] = (float)vp.X / (float)WWMath::Max(m_sceneWidth, 1);
	m_taaViewport[3] = (float)vp.Y / (float)WWMath::Max(m_sceneHeight, 1);

	const TAATune &t = getTAATune();
	const int phase = (int)(m_taaFrameIndex % 8u) + 1;
	if (!GXDevShaders::Is_Frozen())	// GeneralsX @feature dhaap 08/12/2026 GXDevControl freeze: jitter holds (converged history)
		++m_taaFrameIndex;
	const float jx = (halton(phase, 2) - 0.5f) * t.jitter;
	const float jy = (halton(phase, 3) - 0.5f) * t.jitter;
	DX8Wrapper::Set_Projection_Jitter(jx * 2.0f / (float)WWMath::Max((int)vp.Width, 1),
		-jy * 2.0f / (float)WWMath::Max((int)vp.Height, 1));
	camera.Apply();
	m_taaCamera = &camera;
	m_taaJitterActive = true;
	return true;
}

void W3DPostProcess::endTAAJitter()
{
	if (!m_taaJitterActive)
		return;
	m_taaJitterActive = false;
	DX8Wrapper::Set_Projection_Jitter(0.0f, 0.0f);
	if (m_taaCamera)
		m_taaCamera->Apply();
}

void W3DPostProcess::endTAAFrame()
{
	if (m_taaJitterActive)
	{
		endTAAJitter();
		m_taaHistValid = false;	// the split did not run: no consistent history
	}
	m_taaCamera = nullptr;
}

// At the AO split, scene target bound (sceneTarget / sceneDepth), after AO / contact shadows / metal SSR / SSGI.
bool W3DPostProcess::resolveTAA(IDirect3DSurface8 *sceneTarget, IDirect3DSurface8 *sceneDepth)
{
	if (!m_taaJitterActive || !SceneDepthClass::Is_Valid())
		return false;
	D3DSURFACE_DESC desc;
	if (FAILED(sceneTarget->GetDesc(&desc)) || !ensureTAATargets(desc.Format))
		return false;
	LPDIRECT3DDEVICE8 pDev = DX8Wrapper::_Get_D3D_Device8();
	if (FAILED(pDev->CopyRects(sceneTarget, nullptr, 0, m_taaCurSurf, nullptr)))
	{
		fprintf(stderr, "[POST_PROCESS] ModernTAA: scene resolve failed; off for the session\n");
		m_taaFailed = true;
		releaseTAATargets();
		return false;
	}
	const TAATune &t = getTAATune();
	static int s_debug = -10000;
	const int debug = getEnvIntOnce("GX_TAA_DEBUG", s_debug);

	// current view position -> previous (unjittered) clip: prevVP x camera-to-world of this frame
	const Matrix4x4 prevVP = loadMatrix(m_taaPrevVP);
	const Matrix4x4 camToWorld(SceneDepthClass::Get_Camera_Transform());
	const Matrix4x4 M = prevVP * camToWorld;
	const Vector4 &recon = SceneDepthClass::Get_Reconstruct();
	const float zfar = SceneDepthClass::Get_Far();

	const int src = m_taaIndex;
	const int dst = 1 - m_taaIndex;

	for (int stage = 0; stage < 4; ++stage)
	{
		DX8Wrapper::Set_DX8_Texture_Stage_State(stage, D3DTSS_ADDRESSU, D3DTADDRESS_CLAMP);
		DX8Wrapper::Set_DX8_Texture_Stage_State(stage, D3DTSS_ADDRESSV, D3DTADDRESS_CLAMP);
		DX8Wrapper::Set_DX8_Texture_Stage_State(stage, D3DTSS_MINFILTER, stage == 1 ? D3DTEXF_LINEAR : D3DTEXF_POINT);
		DX8Wrapper::Set_DX8_Texture_Stage_State(stage, D3DTSS_MAGFILTER, stage == 1 ? D3DTEXF_LINEAR : D3DTEXF_POINT);
		DX8Wrapper::Set_DX8_Texture_Stage_State(stage, D3DTSS_MIPFILTER, D3DTEXF_NONE);
	}
	pDev->SetRenderTarget(m_taaHistSurf[dst], nullptr);
	D3DVIEWPORT8 vp = {0, 0, (DWORD)m_sceneWidth, (DWORD)m_sceneHeight, 0.0f, 1.0f};
	pDev->SetViewport(&vp);
	pDev->SetTexture(0, m_taaCurTex);
	pDev->SetTexture(1, m_taaHistTex[src]);
	pDev->SetTexture(2, SceneDepthClass::Peek_Texture());
	pDev->SetTexture(3, getGBufferTexture());
	const float c0[4] = { 1.0f / (float)m_sceneWidth, 1.0f / (float)m_sceneHeight, (float)m_sceneWidth, (float)m_sceneHeight };
	const float c1[4] = { recon.X, recon.Y, recon.Z, recon.W };
	const float c2[4] = { zfar, m_taaHistValid ? 1.0f : 0.0f, t.curWeight, t.clipWeight };
	float c3[16];
	for (int r = 0; r < 4; ++r)
		for (int c = 0; c < 4; ++c)
			c3[r * 4 + c] = M[r][c];
	const float c7[4] = { t.depthRel, t.depthAbs, t.clipGamma, (float)debug };
	float gp[4];
	getGBufferParams(gp);
	pDev->SetPixelShaderConstant(0, c0, 1);
	pDev->SetPixelShaderConstant(1, c1, 1);
	pDev->SetPixelShaderConstant(2, c2, 1);
	pDev->SetPixelShaderConstant(3, c3, 4);
	pDev->SetPixelShaderConstant(7, c7, 1);
	pDev->SetPixelShaderConstant(8, gp, 1);
	pDev->SetPixelShaderConstant(9, m_taaViewport, 1);
	drawFullscreenSM3(m_psTAA, m_sceneWidth, m_sceneHeight);

	// back into the scene target (all MSAA samples get the accumulated colour; destination alpha untouched)
	pDev->SetRenderTarget(sceneTarget, sceneDepth);
	pDev->SetViewport(&vp);
	pDev->SetTexture(0, m_taaHistTex[dst]);
	for (int stage = 1; stage < 4; ++stage)
		pDev->SetTexture(stage, nullptr);
	const float k0[4] = { 1.0f / (float)m_sceneWidth, 1.0f / (float)m_sceneHeight, debug ? 0.0f : t.sharpen, 0.0f };
	pDev->SetPixelShaderConstant(0, k0, 1);
	drawFullscreenSM3(m_psTAAOut, m_sceneWidth, m_sceneHeight, false,
		D3DCOLORWRITEENABLE_RED | D3DCOLORWRITEENABLE_GREEN | D3DCOLORWRITEENABLE_BLUE);
	pDev->SetTexture(0, nullptr);

	m_taaIndex = dst;
	m_taaHistValid = true;
	memcpy(m_taaPrevVP, m_taaCurVP, sizeof(m_taaPrevVP));
	static bool s_logged = false;
	if (!s_logged)
	{
		s_logged = true;
		fprintf(stderr, "[POST_PROCESS] ModernTAA active (%dx%d, scene format %d, G-buffer class rejection %d)\n",
			m_sceneWidth, m_sceneHeight, (int)desc.Format, gp[0] > 0.5f ? 1 : 0);
	}
	return true;
}
