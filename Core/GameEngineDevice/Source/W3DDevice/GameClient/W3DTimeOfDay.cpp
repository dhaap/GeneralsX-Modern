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

// FILE: W3DTimeOfDay.cpp /////////////////////////////////////////////////////
// GeneralsX @feature dhaap 08/12/2026 ModernTimeOfDay, see W3DTimeOfDay.h.

#include "W3DDevice/GameClient/W3DTimeOfDay.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <algorithm>

#include "Common/GameType.h"
#include "Common/GlobalData.h"
#include "Common/KindOf.h"
#include "GameClient/Drawable.h"
#include "Common/ThingTemplate.h"
#include "GameClient/GameClient.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Object.h"
#include "GameLogic/Module/PhysicsUpdate.h"
#include "W3DDevice/GameClient/W3DDynamicLight.h"
#include "W3DDevice/GameClient/W3DScene.h"
#include "WW3D2/camera.h"
#include "WW3D2/colourtune.h"
#include "WW3D2/shaderprogram.h"
#include "WW3D2/sunshadowmap.h"
#include "WW3D2/dx8renderer.h"
#include "WW3D2/ww3d.h"
#include "WWMath/sphere.h"
#include "W3DDevice/GameClient/W3DLightCones.h"	// GeneralsX @feature dhaap 11/12/2026 ModernLightCones
#include "W3DDevice/GameClient/Module/W3DModelDraw.h"	// GeneralsX @bugfix dhaap 12/12/2026 lamp positions

namespace
{
	// ---- tuning (GX_TOD=nightGrade,windows,headlights,exposureNight,stars) ----------------------------------
	float s_nightGrade = 0.5f;		///< strength of the cool night look in the HDR grade
	float s_windows = 2.0f;			///< night window emissive (x the lit texel colour, linear)
	float s_headlights = 1.0f;		///< headlight intensity scale
	float s_expNight = -0.55f;		///< exposure reference shift at night (EV, negative = darker)
	float s_stars = 0.5f;			///< star strength in the night sky
	bool s_lampFromModel = getenv("GX_HEADLAMP_BOX") == nullptr;	///< dev: GX_HEADLAMP_BOX=1 restores the geometry-box placement
	int s_lampLog = getenv("GX_HEADLAMP_LOG") ? 1 : 0;
	int s_lampLogged = 0;

	const float HEAD_AHEAD = 12.0f;		///< light sits this far beyond the vehicle's front
	const float HEAD_LIFT = 5.0f;
	const float HEAD_RANGE = 48.0f;
	const float HEAD_DIFFUSE = 0.95f;
	const float HEAD_AMBIENT = 0.10f;
	const float HEAD_GLOW = 0.35f;
	const float HEAD_MIN_SPEED = 0.05f;	///< world units per logic frame
	const float HEAD_HOLD_S = 2.5f;		///< stays on this long after the vehicle stopped
	const float HEAD_FADE_S = 0.6f;
	const float HEAD_MAX_CAMERA_DIST = 1300.0f;
	const Vector3 HEAD_COLOR(1.0f, 0.90f, 0.72f);
	// GeneralsX @bugfix dhaap 12/12/2026 lamp cones (GX_HEADLAMP=range,tan,tilt,gain,lensAhead overrides)
	float HEAD_CONE_RANGE = 70.0f;
	float HEAD_CONE_TAN = 0.22f;
	float HEAD_CONE_TILT = -0.42f;
	float HEAD_CONE_GAIN = 0.32f;
	float HEAD_LENS_AHEAD = 2.0f;
	const float HEAD_LAMP_RADIUS = 0.8f;
	struct HeadLampEnv { HeadLampEnv() { if (const char *e = getenv("GX_HEADLAMP")) sscanf(e, "%f,%f,%f,%f,%f", &HEAD_CONE_RANGE, &HEAD_CONE_TAN, &HEAD_CONE_TILT, &HEAD_CONE_GAIN, &HEAD_LENS_AHEAD); } } s_headLampEnv;

	struct HeadSlot
	{
		W3DDynamicLight *light;
		DrawableID id;
		Vector3 pos;
		float fade;
		float idle;		///< seconds without movement
		bool wanted;
		Vector3 apex;	///< GeneralsX @feature dhaap 11/12/2026 ModernLightCones
		Vector3 apex2;	///< GeneralsX @bugfix dhaap 12/12/2026 second lamp
		int numLamps;
		Vector3 axis;
		float lamp;
	};

