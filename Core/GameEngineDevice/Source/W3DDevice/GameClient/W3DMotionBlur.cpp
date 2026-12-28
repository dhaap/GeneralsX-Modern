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

// FILE: W3DMotionBlur.cpp ////////////////////////////////////////////////////
// GeneralsX @feature dhaap 27/12/2026 ModernMotionBlur: camera + fast-object motion blur for an RTS (restrained: the
// picture stays readable). One full-res pass (MotionBlurPS) on the linear HDR scene, after the heat haze and before the
// exposure / tonemap / grade; the UI is drawn after the post chain and is never blurred.
//  - Camera: the previous frame's camera (kept here, independent of ModernTAA) and the camera depth prepass give every pixel
//    its motion over the last frame. Blur length = that motion x the shutter: 180 degrees of the current frame time, the
//    exposure capped at 1/60 s (low frame rates do not smear more). A dead zone is taken off the length, so normal
//    scrolling stays sharp; only fast pans, rotations and zooms blur, up to a hard cap. The dead zone is a screen speed
//    (it scales with the exposure time), so the same scroll is sharp at 30 and at 144 fps.
//  - Objects: aircraft in the air, projectiles (missiles, shells) and other physics objects flying above the terrain
//    (debris) are followed by their drawn position (ModernMotion interpolation included). Their screen velocity relative to
//    the static world decides whether they streak; the shader blurs them along their own velocity and keeps them out of the
//    camera blur (an aircraft the camera follows stays sharp over a blurred ground). Ground units and buildings never
//    qualify.
//  - No pass at all (the source is returned untouched) when nothing moves fast enough, while the game is paused or the
//    GX_DEV freeze is on, on the first frame after a camera cut / a skipped frame, and without the depth prepass.
// Dev aids: GX_MOTIONBLUR=shutter,maxExposureMs,threshold,slope,cap,objThreshold,objSlope (lengths as fractions of the
// screen height; defaults 0.5, 16.7, 0.008, 1, 0.03, 0.0015, 1), GX_MOTIONBLUR_DEBUG=1 (velocity) / 2 (object
// zones), GX_MOTIONBLUR_LOG=1 (one line per second, plus every pass on / off change and camera cut).

#include "W3DDevice/GameClient/W3DPostProcess.h"
#include "W3DDevice/GameClient/W3DShaderBytecode.h"
#include "Common/GlobalData.h"
#include "Common/Geometry.h"
#include "Common/KindOf.h"
#include "GameClient/Drawable.h"
#include "GameClient/GameClient.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Object.h"
#include "GameLogic/Module/PhysicsUpdate.h"
#include "WW3D2/dx8wrapper.h"
#include "WW3D2/scenedepth.h"
#include "WW3D2/ww3d.h"
#include "WW3D2/gxdevshaders.h"
#include "WWMath/matrix3d.h"
#include "WWMath/vector3.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <algorithm>
#include <chrono>
#include <unordered_map>
#include <vector>

namespace
{
	const int MAX_OBJECTS = 16;				// MotionBlurPS MAX_OBJ
	const float CUT_FRACTION = 0.12f;		// a frame motion above this share of the screen height (at 60 fps; scaled by the frame time
											// below that, so 7 screen heights a second) is a camera cut / teleport: no blur
	const float OBJ_MAX_RADIUS = 0.12f;		// object disc radius cap (share of the screen height)
	const float OBJ_MIN_RADIUS_PX = 3.0f;
	const float PHYSICS_MIN_SPEED = 1.5f;	// world units per logic frame: slower airborne physics objects are not looked at

	struct Tune
	{
		float shutter = 0.5f;			// share of the frame time the shutter is open (0.5 = 180 degrees)
		float maxExposure = 1.0f / 60.0f;	// seconds
		float threshold = 0.008f;		// camera: blur length (x screen height, at 60 fps) taken off as a dead zone (normal scrolling stays
										// sharp); scaled with the exposure time, so it is a screen speed: 0.96 screen heights a second
		float slope = 1.0f;				// camera: growth of the blur past the threshold
		float cap = 0.03f;				// hard cap of the blur length (x screen height)
		float objThreshold = 0.0015f;	// objects: dead zone on the velocity relative to the static world
		float objSlope = 1.0f;
		int debug = 0;
		int log = 0;
	};

