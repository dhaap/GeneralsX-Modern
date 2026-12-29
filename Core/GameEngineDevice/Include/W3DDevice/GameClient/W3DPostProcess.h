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

// FILE: W3DPostProcess.h /////////////////////////////////////////////////////
// GeneralsX @feature fbraz3 08/10/2026 Post-processing pipeline manager for GeneralsX:
//              Offscreen scene color target management, bloom bright-pass
//              extraction & separable Gaussian blur, HDR tone mapping, and
//              FXAA edge antialiasing before UI rendering.
///////////////////////////////////////////////////////////////////////////////

#pragma once

#include "Common/SubsystemInterface.h"
#include "WW3D2/dx8wrapper.h"

class CameraClass;	// GeneralsX @feature dhaap 07/12/2026 ModernGBuffer
class SceneClass;	// GeneralsX @feature dhaap 07/12/2026 ModernReflections

class W3DPostProcess : public SubsystemInterface, public DX8_CleanupHook
{
public:
	W3DPostProcess();
	virtual ~W3DPostProcess();

	virtual void init() override;
	virtual void reset() override;
	virtual void update() override;

	// DX8_CleanupHook interface
	virtual void ReleaseResources() override { releaseResources(); }
	virtual void ReAcquireResources() override {}

	void releaseResources();
	bool reacquireResources();
	// GeneralsX @feature dhaap 08/12/2026 GXDevControl (GX_DEV=1 only): recreate the shaders after a hot reload
	void reloadShadersDev() { if (m_initialized) initShaders(); }
	void resetTemporalDev() { m_taaHistValid = false; }	// GeneralsX @feature dhaap 08/12/2026 GXDevControl: TAA restarts from the current frame

	void forgetHiddenPass() { m_taaHistValid = false; m_expSnap = true; }	// GeneralsX @perf dhaap 26/12/2026 a pass nobody sees must not reach the TAA history or the exposure

	// Called in W3DDisplay::draw() right before 3D world rendering begins
	bool beginScene();

	// Called in W3DDisplay::draw() right after drawViews(), before TheInGameUI->DRAW()
	bool endSceneAndApply();

	bool isPostProcessActive() const { return m_isSceneActive; }
	// GeneralsX @feature dhaap 29/12/2026 ModernEffekseer soft particles: the scene depth as z / w = a + b / d (R32F, scene size); null: none
	IDirect3DTexture8 *effekseerDepth(float a, float b);
	void renderParticleCannonInScene(bool beams);	// GeneralsX @feature dhaap 28/12/2026 ModernParticleCannon: under the particles (ground, light) / over them (beams)
	void renderAtmosphereInScene();	// GeneralsX @bugfix dhaap 26/12/2026 haze under the particles (RTS3DScene::Flush)

	// GeneralsX @feature dhaap 30/11/2026 ModernAO inside the scene: called by RTS3DScene::Flush right after the camera depth
	// prepass, i.e. after the opaque geometry and before water, translucent meshes, particles and smudges. Renders the AO
	// from depth only and multiplies AO x cavity onto the current (MSAA) scene target with a 2x modulate blend, so it never
	// reads the scene. False when skipped (GX_AO_DEBUG / GX_AO_POST=1 / failure): endSceneAndApply then composites in post.
	bool applySceneAOInScene();
	// GeneralsX @feature dhaap 30/11/2026 ModernContactShadows / ModernSSGI / ModernSSR also run from applySceneAOInScene (the
	// same split point): contact shadows join the AO multiply, the opaque scene is copied (SSGI + SSR) and the SSGI bounce is
	// added. True when any of them (or the AO) may want the split this frame.
	static bool wantsSceneSplit();
	// GeneralsX @feature dhaap 30/11/2026 ModernSSR: copy of the opaque lit scene taken at the split point of this frame's
	// scene (same size as the scene target / camera depth), null when there is none.
	IDirect3DTexture8 *getOpaqueSceneCopy() const { return m_opaqueCopyValid ? m_opaqueTexture : nullptr; }
	// GeneralsX @feature dhaap 30/11/2026 ModernBloom: called by RTS3DScene::Flush once the opaque world and the water are
	// drawn. Clears the scene target's alpha and turns on ShaderClass emissive capture, so the translucent meshes,
	// particles, tracers and beams that follow write the emissive mask into dest alpha (additive draws only). The capture
	// ends in endSceneAndApply, where the mask drives the bloom bright pass.
	void beginBloomCapture();