	HeadSlot s_heads[W3DTimeOfDay::MAX_HEADLIGHTS];
	bool s_active = false;
	bool s_haveState = false;
	float s_night = 0.0f, s_dusk = 0.0f;
	UnsignedInt s_lastMs = 0;
	bool s_logged = false;

	void readEnv()
	{
		static bool s_read = false;
		if (s_read)
			return;
		s_read = true;
		if (const char *e = getenv("GX_TOD"))
			sscanf(e, "%f,%f,%f,%f,%f", &s_nightGrade, &s_windows, &s_headlights, &s_expNight, &s_stars);
	}

	float luma(const Vector3 &c) { return 0.30f * c.X + 0.59f * c.Y + 0.11f * c.Z; }
	Vector3 withLuma(const Vector3 &c, float l)
	{
		const float l0 = luma(c);
		return (l0 > 1e-4f) ? c * (l / l0) : Vector3(l, l, l);
	}
	Vector3 mix(const Vector3 &a, const Vector3 &b, float t) { return a * (1.0f - t) + b * t; }
	Vector3 mul(const Vector3 &a, const Vector3 &b) { return Vector3(a.X * b.X, a.Y * b.Y, a.Z * b.Z); }

	void releaseLight(W3DDynamicLight *&light)
	{
		if (light)
		{
			light->setEnabled(false);
			light->Release_Ref();
			light = nullptr;
		}
	}

	void releaseHeadlights()
	{
		for (Int i = 0; i < W3DTimeOfDay::MAX_HEADLIGHTS; ++i)
		{
			releaseLight(s_heads[i].light);
			s_heads[i].fade = 0.0f;
			s_heads[i].id = INVALID_DRAWABLE_ID;
		}
	}

	struct HeadCandidate
	{
		Drawable *draw;
		Vector3 pos;
		float dist2;
		bool moving;
		Vector3 apex;	// GeneralsX @feature dhaap 11/12/2026 ModernLightCones: lamp point / beam axis / lamp half width
		Vector3 axis;
		float lamp;
		Vector3 apex2;	// GeneralsX @bugfix dhaap 12/12/2026 second lamp; numLamps 0 = no lamp meshes (no cone)
		int numLamps;
	};