	const Tune &getTune()
	{
		static Tune t;
		static bool read = false;
		if (!read)
		{
			read = true;
			if (const char *env = getenv("GX_MOTIONBLUR"))
			{
				float ms = t.maxExposure * 1000.0f;
				sscanf(env, "%f,%f,%f,%f,%f,%f,%f", &t.shutter, &ms, &t.threshold, &t.slope, &t.cap, &t.objThreshold, &t.objSlope);
				t.maxExposure = ms * 0.001f;
			}
			if (const char *d = getenv("GX_MOTIONBLUR_DEBUG"))
				t.debug = atoi(d);
			if (const char *l = getenv("GX_MOTIONBLUR_LOG"))
				t.log = atoi(l);
		}
		return t;
	}

	// camera of one frame: camera -> world transform and the depth reconstruction (uv -> view ray)
	struct CamState
	{
		Matrix3D cam;
		float recon[4];
	};

	CamState s_prevCam;
	unsigned s_prevFrame = 0;		// WW3D frame count of s_prevCam
	bool s_prevValid = false;
	std::chrono::steady_clock::time_point s_prevTime;
	std::unordered_map<unsigned, Vector3> s_prevPos;	// drawable id -> drawn centre of the candidates of the last frame
	unsigned s_phase = 0;

	// world point -> pixel position and view depth; false behind the camera
	bool project(const CamState &c, const Vector3 &w, float W, float H, float &px, float &py, float &depth)
	{
		const Vector3 d = w - c.cam.Get_Translation();
		const float vx = c.cam[0][0] * d.X + c.cam[1][0] * d.Y + c.cam[2][0] * d.Z;
		const float vy = c.cam[0][1] * d.X + c.cam[1][1] * d.Y + c.cam[2][1] * d.Z;
		const float vz = c.cam[0][2] * d.X + c.cam[1][2] * d.Y + c.cam[2][2] * d.Z;
		depth = -vz;
		if (depth < 2.0f)
			return false;
		px = ((vx / depth - c.recon[1]) / c.recon[0]) * W;
		py = ((vy / depth - c.recon[3]) / c.recon[2]) * H;
		return true;
	}

	// world point seen at uv / view depth by camera c
	Vector3 unproject(const CamState &c, float u, float v, float depth)
	{
		const float vx = (u * c.recon[0] + c.recon[1]) * depth;
		const float vy = (v * c.recon[2] + c.recon[3]) * depth;
		const float vz = -depth;
		return Vector3(
			c.cam[0][0] * vx + c.cam[0][1] * vy + c.cam[0][2] * vz + c.cam[0][3],
			c.cam[1][0] * vx + c.cam[1][1] * vy + c.cam[1][2] * vz + c.cam[1][3],
			c.cam[2][0] * vx + c.cam[2][1] * vy + c.cam[2][2] * vz + c.cam[2][3]);
	}

	// blur length past a dead zone (MotionBlurPS CamVelocity)
	float deadZone(float len, float threshold, float slope)
	{
		return WWMath::Max(len - threshold, 0.0f) * slope;
	}

	// Largest motion (pixels over the last frame) of the static world at a 3x3 grid of screen points, each at the ground
	// plane z = 0 and at half that distance (hills, roofs, things in the air): a cheap stand-in for the depth buffer.
	float maxCameraMotion(const CamState &cur, const CamState &prev, float W, float H, float zfar)
	{
		float best = 0.0f;
		const Vector3 camPos = cur.cam.Get_Translation();
		for (int iy = 0; iy < 3; ++iy)
			for (int ix = 0; ix < 3; ++ix)
			{
				const float u = 0.1f + 0.4f * (float)ix;
				const float v = 0.1f + 0.4f * (float)iy;
				const Vector3 far1 = unproject(cur, u, v, 1.0f);
				const float dz = far1.Z - camPos.Z;		// world z change per unit of view depth
				float depth = zfar;
				if (dz < -1e-3f && camPos.Z > 0.0f)
					depth = WWMath::Min(camPos.Z / -dz, zfar);
				for (int k = 0; k < 2; ++k)
				{
					const float dk = WWMath::Max(depth * (k == 0 ? 1.0f : 0.5f), 4.0f);
					const Vector3 w = unproject(cur, u, v, dk);
					float px, py, pd;
					if (!project(prev, w, W, H, px, py, pd))
						return 1.0e9f;
					const float mx = u * W - px;
					const float my = v * H - py;
					best = WWMath::Max(best, sqrtf(mx * mx + my * my));
				}
			}
		return best;
	}