	// GeneralsX @feature dhaap 07/12/2026 ModernHDR: true while this frame's 3D scene renders into the RGBA16F linear-light
	// targets (the lighting shaders use their HDR_LINEAR variants, the grade pass tonemaps).
	bool isHDRScene() const { return m_isSceneActive && m_sceneHDR; }

	// GeneralsX @feature dhaap 07/12/2026 ModernGBuffer: G-buffer-lite. beginGBuffer (RTS3DScene::Render, before the
	// opaque world of the main scene) clears the RGBA16F normal target (MSAA like the scene target) and binds it as render target 1
	// through the D3D9 bridge; the MeshLit / TerrainSM3 *GBuf twins write normal / depth / class into it (GBufCommon.hlsli).
	// endGBuffer(true) (RTS3DScene::Flush at the AO split, before the camera depth prepass) unbinds it and resolves it into
	// m_gbufTexture; AO / cavity / contact shadows / SSGI / water SSR then read it. Off, failed, or interrupted (render to
	// texture while bound): no G-buffer this frame and every consumer keeps its depth-reconstructed normals.
	bool beginGBuffer(CameraClass &camera);
	void endGBuffer(bool resolve);
	IDirect3DTexture8 *getGBufferTexture() const { return m_gbufValid ? m_gbufTexture : nullptr; }
	// Consumer constants: (on, absolute depth tolerance (stored units), relative tolerance, lowest accepted class); all 0 when
	// this frame has no G-buffer (the shaders then run exactly their old path).
	void getGBufferParams(float out[4]) const;

	// GeneralsX @feature dhaap 07/12/2026 ModernReflections (W3DEnvProbe.cpp): per-map environment cube
	// captured from a probe above the view pivot (sky gradient + terrain + objects, one face per frame after the first
	// capture), GGX-prefiltered into roughness mips and handed to the MeshLitMat programs (s4, c51-c52); metal / glass SSR
	// pass at the AO split (G-buffer reflection weight). Call updateEnvProbe in the pre-render block (outside beginScene).
	void updateEnvProbe(SceneClass *scene, CameraClass *viewCamera);
	static bool isEnvCapturing();	// a capture face is rendering (RTS3DScene skips the sun shadow pass and particles)
	// GeneralsX @feature dhaap 08/12/2026 ModernSky: gradient sky + cloud layer behind the opaque world of the main view
	// (RTS3DScene::Flush at the opaque split, before water / translucent / particles); only where nothing was drawn.
	void renderModernSky(const CameraClass &camera);
	// GeneralsX @perf dhaap 27/12/2026 the sky is drawn at the next point where the scene target is bound anyway (with the
	// AO multiply after the depth prepass) instead of in a render pass of its own: one multisampled scene-target store +
	// load less per frame. Same draw, same place in the order of everything that reads or writes the scene colour.
	void setPendingSky(const CameraClass *camera);
	void flushPendingSky();

