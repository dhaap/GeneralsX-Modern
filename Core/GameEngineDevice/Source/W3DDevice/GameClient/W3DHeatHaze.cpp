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
// FILE: W3DHeatHaze.cpp //////////////////////////////////////////////////////
// GeneralsX @feature dhaap 08/12/2026 ModernHeatHaze, see W3DHeatHaze.h.

#include "W3DDevice/GameClient/W3DHeatHaze.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <algorithm>
#include <unordered_map>

#include "Common/GameType.h"
#include "Common/GlobalData.h"
#include "GameClient/ParticleSys.h"
// GeneralsX @feature dhaap 10/12/2026 ModernHeatHaze engine heat on ground vehicles
#include "Common/Geometry.h"
#include "Common/KindOf.h"
#include "GameClient/Drawable.h"
#include "GameClient/GameClient.h"
#include "GameLogic/Object.h"
#include "GameLogic/Module/PhysicsUpdate.h"
#include "W3DDevice/GameClient/W3DFireLights.h"
#include "WW3D2/camera.h"
#include "WW3D2/ww3d.h"
#include "WWMath/sphere.h"
#include "WW3D2/gxdevshaders.h"	// GeneralsX @feature dhaap 08/12/2026 GXDevControl freeze

namespace
{
	// ---- tuning (world units; the pass converts to pixels with the projected size) ----------------
	const float FIRE_MERGE_DIST = 30.0f;
	const float FIRE_MATCH_DIST = 30.0f;
	const float FIRE_FADE_IN_S = 0.6f;
	const float FIRE_FADE_OUT_S = 0.8f;
	const float FIRE_MIN_RADIUS = 9.0f;
	const float FIRE_MAX_RADIUS = 30.0f;
	const float FIRE_RADIUS_PER_SQRT = 1.6f;
	const float FIRE_HEIGHT_SCALE = 3.0f;		///< column height / radius
	const float FIRE_AMP = 0.9f;
	const float FIRE_AMP_PER_SQRT = 0.07f;
	const float FIRE_MAX_AMP = 1.6f;
	const float FIRE_BASE_LIFT = 2.0f;
	const float EXHAUST_RADIUS = 4.0f;
	const float EXHAUST_HEIGHT = 12.0f;
	const float EXHAUST_AMP = 0.7f;
	const float EXHAUST_MERGE_DIST = 6.0f;
	const int MAX_EXHAUSTS = 6;
	// GeneralsX @feature dhaap 10/12/2026 engine heat on every ground vehicle: hot while driving, hottest just after
	// stopping (held), then cooling to nothing at idle. Column over the rear top of the hull (engine deck).
	const int MAX_ENGINES = 24;
	const float ENGINE_MIN_SPEED = 0.15f;	///< units per logic frame
	const float ENGINE_HEAT_UP_S = 0.8f;
	const float ENGINE_HOLD_S = 1.5f;		///< full heat kept after stopping
	const float ENGINE_COOL_S = 4.0f;
	const float ENGINE_FORGET_MS = 3000.0f;	///< drop a track not seen for this long
	const float BURST_MIN_LIGHT_RADIUS = 60.0f;
	const float BURST_RADIUS_SCALE = 0.3f;		///< column radius / light radius
	const float BURST_AMP = 1.8f;				///< at light radius 85 (ordinary hits)
	const float BURST_MAX_AMP = 3.0f;
	const unsigned int BURST_BASE_MS = 900;
	const float BURST_MS_PER_RADIUS = 5.0f;
	const float RING_MIN_RADIUS = 40.0f;
	const float RING_BAND_POS = 0.82f;		///< band radius / front radius
	const float RING_WIDTH = 0.11f;			///< band half width / final ring radius
	const float RING_AMP = 0.45f;			///< x the ring's own wave displacement
	const float RING_ACTIVE = 0.7f;			///< fraction of the wave time the band lives
	const float MAX_CAMERA_DIST = 1500.0f;
	const float FADE_START_DIST = 1000.0f;
	const int MAX_CLUSTERS = 64;
	const int MAX_FIRE_SLOTS = 12;
	const int MAX_BURSTS = 16;