	// ---- headlights: moving ground vehicles near the camera get a warm point light just ahead of their front ----
	void updateHeadlights(RTS3DScene *scene, CameraClass *camera, float strength, float dt)
	{
		if (strength <= 0.01f || TheGameClient == nullptr)
		{
			releaseHeadlights();
			return;
		}
		const Vector3 camPos = camera->Get_Position();
		const float maxDist2 = HEAD_MAX_CAMERA_DIST * HEAD_MAX_CAMERA_DIST;
		HeadCandidate cands[64];
		Int numCands = 0;
		for (Drawable *d = TheGameClient->firstDrawable(); d != nullptr && numCands < 64; d = d->getNextDrawable())
		{
			if (!d->isKindOf(KINDOF_VEHICLE) || d->isKindOf(KINDOF_AIRCRAFT))
				continue;
			const Object *obj = d->getObject();
			if (obj == nullptr || obj->isEffectivelyDead() || obj->isSignificantlyAboveTerrain() || obj->getLayer() != LAYER_GROUND)
				continue;
			if (d->isDrawableEffectivelyHidden() || d->getFullyObscuredByShroud() || d->getStealthLook() == STEALTHLOOK_INVISIBLE)
				continue;
			PhysicsBehavior *physics = const_cast<Object *>(obj)->getPhysics();
			if (physics == nullptr)
				continue;
			const Coord3D *vel = physics->getVelocity();
			const bool moving = sqrtf(vel->x * vel->x + vel->y * vel->y) >= HEAD_MIN_SPEED;
			const Coord3D *p = d->getPosition();
			const float angle = d->getOrientation();
			const float ahead = obj->getGeometryInfo().getMajorRadius() + HEAD_AHEAD;
			const Vector3 pos(p->x + cosf(angle) * ahead, p->y + sinf(angle) * ahead, p->z + HEAD_LIFT);
			const float dist2 = (pos - camPos).Length2();
			if (dist2 > maxDist2 || camera->Cull_Sphere(SphereClass(pos, HEAD_RANGE)))
				continue;
			// a vehicle that already owns a slot stays a candidate while it waits (lights stay on for a moment)
			bool owned = false;
			for (Int s = 0; s < W3DTimeOfDay::MAX_HEADLIGHTS && !owned; ++s)
				owned = s_heads[s].light != nullptr && s_heads[s].id == d->getID() && s_heads[s].idle < HEAD_HOLD_S;
			if (!moving && !owned)
				continue;
			HeadCandidate &c = cands[numCands++];
			c.draw = d; c.pos = pos; c.dist2 = dist2; c.moving = moving;
			{
				const float front = obj->getGeometryInfo().getMajorRadius();
				c.apex.Set(p->x + cosf(angle) * front, p->y + sinf(angle) * front, p->z + 3.0f);
				c.axis.Set(cosf(angle), sinf(angle), -0.14f);
				c.axis.Normalize();
				c.lamp = 0.4f * obj->getGeometryInfo().getMinorRadius();
			}
			// GeneralsX @bugfix dhaap 12/12/2026 (user report: headlights in the wrong place on the model, worst on night maps)
			// The beam and the light came from the geometry box (front edge, 3 units up), which misses the lamps on most models
			// (the box is padded; lamps sit higher or lower, cabs are not at the box front) while the stock HEADLIGHT beam meshes
			// shown on night maps start at the real lamps. Use those meshes when the model has them: the cone starts at the lamp,
			// the point light lands HEAD_AHEAD beyond it along the lamp axis. Models without them keep the box placement.
			c.apex2 = c.apex;
			c.numLamps = s_lampFromModel ? 0 : 1;
			if (s_lampFromModel)
			{
				for (DrawModule **dm = d->getDrawModules(); dm && *dm; ++dm)
				{
					const W3DModelDraw *md = dynamic_cast<const W3DModelDraw *>(*dm);
					Vector3 lamps[2], dir;
					Int n = 0;
					if (md == nullptr || !md->getHeadlightLamps(lamps, n, dir))
						continue;
					Vector3 flat(dir.X, dir.Y, 0.0f);
					if (flat.Length2() < 0.25f)	// a beam mesh pointing up or down says nothing about the road ahead
						break;
					flat.Normalize();
					const Vector3 mid = (n == 2) ? (lamps[0] + lamps[1]) * 0.5f : lamps[0];
					static const ThingTemplate *s_lastLogged = nullptr;
					if (s_lampLog > 0 && s_lampLogged < 40 && d->getTemplate() != s_lastLogged)
					{
						++s_lampLogged;
						s_lastLogged = d->getTemplate();
						fprintf(stderr, "[HEADLAMP] %s lamps %d box (%.1f %.1f %.1f) mid (%.1f %.1f %.1f) spread %.1f\n", d->getTemplate()->getName().str(), n,
							c.apex.X - p->x, c.apex.Y - p->y, c.apex.Z - p->z, mid.X - p->x, mid.Y - p->y, mid.Z - p->z, n == 2 ? (lamps[0] - lamps[1]).Length() : 0.0f);
					}
					// the cone starts just past the lens so its glow does not wash over the bonnet
					const Vector3 nudge = flat * HEAD_LENS_AHEAD;
					c.apex = lamps[0] + nudge;
					c.apex2 = (n == 2 ? lamps[1] : lamps[0]) + nudge;
					c.numLamps = n;
					c.axis.Set(flat.X, flat.Y, HEAD_CONE_TILT);
					c.axis.Normalize();
					c.lamp = HEAD_LAMP_RADIUS;
					c.pos.Set(mid.X + flat.X * HEAD_AHEAD, mid.Y + flat.Y * HEAD_AHEAD, p->z + HEAD_LIFT);
					break;
				}
			}
		}
		std::sort(cands, cands + numCands, [](const HeadCandidate &a, const HeadCandidate &b) { return a.dist2 < b.dist2; });
		if (numCands > W3DTimeOfDay::MAX_HEADLIGHTS)
			numCands = W3DTimeOfDay::MAX_HEADLIGHTS;

		for (Int s = 0; s < W3DTimeOfDay::MAX_HEADLIGHTS; ++s)
			s_heads[s].wanted = false;
		bool placed[64] = {};
		// keep slots on the same vehicle
		for (Int k = 0; k < numCands; ++k)
			for (Int s = 0; s < W3DTimeOfDay::MAX_HEADLIGHTS; ++s)
				if (s_heads[s].light != nullptr && s_heads[s].id == cands[k].draw->getID())
				{
					HeadSlot &h = s_heads[s];
					h.wanted = true;
					h.pos = cands[k].pos;
					h.apex = cands[k].apex; h.axis = cands[k].axis; h.lamp = cands[k].lamp; h.apex2 = cands[k].apex2; h.numLamps = cands[k].numLamps;
					h.idle = cands[k].moving ? 0.0f : h.idle + dt;
					placed[k] = true;
					break;
				}
		for (Int k = 0; k < numCands; ++k)
		{
			if (placed[k] || !cands[k].moving)
				continue;
			Int pick = -1;
			float pickFade = 2.0f;
			for (Int s = 0; s < W3DTimeOfDay::MAX_HEADLIGHTS; ++s)
			{
				if (s_heads[s].wanted)
					continue;
				const float f = s_heads[s].light ? s_heads[s].fade : -1.0f;
				if (f < pickFade) { pickFade = f; pick = s; }
			}
			if (pick < 0)
				break;
			HeadSlot &h = s_heads[pick];
			if (h.light == nullptr)
			{
				h.light = scene->getADynamicLight();
				if (h.light == nullptr)
					break;
				h.light->Add_Ref();
			}
			h.wanted = true;
			h.id = cands[k].draw->getID();
			h.pos = cands[k].pos;
			h.apex = cands[k].apex; h.axis = cands[k].axis; h.lamp = cands[k].lamp; h.apex2 = cands[k].apex2; h.numLamps = cands[k].numLamps;
			h.fade = 0.0f;
			h.idle = 0.0f;
		}
		for (Int s = 0; s < W3DTimeOfDay::MAX_HEADLIGHTS; ++s)
		{
			HeadSlot &h = s_heads[s];
			if (h.light == nullptr)
				continue;
			const bool on = h.wanted && h.idle < HEAD_HOLD_S;
			h.fade += (on ? dt : -dt) / HEAD_FADE_S;
			if (h.fade <= 0.0f && !on)
			{
				releaseLight(h.light);
				h.fade = 0.0f;
				h.id = INVALID_DRAWABLE_ID;
				continue;
			}
			h.fade = std::min(1.0f, std::max(0.0f, h.fade));
			const float e = h.fade * strength * s_headlights;
			h.light->setEnabled(true);
			h.light->Set_Position(h.pos);
			h.light->Set_Far_Attenuation_Range(HEAD_RANGE * 0.2f, HEAD_RANGE);
			h.light->Set_Ambient(HEAD_COLOR * (e * HEAD_AMBIENT));
			h.light->Set_Diffuse(HEAD_COLOR * (e * HEAD_DIFFUSE));
			h.light->setExternalGlow(HEAD_COLOR, e * HEAD_GLOW);
			// GeneralsX @feature dhaap 11/12/2026 ModernLightCones: the beam as a volumetric cone (no-op unless on)
			// GeneralsX @bugfix dhaap 12/12/2026 one shorter, dimmer cone per lamp from the model's lamps, aimed down at the road;
			// vehicles without HEADLIGHT meshes (tanks) keep only the soft point light (GX_HEADLAMP_BOX=1: the old single box cone)
			if (h.numLamps > 0)
			{
				const bool box = !s_lampFromModel;
				const float range = box ? 150.0f : HEAD_CONE_RANGE;
				const float tanHalf = box ? 0.36f : HEAD_CONE_TAN;
				const Vector3 col = Vector3(1.0f, 0.95f, 0.86f) * (e * W3DLightCones::headIntensity() * (box ? 1.0f : HEAD_CONE_GAIN));	// whiter than the warm point light
				W3DLightCones::add(W3DLightCones::KIND_HEADLIGHT, h.apex, h.axis, range, tanHalf, h.lamp, col);
				if (h.numLamps == 2)
					W3DLightCones::add(W3DLightCones::KIND_HEADLIGHT, h.apex2, h.axis, range, tanHalf, h.lamp, col);
			}
		}
	}
}