	// GeneralsX @feature dhaap 07/12/2026 ModernTAA (W3DTemporalAA.cpp): beginTAAFrame (RTS3DScene::Render, main scene, before the opaque
	// world) turns on the sub-pixel projection jitter; the accumulation runs at the AO split (applySceneAOInScene), which
	// also turns the jitter off for water / translucents / particles; endTAAFrame (after the scene's Flush) is the safety net.
	bool beginTAAFrame(CameraClass &camera);
	void endTAAFrame();

private:
	bool initShaders();
	void renderQuad(IDirect3DTexture8 *tex0, DWORD pixelShader, int width, int height,
	                IDirect3DTexture8 *tex1 = nullptr);
	void renderQuad4Tap(IDirect3DTexture8 *tex, DWORD pixelShader, int width, int height,
	                    float offsetU, float offsetV);
	// GeneralsX @feature dhaap 27/11/2026 SM3 (vs_3_0 + ps_3_0) color grading pass
	void renderColorGradeSM3(IDirect3DTexture8 *src);
	// GeneralsX @feature dhaap 30/11/2026 ModernAO: SSAO (half res) + bilateral upsample and depth cavity composite
	// (full res) from the SceneDepthClass camera depth prepass. False when skipped (src unchanged).
	bool renderSceneAO();
	// GeneralsX @feature dhaap 30/11/2026 shared by both ModernAO paths
	bool ensureAOTargets(bool needOut);
	void renderAOHalf();
	void drawFullscreenSM3(DWORD pixelShader, int width, int height, bool blend = false, DWORD writeMask = 0);	// GeneralsX @feature dhaap 30/11/2026 + blend, + colour write mask (0 = default)
	// GeneralsX @feature dhaap 30/11/2026 ModernContactShadows half-res pass into m_aoHalfSurface (G; all channels when !afterAO)
	void renderContactHalf(bool afterAO);
	// GeneralsX @feature dhaap 30/11/2026 ModernSSGI / ModernSSR resources (opaque copy, half-res bounce)
	bool ensureSplitTargets(D3DFORMAT format, bool needGI);
	// GeneralsX @perf dhaap 27/12/2026 split in two: the half-res march runs before the in-scene composites (ground blend,
	// weathering, metal SSR) so those and the SSGI composite share one render pass on the scene target
	void renderSSGIHalf();
	void renderSSGIComposite(IDirect3DSurface8 *sceneTarget, IDirect3DSurface8 *sceneDepth);
	// GeneralsX @feature dhaap 30/11/2026 ModernAtmosphere: aerial-perspective haze from the camera depth, blended onto target (the post chain's current
	// source surface, before the colour grade). False when skipped.
	bool applyAtmosphere(IDirect3DSurface8 *target, IDirect3DSurface8 *depth = nullptr, bool inScene = false);
	// GeneralsX @feature dhaap 08/12/2026 ModernHeightFog: low-ground reference of the map (heightmap percentiles, cached per map)
	void updateFogReference();
	// GeneralsX @feature dhaap 08/12/2026 ModernSunShafts: half-res scattering mask through the sun shadow map + directional blur composite onto target. False when skipped.
	bool applySunShafts(IDirect3DSurface8 *target);
	// GeneralsX @feature dhaap 08/12/2026 ModernLensFinish / ModernTiltShift: vignette + edge chromatic aberration (+ optional tilt-shift DoF)
	// from src into target as the last pass of the chain (the UI is drawn afterwards). False when skipped.
	bool renderLensFinish(IDirect3DTexture8 *src, IDirect3DSurface8 *target);
	// GeneralsX @feature dhaap 08/12/2026 ModernHeatHaze: half-res distortion mask from the W3DHeatHaze sources, then src -> m_hazeTexture with
	// offset UVs. Returns the new source texture, or src when skipped.
	IDirect3DTexture8 *applyHeatHaze(IDirect3DTexture8 *src);
	// GeneralsX @feature dhaap 27/12/2026 ModernMotionBlur (W3DMotionBlur.cpp): src -> m_mblurTexture, blurred along the camera reprojection
	// velocity and the screen velocity of fast objects. Returns src untouched when nothing moves fast enough (no pass), while
	// the game is paused / frozen and on the first frame after a camera cut.
	IDirect3DTexture8 *applyMotionBlur(IDirect3DTexture8 *src);
	void releaseMotionBlurTargets();
	void releaseHeatHazeTargets();
	// GeneralsX @feature dhaap 08/12/2026 ModernReadability: CAS sharpening + unit contour (ReadabilityPS) from the graded src into m_readTexture.
	// Returns the new source texture, or src when skipped.
	IDirect3DTexture8 *applyReadability(IDirect3DTexture8 *src);
	void releaseReadabilityTargets();
	// GeneralsX @feature dhaap 30/11/2026 ModernBloom: prefilter + down/up chain into m_mbTex[0] (half res). False when skipped.
	bool renderModernBloom();
	bool ensureModernBloomTargets();
	void releaseModernBloomTargets();
	// GeneralsX @feature dhaap 07/12/2026 ModernHDR: wanted scene format this frame (RGBA16F when ModernHDR is on and usable), auto exposure
	// (scene -> 64x64 log luminance -> 8x8 -> 1x1 adapted, GPU only) and the tonemap + grade pass.
	bool wantHDRScene() const;
	void selectSceneSet(bool classic);	// GeneralsX @feature dhaap 25/12/2026 GraphicsMaster: 8-bit scene targets for the classic view
	bool ensureExposureTargets();
	void releaseExposureTargets();
	bool renderExposure();
	void bindShroud(int stage);	// GeneralsX @bugfix dhaap 24/12/2026 fog of war for the haze / shafts / exposure passes
	void unbindShroud(int stage);
	void renderColorGradeHDR(IDirect3DTexture8 *src);
	void logExposure();