	struct FireSlot
	{
		Vector3 pos;
		float weight;
		float fade;
		bool used;
		bool wanted;
	};

	struct Burst
	{
		Vector3 pos;
		float lightRadius;
		unsigned int startMs;
		unsigned int lifeMs;
	};

	struct RingEvent
	{
		Vector3 pos;
		float radius;
		unsigned int pullMs;
		unsigned int waveMs;
		float waveStrength;
		unsigned int startMs;
	};

	struct Candidate
	{
		W3DHeatHaze::Haze haze;
		float distSq;
	};

	FireSlot s_fires[MAX_FIRE_SLOTS];
	Burst s_bursts[MAX_BURSTS];
	int s_numBursts = 0;
	RingEvent s_ringEvents[W3DHeatHaze::MAX_RINGS];
	int s_numRingEvents = 0;
	W3DHeatHaze::Haze s_haze[W3DHeatHaze::MAX_HAZE];
	int s_numHaze = 0;
	W3DHeatHaze::Ring s_rings[W3DHeatHaze::MAX_RINGS];
	int s_numRings = 0;
	unsigned int s_lastTimeMs = 0;
	float s_time = 0.0f;
	bool s_active = false;
	std::unordered_map<const ParticleSystemTemplate *, bool> s_exhaustTemplates;

	struct EngineTrack
	{
		float heat;
		unsigned int stopMs;	///< logic ms when the vehicle last stopped (0 = moving)
		unsigned int seenMs;
	};
	std::unordered_map<DrawableID, EngineTrack> s_engines;

	// GX_HEATHAZE_ENGINE=amp,radiusScale,height (dev tuning)
	struct EngineTuning { float amp = 1.25f; float radiusScale = 1.0f; float height = 22.0f; };
	const EngineTuning &engineTuning()
	{
		static EngineTuning t;
		static bool init = false;
		if (!init)
		{
			init = true;
			if (const char *env = getenv("GX_HEATHAZE_ENGINE"))
				sscanf(env, "%f,%f,%f", &t.amp, &t.radiusScale, &t.height);
		}
		return t;
	}

	// a ground vehicle the engine-heat pass handles (its own exhaust particles are then skipped)
	bool isEngineVehicle(const Drawable *d)
	{
		return d != nullptr && d->isKindOf(KINDOF_VEHICLE) && !d->isKindOf(KINDOF_AIRCRAFT) && d->getObject() != nullptr;
	}

	bool enabled()
	{
		return TheGlobalData != nullptr && TheGlobalData->isModernHeatHaze() && !TheGlobalData->m_headless;
	}

	// vehicle / jet exhausts (ParticleSysBone EXHAUST01 DozerSmoke*, JetExhaust): small and always on while emitting.
	// Missile trails, flares and lens flares are skipped (too fast / not hot air).
	bool isExhaustSystem(ParticleSystem *sys)
	{
		const ParticleSystemTemplate *tmpl = sys->getTemplate();
		if (tmpl == nullptr)
			return false;
		auto it = s_exhaustTemplates.find(tmpl);
		if (it != s_exhaustTemplates.end())
			return it->second;
		char name[128];
		strlcpy(name, tmpl->getName().str(), sizeof(name));
		for (char *c = name; *c; ++c)
			*c = (char)tolower((unsigned char)*c);
		const bool hot = (strstr(name, "exhaust") != nullptr || strstr(name, "dozersmoke") != nullptr || strstr(name, "afterburner") != nullptr)
			&& strstr(name, "missile") == nullptr && strstr(name, "flare") == nullptr && strstr(name, "cine_") == nullptr
			&& !sys->m_isOneShot;
		s_exhaustTemplates[tmpl] = hot;
		return hot;
	}