bool W3DTimeOfDay::isActive() { return s_active; }
float W3DTimeOfDay::night() { return s_active ? s_night : 0.0f; }
float W3DTimeOfDay::dusk() { return s_active ? s_dusk : 0.0f; }

void W3DTimeOfDay::reset()
{
	releaseHeadlights();
	s_haveState = false;
}

void W3DTimeOfDay::update(RTS3DScene *scene, CameraClass *camera)
{
	const bool want = scene != nullptr && camera != nullptr && TheGlobalData != nullptr && TheGlobalData->isModernTimeOfDay()
		&& !TheGlobalData->m_headless;
	if (!want)
	{
		if (s_active)
		{
			releaseHeadlights();
			DX8MeshRendererClass::Set_Night_Windows(0.0f);
		}
		s_active = false;
		return;
	}
	readEnv();
	s_active = true;

	const UnsignedInt nowMs = WW3D::Get_Sync_Time();
	float dt = s_haveState ? (float)(nowMs - s_lastMs) * 0.001f : 0.0f;
	if (dt < 0.0f || dt > 0.25f)
		dt = 0.0f;
	s_lastMs = nowMs;

	const TimeOfDay tod = TheGlobalData->m_timeOfDay;
	const float nightT = (tod == TIME_OF_DAY_NIGHT) ? 1.0f : 0.0f;
	const float duskT = (tod == TIME_OF_DAY_EVENING) ? 1.0f : (tod == TIME_OF_DAY_MORNING) ? 0.5f : 0.0f;
	if (!s_haveState)
	{
		s_night = nightT;
		s_dusk = duskT;
		s_haveState = true;
	}
	else
	{
		const float step = dt * 0.5f;	// ~2 s when a script switches the time of day
		s_night += std::max(-step, std::min(step, nightT - s_night));
		s_dusk += std::max(-step, std::min(step, duskT - s_dusk));
	}

	// windows: only the night models use night textures, so this follows the NIGHT model condition by itself
	DX8MeshRendererClass::Set_Night_Windows(s_windows * s_night);
	// headlights: full at night, a little in the evening
	updateHeadlights(scene, camera, s_night + 0.3f * (tod == TIME_OF_DAY_EVENING ? s_dusk : 0.0f), dt);

	if (!s_logged)
	{
		s_logged = true;
		fprintf(stderr, "[TIME_OF_DAY] active: tod %d night %.2f dusk %.2f (grade %.2f windows %.2f headlights %.2f exposure %.2f stars %.2f)\n",
			(int)tod, s_night, s_dusk, s_nightGrade, s_windows, s_headlights, s_expNight, s_stars);
	}
	static Int s_log = -1;
	static UnsignedInt s_lastLog = 0;
	if (s_log < 0) { const char *e = getenv("GX_TOD_LOG"); s_log = (e && *e) ? atoi(e) : 0; }
	if (s_log && nowMs - s_lastLog > 2000)
	{
		s_lastLog = nowMs;
		Int n = 0;
		for (Int s = 0; s < MAX_HEADLIGHTS; ++s) n += s_heads[s].light ? 1 : 0;
		fprintf(stderr, "[TIME_OF_DAY] night %.2f dusk %.2f headlights %d\n", s_night, s_dusk, n);
	}
}