	// GeneralsX @feature dhaap 30/11/2026 ModernBloom resources (RGBA16F, A8R8G8B8 fallback)
	enum { MB_LEVELS = 5 };
	DWORD m_psBloomClear = 0;
	DWORD m_psBloomPrefilter = 0;
	DWORD m_psBloomDown = 0;
	DWORD m_psBloomUp = 0;
	IDirect3DTexture8 *m_mbTex[MB_LEVELS] = {};
	IDirect3DSurface8 *m_mbSurf[MB_LEVELS] = {};
	int m_mbW[MB_LEVELS] = {};
	int m_mbH[MB_LEVELS] = {};
	int m_mbLevels = 0;
	bool m_mbFailed = false;
	bool m_mbCaptured = false;		// this frame's scene alpha holds the emissive mask
	bool m_mbValid = false;			// m_mbTex[0] holds this frame's bloom

	// GeneralsX @feature dhaap 07/12/2026 ModernHDR resources / state
	DWORD m_psBloomPrefilterHDR = 0;
	DWORD m_psExposureLum = 0;
	DWORD m_psExposureReduce = 0;
	DWORD m_psExposureAdapt = 0;
	DWORD m_psColorGradeHDR = 0;
	enum { EXP_LUM_SIZE = 64, EXP_RED_SIZE = 8 };
	IDirect3DTexture8 *m_expLumTex = nullptr;
	IDirect3DSurface8 *m_expLumSurf = nullptr;
	IDirect3DTexture8 *m_expRedTex = nullptr;
	IDirect3DSurface8 *m_expRedSurf = nullptr;
	IDirect3DTexture8 *m_expTex[2] = {};
	IDirect3DSurface8 *m_expSurf[2] = {};
	int m_expCur = 0;				// m_expTex[m_expCur] holds the latest adapted exposure
	bool m_expFailed = false;
	bool m_expSnap = true;			// next adaptation jumps straight to the target (first frame / new targets)
	bool m_expValid = false;		// m_expTex[m_expCur] was written this frame
	double m_expLastTime = 0.0;		// seconds, steady clock, of the last adaptation
	bool m_sceneHDR = false;		// the scene targets of this resource set are RGBA16F
	bool m_hdrFailed = false;		// RGBA16F scene targets unavailable: stay on the 8-bit path for the session

	// GeneralsX @feature dhaap 07/12/2026 ModernGBuffer
	bool ensureGBufferTargets();
	void releaseGBufferTargets();
	void bindGBufferStage(int stage);						// G-buffer texture (or null) with point / clamp sampling
	void setGBufferConstants(int camReg, int paramReg);	// camera -> world rows at camReg (3, skipped if < 0), params at paramReg
	void renderGBufferDebug(int mode);