	int logLevel()
	{
		static int s_log = -1;
		if (s_log < 0)
		{
			const char *env = getenv("GX_HEATHAZE_LOG");
			s_log = env ? atoi(env) : 0;
		}
		return s_log;
	}

	float clampf(float v, float lo, float hi)
	{
		return v < lo ? lo : (v > hi ? hi : v);
	}
}

float W3DHeatHaze::getTime()
{
	return s_time;
}

int W3DHeatHaze::getHaze(const Haze *&out)
{
	out = s_haze;
	return s_numHaze;
}

int W3DHeatHaze::getRings(const Ring *&out)
{
	out = s_rings;
	return s_numRings;
}

void W3DHeatHaze::reset()
{
	for (int i = 0; i < MAX_FIRE_SLOTS; ++i)
		s_fires[i].used = false;
	s_numBursts = 0;
	s_numRingEvents = 0;
	s_numHaze = 0;
	s_numRings = 0;
	s_engines.clear();
}

void W3DHeatHaze::addBurst(const Vector3 &pos, float lightRadius)
{
	if (logLevel() >= 2)
		fprintf(stderr, "GX_HEATHAZE: light pulse radius %.0f\n", lightRadius);
	if (!enabled() || lightRadius < BURST_MIN_LIGHT_RADIUS)
		return;
	const unsigned int nowMs = WW3D::Get_Logic_Time_Milliseconds();
	// one column per blast (several pulses of one FXList land on the same spot)
	for (int i = 0; i < s_numBursts; ++i)
	{
		Burst &b = s_bursts[i];
		if (nowMs - b.startMs < 100 && (b.pos - pos).Length2() < 100.0f)
		{
			b.lightRadius = std::max(b.lightRadius, lightRadius);
			return;
		}
	}
	if (s_numBursts >= MAX_BURSTS)
	{
		for (int i = 1; i < s_numBursts; ++i)
			s_bursts[i - 1] = s_bursts[i];
		s_numBursts = MAX_BURSTS - 1;
	}
	Burst &b = s_bursts[s_numBursts++];
	b.pos = pos;
	b.lightRadius = lightRadius;
	b.startMs = nowMs;
	b.lifeMs = BURST_BASE_MS + (unsigned int)(BURST_MS_PER_RADIUS * std::min(lightRadius, 250.0f));
}

void W3DHeatHaze::addRing(const Vector3 &pos, float radius, unsigned int pullMs, unsigned int waveMs, float waveStrength)
{
	if (logLevel() >= 2)
		fprintf(stderr, "GX_HEATHAZE: shockwave radius %.0f wave %u ms strength %.3f\n", radius, waveMs, waveStrength);
	if (!enabled() || radius < RING_MIN_RADIUS || waveMs == 0)
		return;
	if (s_numRingEvents >= MAX_RINGS)
	{
		for (int i = 1; i < s_numRingEvents; ++i)
			s_ringEvents[i - 1] = s_ringEvents[i];
		s_numRingEvents = MAX_RINGS - 1;
	}
	RingEvent &r = s_ringEvents[s_numRingEvents++];
	r.pos = pos;
	r.radius = radius;
	r.pullMs = pullMs;
	r.waveMs = waveMs;
	r.waveStrength = waveStrength;
	r.startMs = WW3D::Get_Logic_Time_Milliseconds();
}