void W3DTimeOfDay::shapeHaze(Vector3 &haze, Vector3 &sunTint)
{
	if (!s_active)
		return;
	// dusk: warmer air, a stronger orange forward scatter toward the low sun
	if (s_dusk > 0.0f)
	{
		haze = mix(haze, mul(haze, Vector3(1.08f, 0.98f, 0.88f)), s_dusk);
		sunTint = mix(sunTint, mul(sunTint, Vector3(1.20f, 0.95f, 0.70f)), s_dusk);
	}
	// night: moonlit air, a deep cool blue at (a little below) the map's night luminance; the moon scatter is pale and weak
	if (s_night > 0.0f)
	{
		const float l = std::max(luma(haze) * 0.85f, 0.035f);
		haze = mix(haze, withLuma(Vector3(0.50f, 0.64f, 1.0f), l), s_night);
		sunTint = mix(sunTint, withLuma(Vector3(0.78f, 0.86f, 1.0f), luma(sunTint) * 0.5f), s_night);
	}
}

void W3DTimeOfDay::shapeSky(Vector3 &zenith, const Vector3 &horizon, Vector3 &sunCol, float &halo, float &glow,
	Vector3 &cloudLit, Vector3 &cloudDark, float &stars)
{
	stars = 0.0f;
	if (!s_active)
		return;
	if (s_dusk > 0.0f)
	{
		// golden hour: a wider, warmer glow toward the sun and warm-lit cloud tops
		glow *= 1.0f + 0.7f * s_dusk;
		sunCol = mix(sunCol, withLuma(mul(sunCol, Vector3(1.15f, 0.82f, 0.55f)), luma(sunCol) * 1.15f), s_dusk);
		cloudLit = mix(cloudLit, withLuma(mul(cloudLit, Vector3(1.12f, 0.92f, 0.78f)), luma(cloudLit)), 0.6f * s_dusk);
	}
	if (s_night > 0.0f)
	{
		// moonlit sky: deep blue zenith, a small pale moon halo instead of the sun glow, grey-blue clouds, stars
		const float lh = luma(horizon);
		zenith = mix(zenith, withLuma(Vector3(0.12f, 0.20f, 0.46f), lh * 0.55f), s_night);
		sunCol = mix(sunCol, withLuma(Vector3(0.75f, 0.84f, 1.0f), std::max(lh * 1.6f, 0.12f)), s_night);
		halo = halo * (1.0f - s_night) + 0.6f * s_night;
		glow = glow * (1.0f - s_night) + 0.04f * s_night;
		const Vector3 moonCloud = withLuma(Vector3(0.56f, 0.63f, 0.80f), lh * 1.15f);
		cloudLit = mix(cloudLit, moonCloud, s_night);
		cloudDark = mix(cloudDark, moonCloud * 0.55f, s_night);
		stars = s_stars * s_night;
	}
}