	// GeneralsX @feature dhaap 07/12/2026 ModernReflections (W3DEnvProbe.cpp)
	enum { ENV_SIZE = 64, ENV_LEVELS = 6 };
	bool ensureEnvTargets();
	void releaseEnvTargets();
	void computeEnvColors(float zenith[4], float horizon[4], float ground[4], float sunDir[4], float sunCol[4]) const;
	bool captureEnvFace(int face, SceneClass *scene);
	void prefilterEnv();
	void publishEnvMap();
	void renderEnvDebug(int mode);
	bool wantMetalSSR() const;
	void renderMetalSSR(IDirect3DSurface8 *sceneTarget, IDirect3DSurface8 *sceneDepth);
	DWORD m_psEnvSky = 0;
	DWORD m_psEnvPrefilter = 0;
	DWORD m_psEnvDebug = 0;
	DWORD m_psMetalSSR = 0;
	// GeneralsX @feature dhaap 10/12/2026 ModernWeather (W3DWeather.cpp): wet surfaces / puddles in the scene, rain streaks in post
	bool wantWeatherWet() const;
	void renderWeatherWet(IDirect3DSurface8 *sceneTarget, IDirect3DSurface8 *sceneDepth);
	bool applyWeatherRain(IDirect3DSurface8 *target);
	bool applyLightCones(IDirect3DSurface8 *target);	// GeneralsX @feature dhaap 11/12/2026 ModernLightCones (W3DLightCones.cpp)
	bool applyWeatherSand(IDirect3DSurface8 *target);
	bool wantWeatherSnow() const;
	void renderWeatherSnow(IDirect3DSurface8 *sceneTarget, IDirect3DSurface8 *sceneDepth);
	DWORD m_psWeatherSnow = 0;
	// GeneralsX @feature dhaap 10/12/2026 ModernGroundBlend (W3DGroundBlend.cpp): mesh bases blend into the terrain
	bool wantGroundBlend() const;
	void renderGroundBlend(IDirect3DSurface8 *sceneTarget, IDirect3DSurface8 *sceneDepth);
	DWORD m_psGroundBlend = 0;
	// GeneralsX @feature dhaap 10/12/2026 ModernWeathering (W3DWeathering.cpp): edge wear, crease grime, rain streaks
	bool wantWeathering() const;
	void renderWeathering(IDirect3DSurface8 *sceneTarget, IDirect3DSurface8 *sceneDepth);
	DWORD m_psWeathering = 0;
	// GeneralsX @feature dhaap 28/12/2026 ModernParticleCannon (W3DParticleCannonFX.cpp)
	bool wantParticleCannon(bool beams) const;
	void drawParticleCannonGround();
	void drawParticleCannonBeams();
	void drawCannonQuad(DWORD pixelShader, float x0, float y0, float x1, float y1, DWORD writeMask);
	DWORD m_psCannonGround = 0;
	DWORD m_psCannonBeam = 0;
	DWORD m_psCannonArc = 0;
	DWORD m_psEffekseerDepth = 0;	// GeneralsX @feature dhaap 29/12/2026 ModernEffekseer
	IDirect3DTexture8 *m_efkDepthTexture = nullptr;
	DWORD m_psWeatherSand = 0;
	DWORD m_psWeatherFlakes = 0;	// GeneralsX @feature dhaap 26/12/2026 falling snow
	DWORD m_psWeatherWet = 0;
	DWORD m_psWeatherRain = 0;
	DWORD m_psLightCones = 0;	// GeneralsX @feature dhaap 11/12/2026 ModernLightCones
	IDirect3DCubeTexture8 *m_envCaptureCube = nullptr;	// level 0 only, rendered by the capture
	IDirect3DCubeTexture8 *m_envCube = nullptr;			// prefiltered (ENV_LEVELS mips), sampled by MeshLitMat / the SSR pass
	IDirect3DSurface8 *m_envDepth = nullptr;
	CameraClass *m_envCamera = nullptr;
	int m_envFace = -1;				// next face of a capture in progress (-1 idle)
	bool m_envValid = false;		// m_envCube holds a complete prefiltered capture
	bool m_envFailed = false;		// cube targets unavailable: off for the session
	float m_envProbe[3] = {};		// position of the probe of m_envCube / of the capture in progress
	float m_envPending[3] = {};
	int m_envTimeOfDay = -1;
	const void *m_envMapId = nullptr;	// terrain map of the last capture (new map -> new capture)
	// GeneralsX @feature dhaap 07/12/2026 ModernTAA (W3DTemporalAA.cpp)
	bool ensureTAATargets(D3DFORMAT curFormat);
	void releaseTAATargets();
	bool resolveTAA(IDirect3DSurface8 *sceneTarget, IDirect3DSurface8 *sceneDepth);
	void endTAAJitter();
	DWORD m_psTAA = 0;
	DWORD m_psTAAOut = 0;
	IDirect3DTexture8 *m_taaCurTex = nullptr;		// resolved copy of the scene at the split (scene format)
	IDirect3DSurface8 *m_taaCurSurf = nullptr;
	IDirect3DTexture8 *m_taaHistTex[2] = {};		// RGBA16F history ping-pong, alpha = signed view depth
	IDirect3DSurface8 *m_taaHistSurf[2] = {};
	D3DFORMAT m_taaCurFormat = D3DFMT_UNKNOWN;
	int m_taaW = 0;
	int m_taaH = 0;
	int m_taaIndex = 0;							// m_taaHistTex[m_taaIndex] holds the latest history
	unsigned m_taaFrameIndex = 0;					// jitter phase
	bool m_taaFailed = false;
	bool m_taaHistValid = false;
	bool m_taaJitterActive = false;
	CameraClass *m_taaCamera = nullptr;
	float m_taaCurVP[16] = {};						// unjittered view-projection of this frame / the history's frame
	float m_taaPrevVP[16] = {};
	float m_taaViewport[4] = { 1.0f, 1.0f, 0.0f, 0.0f };	// camera viewport in the scene target (size, offset; fractions)
	DWORD m_psGBufDebug = 0;
	IDirect3DSurface8 *m_gbufMSAASurface = nullptr;	// render target 1 while the scene is MSAA
	IDirect3DTexture8 *m_gbufTexture = nullptr;		// resolved G-buffer (render target 1 itself without MSAA)
	IDirect3DSurface8 *m_gbufSurface = nullptr;
	int m_gbufSamples = -1;							// sample count m_gbufMSAASurface was created with
	bool m_gbufFailed = false;						// unsupported (no MRT / target creation failed): off for the session
	bool m_gbufBound = false;						// bound as RT1 right now
	bool m_gbufValid = false;						// m_gbufTexture holds this frame's opaque normals
	float m_gbufZFar = 1.0f;