	struct BlurObject
	{
		float cx, cy, radius, depth;	// disc (pixels), view depth of the centre
		float vx, vy, depthTol, score;	// blur vector (pixels)
	};

	// Aircraft in the air, projectiles and airborne physics objects with their drawn centre; never structures, never things
	// on the ground. Fills cur (id -> centre) for the next frame.
	void collectObjects(const CamState &cur, const CamState &prev, bool history, float W, float H, float shutterScale,
		float cutLength, float camThreshold, float objThreshold, bool cameraBlur, std::unordered_map<unsigned, Vector3> &curPos, std::vector<BlurObject> &out)
	{
		if (TheGameClient == nullptr)
			return;
		const Tune &t = getTune();
		const float ppuK = W / fabsf(cur.recon[0]);
		for (Drawable *d = TheGameClient->firstDrawable(); d != nullptr; d = d->getNextDrawable())
		{
			Object *obj = d->getObject();
			if (obj == nullptr || d->isKindOf(KINDOF_STRUCTURE) || d->isDrawableEffectivelyHidden() || d->getFullyObscuredByShroud())
				continue;
			Bool candidate = d->isKindOf(KINDOF_PROJECTILE);
			if (!candidate && d->isKindOf(KINDOF_AIRCRAFT))
				candidate = obj->isSignificantlyAboveTerrain();
			if (!candidate)
			{
				const PhysicsBehavior *ph = obj->getPhysics();
				candidate = ph != nullptr && ph->getVelocityMagnitude() > PHYSICS_MIN_SPEED && obj->isSignificantlyAboveTerrain();
			}
			if (!candidate)
				continue;
			Coord3D pos = *d->getPosition();
			d->getMotionPosition(pos);	// the drawn (interpolated) position when ModernMotion moves it
			const GeometryInfo &geom = d->getDrawableGeometryInfo();
			const float radiusW = WWMath::Max(geom.getBoundingSphereRadius(), 1.0f);
			const Vector3 centre(pos.x, pos.y, pos.z + 0.5f * geom.getMaxHeightAbovePosition());
			const unsigned id = (unsigned)d->getID();
			curPos[id] = centre;
			if (!history)
				continue;
			const std::unordered_map<unsigned, Vector3>::const_iterator it = s_prevPos.find(id);
			if (it == s_prevPos.end())
				continue;	// first frame of this object: no velocity yet
			float cx, cy, cd, qx, qy, qd, sx, sy, sd;
			if (!project(cur, centre, W, H, cx, cy, cd) || !project(prev, it->second, W, H, qx, qy, qd) ||
				!project(prev, centre, W, H, sx, sy, sd))
				continue;
			const float radius = WWMath::Clamp(radiusW * ppuK / cd, OBJ_MIN_RADIUS_PX, OBJ_MAX_RADIUS * H);
			const float margin = radius + t.cap * H;
			if (cx < -margin || cy < -margin || cx > W + margin || cy > H + margin)
				continue;
			// screen motion over the frame: total, and the part that is the object's own (relative to the static world)
			const float tx = (cx - qx) * shutterScale, ty = (cy - qy) * shutterScale;
			const float ox = (sx - qx) * shutterScale, oy = (sy - qy) * shutterScale;
			const float total = sqrtf(tx * tx + ty * ty);
			const float own = sqrtf(ox * ox + oy * oy);
			if (total > cutLength * shutterScale)
				continue;	// teleported
			float len = WWMath::Max(deadZone(total, camThreshold, t.slope),
				WWMath::Min(deadZone(own, objThreshold, t.objSlope), total));
			len = WWMath::Min(len, t.cap * H);
			if (len < 0.5f && !cameraBlur)
				continue;	// sharp, and no camera blur it would have to be kept out of
			BlurObject o;
			o.cx = cx; o.cy = cy; o.radius = radius; o.depth = cd;
			const float k = total > 1e-3f ? len / total : 0.0f;
			o.vx = tx * k; o.vy = ty * k;
			o.depthTol = radiusW * 1.25f + 2.0f;
			o.score = (len + 1.0f) * radius;
			out.push_back(o);
		}
		if ((int)out.size() > MAX_OBJECTS)
		{
			std::partial_sort(out.begin(), out.begin() + MAX_OBJECTS, out.end(),
				[](const BlurObject &a, const BlurObject &b) { return a.score > b.score; });
			out.resize(MAX_OBJECTS);
		}
	}
}