float W3DTimeOfDay::shaftScale()
{
	if (!s_active)
		return 1.0f;
	return (1.0f + 0.3f * s_dusk) * (1.0f - 0.85f * s_night);
}

float W3DTimeOfDay::cloudShadowScale()
{
	if (!s_active)
		return 1.0f;
	// low evening sun: longer, softer cloud shade; moonlight: faint
	return (1.0f - 0.15f * s_dusk) * (1.0f - 0.55f * s_night);
}

// GeneralsX @feature dhaap 25/12/2026 the stock lights add up in gamma space and clamp at 1, so bright flat ground gets an almost
// neutral light. The HDR shaders decode each light (which about doubles its tint) and do not clamp: snow turned yellow by day and
// everything blue at night. Channel factors that give the modern light of flat open ground the colour of the stock one.
void W3DTimeOfDay::matchLightTint()
{
	Vector3 k(1.0f, 1.0f, 1.0f), kSky(1.0f, 1.0f, 1.0f);
	const float amount = ColourTune::get().lightTint, split = ColourTune::get().lightSplit;
	if (TheGlobalData != nullptr && amount > 0.0f && ShaderProgramClass::Is_HDR_Linear())
	{
		const Vector3 sunScale = SunShadowMapClass::Get_Clear_Sun_Scale(), ambScale = SunShadowMapClass::Get_Clear_Ambient_Scale();
		float stock[3], modern[3], part[2][3];	// part: sun, sky light (ambient + fill lights)
		const auto lin = [](float c) { return c <= 0.04045f ? std::max(c, 0.0f) / 12.92f : powf((c + 0.055f) / 1.055f, 2.4f); };
		for (Int c = 0; c < 3; ++c)
		{
			const auto ch = [c](const RGBColor &v) { return c == 0 ? v.red : (c == 1 ? v.green : v.blue); };
			float sum = 0.0f;
			part[0][c] = part[1][c] = 0.0f;
			for (Int i = 0; i < TheGlobalData->m_numGlobalLights && i < MAX_GLOBAL_LIGHTS; ++i)
			{
				const Coord3D &p = TheGlobalData->m_terrainLightPos[i];
				const float len = sqrtf(p.x * p.x + p.y * p.y + p.z * p.z);
				const float ndl = len > 1e-4f ? std::max(0.0f, -p.z / len) : 0.0f;
				const float a = ch(TheGlobalData->m_terrainAmbient[i]), d = ch(TheGlobalData->m_terrainDiffuse[i]);
				sum += a + d * ndl;
				part[1][c] += lin(a) * ambScale[c];
				part[i == 0 ? 0 : 1][c] += lin(d) * ndl * (i == 0 ? sunScale[c] : ambScale[c]);
			}
			stock[c] = lin(std::min(sum, 1.0f));
			modern[c] = part[0][c] + part[1][c];
		}
		const float ls = 0.2126f * stock[0] + 0.7152f * stock[1] + 0.0722f * stock[2];
		const float lm = 0.2126f * modern[0] + 0.7152f * modern[1] + 0.0722f * modern[2];
		if (ls > 1e-4f && lm > 1e-4f)
		{
			// limits: a red evening light (stock 0.26 0.13 0.12 of Forgotten Forest) must not turn dirt and cliffs to rust
			static const float LO[3] = { 0.75f, 0.85f, 0.85f }, HI[3] = { 1.2f, 1.15f, 1.5f };
			for (Int c = 0; c < 3; ++c)
				k[c] = 1.0f + amount * (std::min(HI[c], std::max(LO[c], (stock[c] / ls) / std::max(modern[c] / lm, 1e-3f))) - 1.0f);
			// the sun is warmer and the sky light cooler than their sum: one factor for both leaves shaded dents violet on snow
			const float target[3] = { modern[0] * k.X, modern[1] * k.Y, modern[2] * k.Z };
			const auto luma = [](const float *v) { return 0.2126f * v[0] + 0.7152f * v[1] + 0.0722f * v[2]; };
			const float lt = luma(target), lp[2] = { luma(part[0]), luma(part[1]) };
			kSky = k;
			for (Int p = 0; p < 2 && split > 0.0f && amount > 0.0f; ++p)
				for (Int c = 0; c < 3 && lp[p] > 1e-4f; ++c)
				{
					const float own = std::min(2.0f, std::max(0.5f, (target[c] / lt) / std::max(part[p][c] / lp[p], 1e-3f)));
					float &v = p == 0 ? k[c] : kSky[c];
					v += split * (own - v);
				}
		}
		static Vector3 s_last(0.0f, 0.0f, 0.0f);
		if ((s_last - k).Length2() > 1e-3f)
		{
			s_last = k;
			fprintf(stderr, "[COLOUR] sun tint %.2f %.2f %.2f, sky tint %.2f %.2f %.2f (stock %.2f %.2f %.2f, modern %.2f %.2f %.2f)\n", k.X, k.Y, k.Z, kSky.X, kSky.Y, kSky.Z, stock[0], stock[1], stock[2], modern[0], modern[1], modern[2]);
		}
	}
	SunShadowMapClass::Set_Light_Tint(k, kSky);
}