	bool m_initialized;
	bool m_isSceneActive;

	int m_sceneWidth;
	int m_sceneHeight;
	int m_bloomWidth;
	int m_bloomHeight;

	IDirect3DTexture8 *m_sceneTexture;
	IDirect3DSurface8 *m_sceneSurface;
	IDirect3DSurface8 *m_sceneDepthSurface;

	IDirect3DTexture8 *m_bloomTexture[2];
	IDirect3DSurface8 *m_bloomSurface[2];

	IDirect3DTexture8 *m_compositeTexture;
	IDirect3DSurface8 *m_compositeSurface;

	IDirect3DSurface8 *m_savedRenderTarget;
	IDirect3DSurface8 *m_savedDepthBuffer;
	D3DVIEWPORT8 m_savedViewport;

	DWORD m_psCopy;
	DWORD m_psBloomExtract;
	DWORD m_psBloomBlur4Tap;
	DWORD m_psBloomComposite;
	DWORD m_psBloomCompositeHDR;
	DWORD m_psToneMapOnly;
	DWORD m_psFXAA;

	// GeneralsX @feature dhaap 27/11/2026 Shader Model 3 resources (0 when the device rejects SM3)
	DWORD m_vsFullscreenSM3;
	DWORD m_psColorGradeSM3;
	IDirect3DTexture8 *m_gradeTexture;
	IDirect3DSurface8 *m_gradeSurface;

	// GeneralsX @feature dhaap 30/11/2026 ModernAO resources (0 / null when unavailable)
	DWORD m_psSceneAO;
	DWORD m_psSceneAOComposite;
	DWORD m_psSceneAOMultiply;	// GeneralsX @feature dhaap 30/11/2026 in-scene AO multiply (applySceneAOInScene)
	bool m_airInScene;		// GeneralsX @bugfix dhaap 26/12/2026 this frame's haze is already in the scene, under the particles
	bool m_aoAppliedInScene;		// GeneralsX @feature dhaap 30/11/2026 this frame's AO already went into the scene target
	IDirect3DTexture8 *m_aoHalfTexture;
	IDirect3DSurface8 *m_aoHalfSurface;
	IDirect3DTexture8 *m_aoOutTexture;
	IDirect3DSurface8 *m_aoOutSurface;
	bool m_aoTargetsFailed;
	// GeneralsX @feature dhaap 30/11/2026 ModernContactShadows / ModernSSGI / ModernSSR resources
	DWORD m_psContactShadow;
	DWORD m_psSSGI;
	DWORD m_psSSGIComposite;
	IDirect3DTexture8 *m_opaqueTexture;
	IDirect3DSurface8 *m_opaqueSurface;
	IDirect3DTexture8 *m_giHalfTexture;
	IDirect3DSurface8 *m_giHalfSurface;
	bool m_opaqueCopyValid;
	const CameraClass *m_pendingSkyCamera;	// GeneralsX @perf dhaap 27/12/2026 setPendingSky
	unsigned m_pendingSkySRGBMask;
	bool m_splitTargetsFailed;
	// GeneralsX @feature dhaap 30/11/2026 ModernAtmosphere resources/state
	DWORD m_psAtmosphere;
	float m_atmRefHeight;		// smoothed terrain height under the camera pivot (haze height reference)
	bool m_atmRefValid;
	// GeneralsX @feature dhaap 08/12/2026 ModernHeightFog / ModernSunShafts resources/state
	DWORD m_psAtmosphereFog;
	DWORD m_psSky;	// GeneralsX @feature dhaap 08/12/2026 ModernSky
	DWORD m_psLensFinish;	// GeneralsX @feature dhaap 08/12/2026 ModernLensFinish / ModernTiltShift
	DWORD m_psLensFinishTilt;
	float m_tiltRefHeight;	// smoothed terrain height under the camera pivot (tilt-shift focus)
	bool m_tiltRefValid;
	DWORD m_psSunShaftsMask;
	DWORD m_psSunShafts;
	IDirect3DTexture8 *m_shaftTexture;
	IDirect3DSurface8 *m_shaftSurface;
	bool m_shaftTargetFailed;
	// GeneralsX @feature dhaap 08/12/2026 ModernHeatHaze resources
	DWORD m_psHeatHazeMask = 0;
	DWORD m_psHeatHaze = 0;
	IDirect3DTexture8 *m_hazeMaskTexture = nullptr;
	IDirect3DSurface8 *m_hazeMaskSurface = nullptr;
	IDirect3DTexture8 *m_hazeTexture = nullptr;
	IDirect3DSurface8 *m_hazeSurface = nullptr;
	D3DFORMAT m_hazeFormat = D3DFMT_UNKNOWN;
	bool m_hazeTargetFailed = false;
	// GeneralsX @feature dhaap 27/12/2026 ModernMotionBlur resources
	DWORD m_psMotionBlur = 0;
	IDirect3DTexture8 *m_mblurTexture = nullptr;
	IDirect3DSurface8 *m_mblurSurface = nullptr;
	D3DFORMAT m_mblurFormat = D3DFMT_UNKNOWN;
	bool m_mblurTargetFailed = false;
	// GeneralsX @feature dhaap 08/12/2026 ModernReadability resources
	DWORD m_psReadability = 0;
	IDirect3DTexture8 *m_readTexture = nullptr;
	IDirect3DSurface8 *m_readSurface = nullptr;
	D3DFORMAT m_readFormat = D3DFMT_UNKNOWN;
	bool m_readTargetFailed = false;
	const void *m_fogRefMap;	// heightmap the reference was computed for
	int m_fogRefW, m_fogRefH;
	float m_fogRefZ;		// world height of the fog reference (low ground)
	float m_fogScaleH;		// fog scale height (world units)