void W3DPostProcess::releaseMotionBlurTargets()
{
	if (m_mblurSurface) { m_mblurSurface->Release(); m_mblurSurface = nullptr; }
	if (m_mblurTexture) { m_mblurTexture->Release(); m_mblurTexture = nullptr; }
	m_mblurFormat = D3DFMT_UNKNOWN;
	m_mblurTargetFailed = false;
	s_prevValid = false;
}

IDirect3DTexture8 *W3DPostProcess::applyMotionBlur(IDirect3DTexture8 *src)
{
	if (!src || !m_vsFullscreenSM3 || !m_psMotionBlur || m_mblurTargetFailed || !SceneDepthClass::Is_Valid() ||
		SceneDepthClass::Get_Width() != m_sceneWidth || SceneDepthClass::Get_Height() != m_sceneHeight)
	{
		s_prevValid = false;
		return src;
	}
	const Tune &t = getTune();
	const Vector4 &recon = SceneDepthClass::Get_Reconstruct();
	const float zfar = SceneDepthClass::Get_Far();
	const float W = (float)m_sceneWidth, H = (float)m_sceneHeight;
	if (fabsf(recon.X) < 1e-6f || fabsf(recon.Z) < 1e-6f || zfar <= 1.0f)
	{
		s_prevValid = false;
		return src;
	}

	// ---- this frame's camera; the previous one is usable only from the frame right before, while the game runs
	CamState cur;
	cur.cam = SceneDepthClass::Get_Camera_Transform();
	cur.recon[0] = recon.X; cur.recon[1] = recon.Y; cur.recon[2] = recon.Z; cur.recon[3] = recon.W;
	const std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now();
	const unsigned frame = WW3D::Get_Frame_Count();
	const float dt = (float)std::chrono::duration<double>(now - s_prevTime).count();
	const bool stopped = (TheGameLogic != nullptr && TheGameLogic->isGamePaused()) || GXDevShaders::Is_Frozen();
	bool history = s_prevValid && frame == s_prevFrame + 1 && dt > 0.0f && dt < 0.25f && !stopped;
	const CamState prev = s_prevCam;
	s_prevCam = cur;
	s_prevFrame = frame;
	s_prevTime = now;
	s_prevValid = true;

	// 180 degree shutter of the current frame time, the exposure capped (30 fps and 15 fps blur alike)
	const float shutterScale = WWMath::Min(t.shutter, t.maxExposure / WWMath::Max(dt, 1.0f / 480.0f));
	// dead zones in pixels of blur for this frame's exposure (the tuning values are lengths at 60 fps, 180 degrees)
	const float exposureScale = shutterScale * WWMath::Max(dt, 1.0f / 480.0f) * 120.0f;
	const float camThreshold = t.threshold * H * exposureScale;
	const float objThreshold = t.objThreshold * H * exposureScale;
	const float cutLength = CUT_FRACTION * H * WWMath::Max(dt * 60.0f, 1.0f);
	float camMotion = 0.0f;
	if (history)
	{
		camMotion = maxCameraMotion(cur, prev, W, H, zfar);
		if (camMotion > cutLength)
		{
			history = false;	// camera cut / teleport: this frame stays sharp
			if (t.log)
				fprintf(stderr, "[MOTIONBLUR] frame %u camera cut (motion %.0f px > %.0f): no blur\n", frame, camMotion, cutLength);
		}
	}
	// the probes can read low against the real depth (hills nearer than the z = 0 plane): start at 0.6 of the threshold
	const bool cameraBlur = history && camMotion * shutterScale > 0.6f * camThreshold;

	std::unordered_map<unsigned, Vector3> curPos;
	std::vector<BlurObject> objects;
	if (!stopped)
		collectObjects(cur, prev, history, W, H, shutterScale, cutLength, camThreshold, objThreshold, cameraBlur, curPos, objects);
	s_prevPos.swap(curPos);
	bool objectBlur = false;
	for (size_t i = 0; i < objects.size(); ++i)
		objectBlur = objectBlur || (objects[i].vx * objects[i].vx + objects[i].vy * objects[i].vy > 0.25f);

	if (t.log)
	{
		static std::chrono::steady_clock::time_point s_lastLog;
		static float s_peak = 0.0f;
		static int s_passes = 0, s_frames = 0;
		s_peak = WWMath::Max(s_peak, history ? camMotion * shutterScale : 0.0f);
		++s_frames;
		const bool pass = history && (cameraBlur || objectBlur);
		static bool s_wasPass = false;
		if (pass != s_wasPass)
			fprintf(stderr, "[MOTIONBLUR] frame %u pass %s (camera length %.1f px, threshold %.1f, objects %d, stopped %d)\n", frame,
				pass ? "on" : "off", camMotion * shutterScale, camThreshold, (int)objects.size(), stopped ? 1 : 0);
		s_wasPass = pass;
		if (pass)
			++s_passes;
		if (std::chrono::duration<double>(now - s_lastLog).count() >= 1.0)
		{
			s_lastLog = now;
			fprintf(stderr, "[MOTIONBLUR] frames %d passes %d peak camera length %.1f px (threshold %.1f, cap %.1f) dt %.1f ms scale %.2f objects %d\n",
				s_frames, s_passes, s_peak, camThreshold, t.cap * H, dt * 1000.0f, shutterScale, (int)objects.size());
			s_peak = 0.0f;
			s_passes = s_frames = 0;
		}
	}
	if (!history || (!cameraBlur && !objectBlur && t.debug <= 0))
		return src;

	// ---- target (format of the source: RGBA16F in the HDR chain)
	LPDIRECT3DDEVICE8 pDev = DX8Wrapper::_Get_D3D_Device8();
	D3DSURFACE_DESC srcDesc;
	if (!pDev || FAILED(src->GetLevelDesc(0, &srcDesc)))
		return src;
	if (m_mblurSurface && m_mblurFormat != srcDesc.Format)
	{
		m_mblurSurface->Release(); m_mblurSurface = nullptr;
		m_mblurTexture->Release(); m_mblurTexture = nullptr;
	}
	if (!m_mblurSurface)
	{
		HRESULT hr = pDev->CreateTexture(m_sceneWidth, m_sceneHeight, 1, D3DUSAGE_RENDERTARGET, srcDesc.Format, D3DPOOL_DEFAULT, &m_mblurTexture);
		if (SUCCEEDED(hr)) hr = m_mblurTexture->GetSurfaceLevel(0, &m_mblurSurface);
		if (FAILED(hr))
		{
			fprintf(stderr, "[POST_PROCESS] ModernMotionBlur target unavailable (hr=0x%08x)\n", (unsigned)hr);
			releaseMotionBlurTargets();
			m_mblurTargetFailed = true;
			return src;
		}
		m_mblurFormat = srcDesc.Format;
		fprintf(stderr, "[POST_PROCESS] ModernMotionBlur active (%dx%d, format %d)\n", m_sceneWidth, m_sceneHeight, (int)srcDesc.Format);
	}

	// ---- constants
	// current view position -> previous view position: prevCam^-1 x curCam (both rigid)
	float m[3][4];
	for (int i = 0; i < 3; ++i)
	{
		for (int j = 0; j < 3; ++j)
			m[i][j] = prev.cam[0][i] * cur.cam[0][j] + prev.cam[1][i] * cur.cam[1][j] + prev.cam[2][i] * cur.cam[2][j];
		m[i][3] = prev.cam[0][i] * (cur.cam[0][3] - prev.cam[0][3]) + prev.cam[1][i] * (cur.cam[1][3] - prev.cam[1][3]) +
			prev.cam[2][i] * (cur.cam[2][3] - prev.cam[2][3]);
	}
	float oc[2 * MAX_OBJECTS][4];
	memset(oc, 0, sizeof(oc));
	const float camReach = cameraBlur ? 0.5f * t.cap * H : 0.0f;
	float rect[4] = { W, H, 0.0f, 0.0f };
	for (size_t i = 0; i < objects.size(); ++i)
	{
		const BlurObject &o = objects[i];
		const float zone = o.radius + camReach;
		float *a = oc[2 * i];
		float *b = oc[2 * i + 1];
		a[0] = o.cx; a[1] = o.cy; a[2] = o.radius; a[3] = o.depth;
		b[0] = o.vx; b[1] = o.vy; b[2] = o.depthTol; b[3] = zone;
		const float ex = 0.5f * fabsf(o.vx) + zone, ey = 0.5f * fabsf(o.vy) + zone;
		rect[0] = WWMath::Min(rect[0], o.cx - ex); rect[1] = WWMath::Min(rect[1], o.cy - ey);
		rect[2] = WWMath::Max(rect[2], o.cx + ex); rect[3] = WWMath::Max(rect[3], o.cy + ey);
	}
	const float c0[4] = { 1.0f / W, 1.0f / H, W, H };
	const float c1[4] = { recon.X, recon.Y, recon.Z, recon.W };
	// camera blur off (objects only): a threshold no motion reaches
	const float c3[4] = { zfar, cameraBlur ? camThreshold : 1.0e6f, t.slope, t.cap * H };
	const float c7[4] = { shutterScale, (float)(s_phase++ % 64u), (float)objects.size(), (float)t.debug };
	float gp[4];
	getGBufferParams(gp);

	for (int st = 0; st < 3; ++st)
	{
		DX8Wrapper::Set_DX8_Texture_Stage_State(st, D3DTSS_ADDRESSU, D3DTADDRESS_CLAMP);
		DX8Wrapper::Set_DX8_Texture_Stage_State(st, D3DTSS_ADDRESSV, D3DTADDRESS_CLAMP);
		DX8Wrapper::Set_DX8_Texture_Stage_State(st, D3DTSS_MIPFILTER, D3DTEXF_NONE);
		const DWORD filter = (st == 0) ? D3DTEXF_LINEAR : D3DTEXF_POINT;	// colour taps between texels; depth / G-buffer exact
		DX8Wrapper::Set_DX8_Texture_Stage_State(st, D3DTSS_MINFILTER, filter);
		DX8Wrapper::Set_DX8_Texture_Stage_State(st, D3DTSS_MAGFILTER, filter);
	}
	pDev->SetRenderTarget(m_mblurSurface, nullptr);
	D3DVIEWPORT8 vp = { 0, 0, (DWORD)m_sceneWidth, (DWORD)m_sceneHeight, 0.0f, 1.0f };
	pDev->SetViewport(&vp);
	pDev->SetTexture(0, src);
	pDev->SetTexture(1, SceneDepthClass::Peek_Texture());
	pDev->SetTexture(2, getGBufferTexture());
	pDev->SetPixelShaderConstant(0, c0, 1);
	pDev->SetPixelShaderConstant(1, c1, 1);
	pDev->SetPixelShaderConstant(2, prev.recon, 1);
	pDev->SetPixelShaderConstant(3, c3, 1);
	pDev->SetPixelShaderConstant(4, &m[0][0], 3);
	pDev->SetPixelShaderConstant(7, c7, 1);
	pDev->SetPixelShaderConstant(8, gp, 1);
	pDev->SetPixelShaderConstant(9, rect, 1);
	pDev->SetPixelShaderConstant(10, &oc[0][0], 2 * MAX_OBJECTS);
	drawFullscreenSM3(m_psMotionBlur, m_sceneWidth, m_sceneHeight, false);
	for (int st = 0; st < 3; ++st)
		pDev->SetTexture(st, nullptr);
	DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_MINFILTER, D3DTEXF_POINT);
	DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_MAGFILTER, D3DTEXF_POINT);
	return m_mblurTexture;
}