void W3DTimeOfDay::exposure(float &refLogAdd, float &rangeUpAdd)
{
	refLogAdd = 0.0f;
	rangeUpAdd = 0.0f;
	if (!s_active)
		return;
	// keep night a night (the auto exposure would lift it toward day), evening slightly lower key
	refLogAdd = s_expNight * s_night - 0.2f * s_dusk;
	rangeUpAdd = 0.0f;
}

void W3DTimeOfDay::grade(float lift[4], float gain[4], float nightP[4], float nightTint[4])
{
	nightP[0] = nightP[1] = nightP[2] = nightP[3] = 0.0f;
	nightTint[0] = nightTint[1] = nightTint[2] = 1.0f;
	nightTint[3] = 0.0f;
	if (!s_active)
		return;
	if (s_dusk > 0.0f)
	{
		gain[0] *= 1.0f + 0.035f * s_dusk;
		gain[1] *= 1.0f - 0.005f * s_dusk;
		gain[2] *= 1.0f - 0.06f * s_dusk;
	}
	if (s_night > 0.0f)
	{
		// moonlit shadows stay readable: a slightly raised cool black level
		lift[0] += 0.004f * s_night;
		lift[1] += 0.010f * s_night;
		lift[2] += 0.022f * s_night;
		nightP[0] = s_nightGrade * s_night * ColourTune::get().nightGrade;
		nightP[1] = 0.05f;	// linear luminance where the colour starts to come back ...
		nightP[2] = 0.30f;	// ... fully coloured (head / window lights, fire keep their warmth)
		const Vector3 tint = withLuma(mix(Vector3(1.0f, 1.0f, 1.0f), Vector3(0.66f, 0.84f, 1.30f), ColourTune::get().nightBlue), 1.0f);
		nightTint[0] = tint.X;
		nightTint[1] = tint.Y;
		nightTint[2] = tint.Z;
	}
}