void W3DHeatHaze::update(CameraClass *camera)
{
	const bool want = camera != nullptr && enabled() && TheParticleSystemManager != nullptr;
	if (!want)
	{
		// GeneralsX @feature dhaap 08/12/2026 GXDevControl: keep the sources through an OFF/ON toggle while frozen (the
		// fades advance with logic time, so a reset would never fade back in and the ON shot would show no haze)
		if (s_active && !GXDevShaders::Is_Frozen())
			reset();
		s_active = false;
		return;
	}
	s_active = true;

	const unsigned int nowMs = WW3D::Get_Logic_Time_Milliseconds();
	float dt = (float)(nowMs - s_lastTimeMs) * 0.001f;
	s_lastTimeMs = nowMs;
	if (dt < 0.0f || dt > 0.25f)
		dt = 0.0f;
	s_time = (float)(WW3D::Get_Sync_Time() % 600000u) * 0.001f;
	const Vector3 camPos = camera->Get_Position();
	const float maxDistSq = MAX_CAMERA_DIST * MAX_CAMERA_DIST;

	Candidate cands[MAX_FIRE_SLOTS + MAX_EXHAUSTS + MAX_ENGINES + MAX_BURSTS];
	int numCands = 0;
	auto distFade = [&](const Vector3 &p, float &distSq) -> float
	{
		distSq = (p - camPos).Length2();
		const float d = sqrtf(distSq);
		return clampf((MAX_CAMERA_DIST - d) / (MAX_CAMERA_DIST - FADE_START_DIST), 0.0f, 1.0f);
	};

	// ---- 1. fires (clustered) + exhausts ---------------------------------------------------------
	struct Cluster { Vector3 pos; float weight; };
	Cluster clusters[MAX_CLUSTERS];
	int numClusters = 0;
	Vector3 exhausts[MAX_EXHAUSTS];
	float exhaustDist[MAX_EXHAUSTS];
	int numExhausts = 0;
	ParticleSystemManager::ParticleSystemList &systems = TheParticleSystemManager->getAllParticleSystems();
	for (ParticleSystemManager::ParticleSystemListIt it = systems.begin(); it != systems.end(); ++it)
	{
		ParticleSystem *sys = *it;
		if (sys == nullptr)
			continue;
		const UnsignedInt count = sys->getParticleCount();
		if (count == 0)
			continue;
		const bool fire = W3DFireLights::isFireParticleSystem(sys);
		if (!fire && !isExhaustSystem(sys))
			continue;
		Coord3D p;
		sys->getWorldPosition(&p);
		const Vector3 pos(p.x, p.y, p.z);
		const float camDistSq = (pos - camPos).Length2();
		if (camDistSq > maxDistSq)
			continue;
		if (!fire)
		{
			// GeneralsX @feature dhaap 10/12/2026 ground vehicles get the engine-heat column instead
			if (TheGameClient != nullptr && sys->getAttachedDrawable() != INVALID_DRAWABLE_ID &&
				isEngineVehicle(TheGameClient->findDrawableByID(sys->getAttachedDrawable())))
				continue;
			int e = 0;
			for (; e < numExhausts; ++e)
				if ((exhausts[e] - pos).Length2() < EXHAUST_MERGE_DIST * EXHAUST_MERGE_DIST)
					break;
			if (e < numExhausts)
				continue;
			if (numExhausts < MAX_EXHAUSTS)
			{
				exhausts[numExhausts] = pos;
				exhaustDist[numExhausts++] = camDistSq;
			}
			else
			{
				int farIdx = 0;
				for (int k = 1; k < MAX_EXHAUSTS; ++k)
					if (exhaustDist[k] > exhaustDist[farIdx])
						farIdx = k;
				if (camDistSq < exhaustDist[farIdx])
				{
					exhausts[farIdx] = pos;
					exhaustDist[farIdx] = camDistSq;
				}
			}
			continue;
		}
		const float w = (float)count;
		int c = 0;
		for (; c < numClusters; ++c)
		{
			const Vector3 centre = clusters[c].pos / clusters[c].weight;
			const float dx = centre.X - pos.X, dy = centre.Y - pos.Y;
			if (dx * dx + dy * dy < FIRE_MERGE_DIST * FIRE_MERGE_DIST)
				break;
		}
		if (c == numClusters)
		{
			if (numClusters == MAX_CLUSTERS)
				continue;
			clusters[c].pos.Set(0.0f, 0.0f, 0.0f);
			clusters[c].weight = 0.0f;
			++numClusters;
		}
		clusters[c].pos += pos * w;
		clusters[c].weight += w;
	}

	// nearest clusters first, matched to the fire slots so a fire keeps its slot (smooth fade, no pop)
	int order[MAX_CLUSTERS];
	float orderDist[MAX_CLUSTERS];
	for (int c = 0; c < numClusters; ++c)
	{
		clusters[c].pos /= clusters[c].weight;
		order[c] = c;
		orderDist[c] = (clusters[c].pos - camPos).Length2();
	}
	std::sort(order, order + numClusters, [&](int a, int b) { return orderDist[a] < orderDist[b]; });
	for (int i = 0; i < MAX_FIRE_SLOTS; ++i)
		s_fires[i].wanted = false;
	const int numWanted = std::min(numClusters, (int)MAX_FIRE_SLOTS);
	bool clusterTaken[MAX_CLUSTERS] = {};
	for (int k = 0; k < numWanted; ++k)
	{
		const Cluster &cl = clusters[order[k]];
		for (int i = 0; i < MAX_FIRE_SLOTS; ++i)
		{
			FireSlot &f = s_fires[i];
			if (!f.used || f.wanted)
				continue;
			if ((f.pos - cl.pos).Length2() < FIRE_MATCH_DIST * FIRE_MATCH_DIST)
			{
				f.wanted = true;
				f.pos += (cl.pos - f.pos) * std::min(1.0f, dt * 4.0f);
				f.weight += (cl.weight - f.weight) * std::min(1.0f, dt * 2.0f);
				clusterTaken[k] = true;
				break;
			}
		}
	}
	for (int k = 0; k < numWanted; ++k)
	{
		if (clusterTaken[k])
			continue;
		const Cluster &cl = clusters[order[k]];
		for (int i = 0; i < MAX_FIRE_SLOTS; ++i)
		{
			FireSlot &f = s_fires[i];
			if (f.used)
				continue;
			f.used = true;
			f.wanted = true;
			f.pos = cl.pos;
			f.weight = cl.weight;
			f.fade = 0.0f;
			break;
		}
	}
	for (int i = 0; i < MAX_FIRE_SLOTS; ++i)
	{
		FireSlot &f = s_fires[i];
		if (!f.used)
			continue;
		if (f.wanted)
			f.fade = std::min(1.0f, f.fade + dt / FIRE_FADE_IN_S);
		else
		{
			f.fade -= dt / FIRE_FADE_OUT_S;
			if (f.fade <= 0.0f)
			{
				f.used = false;
				continue;
			}
		}
		const float sq = sqrtf(std::max(f.weight, 1.0f));
		Candidate &cd = cands[numCands];
		cd.haze.radius = clampf(FIRE_MIN_RADIUS + FIRE_RADIUS_PER_SQRT * sq, FIRE_MIN_RADIUS, FIRE_MAX_RADIUS);
		cd.haze.height = cd.haze.radius * FIRE_HEIGHT_SCALE;
		cd.haze.base = f.pos + Vector3(0.0f, 0.0f, FIRE_BASE_LIFT);
		const float fade = f.fade * f.fade * (3.0f - 2.0f * f.fade);
		cd.haze.amp = std::min(FIRE_MAX_AMP, FIRE_AMP + FIRE_AMP_PER_SQRT * sq) * fade * distFade(cd.haze.base, cd.distSq);
		if (cd.haze.amp > 0.01f)
			++numCands;
	}
	for (int e = 0; e < numExhausts; ++e)
	{
		Candidate &cd = cands[numCands];
		cd.haze.base = exhausts[e];
		cd.haze.radius = EXHAUST_RADIUS;
		cd.haze.height = EXHAUST_HEIGHT;
		cd.haze.amp = EXHAUST_AMP * distFade(cd.haze.base, cd.distSq);
		if (cd.haze.amp > 0.01f)
			++numCands;
	}

	// ---- 1b. engine heat on ground vehicles -------------------------------------------------------
	if (TheGameClient != nullptr)
	{
		const EngineTuning &tune = engineTuning();
		const float holdMs = ENGINE_HOLD_S * 1000.0f;
		Candidate engineCands[MAX_ENGINES];
		int numEngine = 0;
		for (Drawable *d = TheGameClient->firstDrawable(); d != nullptr; d = d->getNextDrawable())
		{
			if (!isEngineVehicle(d))
				continue;
			Object *obj = d->getObject();
			if (obj->isEffectivelyDead() || obj->getLayer() != LAYER_GROUND || obj->isSignificantlyAboveTerrain())
				continue;
			PhysicsBehavior *physics = obj->getPhysics();
			if (physics == nullptr)
				continue;
			const Coord3D *vel = physics->getVelocity();
			const bool moving = sqrtf(vel->x * vel->x + vel->y * vel->y) >= ENGINE_MIN_SPEED;
			auto it = s_engines.find(d->getID());
			if (it == s_engines.end())
			{
				if (!moving)
					continue;	// parked vehicles start cold
				it = s_engines.emplace(d->getID(), EngineTrack{ 0.0f, 0u, nowMs }).first;
			}
			EngineTrack &t = it->second;
			t.seenMs = nowMs;
			if (moving)
			{
				t.stopMs = 0;
				t.heat = std::min(1.0f, t.heat + dt / ENGINE_HEAT_UP_S);
			}
			else
			{
				if (t.stopMs == 0)
					t.stopMs = nowMs == 0 ? 1 : nowMs;
				if ((float)(nowMs - t.stopMs) > holdMs)
					t.heat -= dt / ENGINE_COOL_S;
				if (t.heat <= 0.0f)
				{
					s_engines.erase(it);
					continue;
				}
			}
			if (d->isDrawableEffectivelyHidden() || d->getFullyObscuredByShroud() || d->getStealthLook() == STEALTHLOOK_INVISIBLE)
				continue;
			const Coord3D *pos = d->getPosition();
			const GeometryInfo &geom = obj->getGeometryInfo();
			const float major = std::max(4.0f, (float)geom.getMajorRadius());
			const float minor = std::max(3.0f, (float)geom.getMinorRadius());
			const float height = std::max(4.0f, (float)geom.getMaxHeightAbovePosition());
			const Vector3 fwd = d->getTransformMatrix()->Get_X_Vector();
			Candidate cd;
			cd.haze.base = Vector3(pos->x, pos->y, pos->z) - fwd * (major * 0.5f) + Vector3(0.0f, 0.0f, height * 0.75f);
			cd.haze.radius = clampf(minor * tune.radiusScale, 2.5f, 9.0f);
			cd.haze.height = tune.height;
			const float heat = t.heat * t.heat * (3.0f - 2.0f * t.heat);
			cd.haze.amp = tune.amp * heat * distFade(cd.haze.base, cd.distSq);
			if (cd.haze.amp <= 0.01f)
				continue;
			if (numEngine < MAX_ENGINES)
				engineCands[numEngine++] = cd;
			else
			{
				int farIdx = 0;
				for (int k = 1; k < MAX_ENGINES; ++k)
					if (engineCands[k].distSq > engineCands[farIdx].distSq)
						farIdx = k;
				if (cd.distSq < engineCands[farIdx].distSq)
					engineCands[farIdx] = cd;
			}
		}
		for (int k = 0; k < numEngine; ++k)
			cands[numCands++] = engineCands[k];
		// forget vehicles that vanished (died, garrisoned, map reset)
		for (auto it = s_engines.begin(); it != s_engines.end();)
		{
			if ((float)(nowMs - it->second.seenMs) > ENGINE_FORGET_MS)
				it = s_engines.erase(it);
			else
				++it;
		}
	}

	// ---- 2. explosion bursts: hot air column that rises and widens, fast attack, smooth decay -------
	int kept = 0;
	for (int i = 0; i < s_numBursts; ++i)
	{
		const Burst b = s_bursts[i];
		const unsigned int elapsed = nowMs - b.startMs;	// unsigned: a clock that went backwards expires it
		if (elapsed >= b.lifeMs)
			continue;
		s_bursts[kept++] = b;
		const float u = (float)elapsed / (float)b.lifeMs;
		const float attack = clampf((float)elapsed / 120.0f, 0.0f, 1.0f);
		const float decay = (1.0f - u) * sqrtf(1.0f - u);
		const float size = clampf(b.lightRadius / 85.0f, 0.7f, 2.5f);
		Candidate &cd = cands[numCands];
		cd.haze.radius = b.lightRadius * BURST_RADIUS_SCALE * (0.8f + 0.5f * u);
		cd.haze.height = cd.haze.radius * (1.6f + 1.6f * u);
		cd.haze.base = b.pos + Vector3(0.0f, 0.0f, cd.haze.radius * 0.6f * u - 0.3f * cd.haze.radius);
		cd.haze.amp = std::min(BURST_MAX_AMP, BURST_AMP * sqrtf(size)) * attack * decay * distFade(b.pos, cd.distSq);
		if (cd.haze.amp > 0.01f)
			++numCands;
	}
	s_numBursts = kept;

	// ---- 3. pick the strongest / nearest, cull to the view ------------------------------------------
	std::sort(cands, cands + numCands, [](const Candidate &a, const Candidate &b)
	{
		return a.haze.amp * a.haze.radius / (1.0f + a.distSq * 1e-5f) > b.haze.amp * b.haze.radius / (1.0f + b.distSq * 1e-5f);
	});
	s_numHaze = 0;
	for (int k = 0; k < numCands && s_numHaze < MAX_HAZE; ++k)
	{
		const Haze &h = cands[k].haze;
		const Vector3 mid = h.base + Vector3(0.0f, 0.0f, 0.5f * h.height);
		if (camera->Cull_Sphere(SphereClass(mid, h.radius + 0.5f * h.height)))
			continue;
		s_haze[s_numHaze++] = h;
	}

	// ---- 4. shockwave rings: band just inside the pressure front, first part of the wave only --------
	s_numRings = 0;
	kept = 0;
	for (int i = 0; i < s_numRingEvents; ++i)
	{
		const RingEvent r = s_ringEvents[i];
		const unsigned int elapsed = nowMs - r.startMs;
		const unsigned int life = r.pullMs + (unsigned int)(r.waveMs * RING_ACTIVE);
		if (elapsed >= life)
			continue;
		s_ringEvents[kept++] = r;
		if (elapsed < r.pullMs)
			continue;
		float u = (float)(elapsed - r.pullMs) / (float)r.waveMs;
		u = clampf(u, 0.0f, 1.0f);
		const float oneMinusU = 1.0f - u;
		const float easeOut = 1.0f - oneMinusU * oneMinusU * oneMinusU;
		const float rise = clampf(u * 12.0f, 0.0f, 1.0f);
		const float fade = clampf(1.0f - u / RING_ACTIVE, 0.0f, 1.0f);
		float distSq;
		const float df = distFade(r.pos, distSq);
		Ring &out = s_rings[s_numRings];
		out.centre = r.pos;
		out.width = std::max(RING_WIDTH * r.radius * (0.6f + 0.6f * u), 3.0f);
		out.radius = std::max(RING_BAND_POS * r.radius * easeOut, out.width);
		out.amp = RING_AMP * r.waveStrength * r.radius * rise * fade * fade * df;
		if (out.amp > 0.01f && !camera->Cull_Sphere(SphereClass(r.pos, out.radius + out.width)))
			++s_numRings;
	}
	s_numRingEvents = kept;

	static unsigned int s_lastLog = 0;
	if (logLevel() >= 1 && nowMs - s_lastLog > 2000)
	{
		s_lastLog = nowMs;
		fprintf(stderr, "GX_HEATHAZE: fires %d exhausts %d bursts %d haze %d rings %d\n", numClusters, numExhausts, s_numBursts, s_numHaze, s_numRings);
	}
}