	// GeneralsX @feature dhaap 27/11/2026 Multisampled scene targets so device MSAA survives post-processing.
	// The scene renders into these and is resolved into m_sceneSurface before the post chain runs.
	void createMSAATargets(D3DFORMAT depthFormat);
	void releaseMSAATargets();
	IDirect3DSurface8 *m_msaaColorSurface;
	// GeneralsX @feature dhaap 25/12/2026 GraphicsMaster: the scene set of the other view (8-bit colour for classic next to the RGBA16F one of modern,
	// same depth). selectSceneSet() swaps it with m_sceneTexture / m_sceneSurface / m_msaaColorSurface.
	IDirect3DTexture8 *m_otherSceneTexture = nullptr;
	IDirect3DSurface8 *m_otherSceneSurface = nullptr;
	IDirect3DSurface8 *m_otherMsaaColorSurface = nullptr;
	bool m_classicSet = false;		// the classic set is the current one
	bool m_classicSetFailed = false;
	IDirect3DSurface8 *m_msaaDepthSurface;
	bool m_isSceneMSAA;          // current frame was rendered into the MSAA targets
	bool m_msaaResolveFailed;    // resolve unsupported by the device; stay on the non-MSAA path
};

extern W3DPostProcess *TheW3DPostProcess;

// GeneralsX @feature dhaap 09/12/2026 ModernReadability rim variant selector (comparison aid): 0 none, 1 E4 rim,
// 2 contrast-adaptive, 3 contrast + brightness adaptive (default, user pick 09/12/2026), 4 thin / weak, 5 dark contact edge, 6 fill light
// on units in dark surroundings (no outline). Initial value from env GX_RIM,
// switchable at run time with the GX_DEV command `rim <n>`.
int W3DPostProcess_GetRimVariant();
void W3DPostProcess_SetRimVariant(int variant);
void W3DPostProcess_ReleaseGroundBlend();
IDirect3DTexture8 *W3DPostProcess_TerrainHeight(float mapUV[4]);	// GeneralsX @feature dhaap 10/12/2026 ModernGroundBlend terrain texture (A = height byte) for other passes
IDirect3DTexture8 *W3DPostProcess_WaterMask(float mapUV[4]);	// GeneralsX @feature dhaap 10/12/2026 ModernWeathering: per-map water surface height, world xy -> uv in mapUV	// GeneralsX @feature dhaap 10/12/2026 ModernGroundBlend: drop the per-map terrain texture
