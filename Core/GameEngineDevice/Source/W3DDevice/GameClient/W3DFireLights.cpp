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

// FILE: W3DFireLights.cpp ////////////////////////////////////////////////////
// GeneralsX @feature dhaap 08/12/2026 ModernFireLights, see W3DFireLights.h.

#include "W3DDevice/GameClient/W3DFireLights.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <algorithm>
#include <unordered_map>

#include "Common/GameType.h"
#include "Common/GlobalData.h"
#include "GameClient/Drawable.h"
#include "Common/ThingTemplate.h"
#include "GameClient/GameClient.h"
#include "GameClient/ParticleSys.h"
#include "GameClient/View.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Object.h"
#include "GameLogic/PartitionManager.h"	// GeneralsX @bugfix dhaap 12/12/2026 shroud test
#include "Common/Player.h"
#include "Common/PlayerList.h"
#include "Common/GameUtility.h"
#include "W3DDevice/GameClient/W3DDynamicLight.h"
#include "W3DDevice/GameClient/W3DScene.h"
#include "WW3D2/camera.h"
#include "WW3D2/ww3d.h"
#include "WWMath/sphere.h"

namespace
{
	// ---- tuning ---------------------------------------------------------------------------------
	const Real FIRE_MERGE_DIST = 40.0f;			///< fire systems closer than this share one light
	const Real FIRE_MIN_RANGE = 30.0f;
	const Real FIRE_MAX_RANGE = 55.0f;
	const Real FIRE_RANGE_PER_SQRT = 4.0f;		///< range grows with sqrt(live fire particles in the cluster)
	const Real FIRE_MIN_INTENSITY = 0.45f;
	const Real FIRE_MAX_INTENSITY = 1.0f;
	const Real FIRE_INTENSITY_PER_SQRT = 0.06f;
	const Real FIRE_LIFT = 4.0f;				///< light sits a little above the emitter (lights roofs, walls, smoke)
	const Real FIRE_FADE_IN_S = 0.35f;
	const Real FIRE_FADE_OUT_S = 0.6f;
	const Real FIRE_MATCH_DIST = 45.0f;			///< a cluster within this of a lit slot keeps that slot (no pop)
	const Real FIRE_MAX_CAMERA_DIST = 1400.0f;
	const Real FIRE_DIFFUSE = 0.65f;
	const Real FIRE_AMBIENT = 0.12f;
	const Real FIRE_GLOW = 0.4f;				///< ground splat strength (0..1 of an explosion's)
	const Real FLASH_RANGE = 15.0f;
	const Real FLASH_DIFFUSE = 1.1f;
	const Real FLASH_AMBIENT = 0.25f;
	const Real FLASH_GLOW = 0.3f;
	const Int FLASH_FRAMES = 3;					///< 1.0, 0.55, 0.2
	const Real FLASH_MERGE_DIST = 12.0f;
	const Int MAX_PENDING_FLASHES = 64;
	const Int MAX_CLUSTERS = 64;

	const Vector3 FIRE_COLOR(1.0f, 0.52f, 0.18f);
	const Vector3 FIRE_COLOR_HOT(1.0f, 0.72f, 0.35f);
	const Vector3 FLASH_COLOR(1.0f, 0.82f, 0.5f);
	const Vector3 HEROIC_COLOR(1.0f, 0.12f, 0.07f);	// GeneralsX @bugfix dhaap 25/12/2026 heroic red: flash and motor light

	struct FireSlot
	{
		W3DDynamicLight *light;
		Vector3 pos;
		Real fade;		///< 0..1 envelope
		Real range;
		Real intensity;
		Real seed;
		Bool wanted;	///< matched a cluster this frame
	};

	struct FlashSlot
	{
		W3DDynamicLight *light;
		Vector3 pos;
		Real scale;
		Bool red;
		Int age;		///< frames since it started (FLASH_FRAMES = done)
	};

	struct Cluster
	{
		Vector3 pos;	///< weighted sum, normalised after gathering
		Real weight;
		Real distSq;
	};

	struct PendingFlash
	{
		Vector3 pos;
		Real scale;
		Bool red;
	};

	FireSlot s_fires[W3DFireLights::MAX_FIRE_LIGHTS];
	FlashSlot s_flashes[W3DFireLights::MAX_FLASH_LIGHTS];
	// GeneralsX @feature dhaap 17/12/2026 ModernProjectiles: rocket motor lights, re-assigned every frame (nearest the camera)
	struct MotorReq { Vector3 pos; Real intensity; Bool red; Real reach; Real glow; };	// GeneralsX @feature dhaap 27/12/2026 ModernCookOff: reach, glow (a jet of flame on the ground)
	W3DDynamicLight *s_motorLights[W3DFireLights::MAX_MOTOR_LIGHTS] = {};
	MotorReq s_motorReqs[32];
	Int s_numMotorReqs = 0;
	const Real MOTOR_RANGE = 30.0f;
	const Real MOTOR_DIFFUSE = 0.9f;
	const Real MOTOR_AMBIENT = 0.15f;
	const Real MOTOR_GLOW = 0.0f;	///< no ground splat: the motor is in the air, a splat reads as a halo
	const Vector3 MOTOR_COLOR(1.0f, 0.70f, 0.38f);
	PendingFlash s_pending[MAX_PENDING_FLASHES];
	Int s_flashRequests = 0;	///< dev log counter
	Int s_numPending = 0;
	Bool s_active = false;
	UnsignedInt s_lastTimeMs = 0;
	std::unordered_map<const ParticleSystemTemplate *, Bool> s_fireTemplates;
	// GeneralsX @feature dhaap 12/12/2026 muzzle flash particle systems (FireFX) as flash lights: scale per template, 0 = not one
	std::unordered_map<const ParticleSystemTemplate *, Real> s_muzzleTemplates;
	UnsignedInt s_lastSysID = 0;	///< highest particle system ID already looked at (IDs only grow)
	Int s_particleFlashes = 0;	///< dev log counter

	Real muzzleScale(ParticleSystem *sys)
	{
		const ParticleSystemTemplate *tmpl = sys->getTemplate();
		if (tmpl == nullptr)
			return 0.0f;
		auto it = s_muzzleTemplates.find(tmpl);
		if (it != s_muzzleTemplates.end())
			return it->second;
		char name[128];
		strlcpy(name, tmpl->getName().str(), sizeof(name));
		for (char *c = name; *c; ++c)
			*c = (char)tolower((unsigned char)*c);
		Real k = 0.0f;
		// the bright core of a gun flash (TankMuzzleFlashFlame, TankMuzzleFlare, SentryDroneMuzzleFlash, ...); its smoke,
		// pressure wave and ring pieces are skipped so one shot gives one light
		if (strstr(name, "muzzle") && !strstr(name, "smoke") && !strstr(name, "wave") && !strstr(name, "ring")
			&& (strstr(name, "flame") || strstr(name, "flare") || strstr(name, "flash")))
		{
			k = 1.0f;
			if (strstr(name, "small") || strstr(name, "drone") || strstr(name, "missile"))
				k = 0.7f;
			if (strstr(name, "nukecannon") || strstr(name, "howitzer") || strstr(name, "artillery"))
				k = 1.6f;
		}
		s_muzzleTemplates[tmpl] = k;
		return k;
	}

	/// GeneralsX @bugfix dhaap 12/12/2026 a light must not give away what the shroud / fog of war hides
	Bool hiddenByShroud(const Coord3D &p)
	{
		if (ThePartitionManager == nullptr)
			return false;
		Player *player = rts::getObservedOrLocalPlayer();
		if (player == nullptr)
			return false;
		return ThePartitionManager->getShroudStatusForPlayer(player->getPlayerIndex(), &p) != CELLSHROUD_CLEAR;
	}

	void releaseLight(W3DDynamicLight *&light)
	{
		if (light)
		{
			light->setEnabled(false);
			light->Release_Ref();
			light = nullptr;
		}
	}

	W3DDynamicLight *acquireLight(RTS3DScene *scene)
	{
		W3DDynamicLight *light = scene->getADynamicLight();
		if (light)
			light->Add_Ref();
		return light;
	}

	void releaseAll()
	{
		for (Int i = 0; i < W3DFireLights::MAX_FIRE_LIGHTS; ++i)
		{
			releaseLight(s_fires[i].light);
			s_fires[i].fade = 0.0f;
		}
		for (Int i = 0; i < W3DFireLights::MAX_FLASH_LIGHTS; ++i)
		{
			releaseLight(s_flashes[i].light);
			s_flashes[i].age = FLASH_FRAMES;
		}
		for (Int i = 0; i < W3DFireLights::MAX_MOTOR_LIGHTS; ++i)	// GeneralsX @feature dhaap 17/12/2026 ModernProjectiles
			releaseLight(s_motorLights[i]);
		s_numMotorReqs = 0;
		s_numPending = 0;
	}

	Bool containsAny(const char *s, const char *const *words)
	{
		for (; *words; ++words)
			if (strstr(s, *words))
				return true;
		return false;
	}

	// A particle system lights its surroundings if it is a lasting fire / flame (burning structures,
	// damage fires, napalm, burning trees / barricades). One-shot or short explosion pieces already own an explosion
	// light; smoke, embers, sparks and weapon effects are skipped. (Big smoulder fires are alpha blended, so any blend but
	// multiply counts.)
	Bool isFireSystem(ParticleSystem *sys)
	{
		const ParticleSystemTemplate *tmpl = sys->getTemplate();
		if (tmpl == nullptr)
			return false;
		auto it = s_fireTemplates.find(tmpl);
		if (it != s_fireTemplates.end())
			return it->second;
		char name[128];
		strlcpy(name, tmpl->getName().str(), sizeof(name));
		for (char *c = name; *c; ++c)
			*c = (char)tolower((unsigned char)*c);
		static const char *const include[] = { "fire", "flame", "burn", "blaze", "napalm", "inferno", "smolder", nullptr };
		static const char *const exclude[] = { "smoke", "spark", "ember", "shockwave", "readytofire", "muzzle", "uplink",
			"buildup", "firebase", "fireworks", "thrower", "explosion", "afterburner", "trail", "rag", nullptr };
		Bool fire = containsAny(name, include) && !containsAny(name, exclude)
			&& sys->m_shaderType != ParticleSystemInfo::MULTIPLY
			&& !sys->m_isOneShot
			&& (sys->m_systemLifetime == 0 || sys->m_systemLifetime > 2 * LOGICFRAMES_PER_SECOND);
		s_fireTemplates[tmpl] = fire;
		return fire;
	}

	// GeneralsX @feature dhaap 28/12/2026 the flames where a flame thrower's jet lands (cached per template)
	Bool isThrowerTarget(ParticleSystem *sys)
	{
		static std::unordered_map<const ParticleSystemTemplate *, Bool> s_known;
		const ParticleSystemTemplate *tmpl = sys->getTemplate();
		if (tmpl == nullptr)
			return false;
		auto it = s_known.find(tmpl);
		if (it != s_known.end())
			return it->second;
		char name[128];
		strlcpy(name, tmpl->getName().str(), sizeof(name));
		for (char *c = name; *c; ++c)
			*c = (char)tolower((unsigned char)*c);
		const Bool is = strstr(name, "flamethrowertarget") != nullptr && sys->m_shaderType == ParticleSystemInfo::ADDITIVE;
		s_known[tmpl] = is;
		return is;
	}

	// smooth flicker in ~[0.7, 1.1]: three incommensurate sines
	Real flicker(Real t, Real seed)
	{
		return 0.9f + 0.09f * sinf(t * 7.1f + seed) + 0.06f * sinf(t * 12.7f + 2.3f * seed) + 0.04f * sinf(t * 23.3f + 4.1f * seed);
	}

	// GeneralsX @feature dhaap 08/12/2026 dev aid GX_TEST_FIRE=<radius>[,<delaySeconds>[,<fireTemplate>]]: once, after the
	// delay (default 2 s in game), up to 6 structures within the radius of the terrain point under the screen centre get a
	// lasting fire particle system (default SmolderingFireLarge) and SmolderingSmoke on top, client-side only, so burning
	// buildings can be captured for A/B (the replay's own damage fires are rare). Independent of the option.
	void devIgnite()
	{
		static Int s_state = -1;	// -1 unread, 0 off / done, 1 armed
		static Real s_radius = 0.0f;
		static Real s_delay = 2.0f;
		static char s_fire[96] = "SmolderingFireLarge";
		static UnsignedInt s_startMs = 0;
		if (s_state < 0)
		{
			s_state = 0;
			const char *e = getenv("GX_TEST_FIRE");
			if (e && *e)
			{
				s_radius = (Real)atof(e);
				const char *comma = strchr(e, ',');
				if (comma)
				{
					s_delay = (Real)atof(comma + 1);
					const char *comma2 = strchr(comma + 1, ',');
					if (comma2 && comma2[1])
						strlcpy(s_fire, comma2 + 1, sizeof(s_fire));
				}
				s_state = s_radius > 0.0f ? 1 : 0;
			}
		}
		if (s_state != 1 || TheGameLogic == nullptr || !TheGameLogic->isInGame() || TheTacticalView == nullptr || TheGameClient == nullptr
			|| TheParticleSystemManager == nullptr)
			return;
		const UnsignedInt now = WW3D::Get_Sync_Time();
		if (s_startMs == 0)
			s_startMs = now;
		if ((Real)(now - s_startMs) < s_delay * 1000.0f)
			return;
		s_state = 0;
		// GX_TEST_NIGHT=1: switch to the map's night lighting at the same moment (client-side, like the debug time of day key)
		const char *night = getenv("GX_TEST_NIGHT");
		if (night && *night == '1' && TheWritableGlobalData && TheWritableGlobalData->setTimeOfDay(TIME_OF_DAY_NIGHT))
			TheGameClient->setTimeOfDay(TIME_OF_DAY_NIGHT);
		Int originX = 0, originY = 0;
		TheTacticalView->getOrigin(&originX, &originY);
		ICoord2D centre;
		centre.x = originX + TheTacticalView->getWidth() / 2;
		centre.y = originY + TheTacticalView->getHeight() / 2;
		Coord3D ground;
		if (!TheTacticalView->screenToTerrain(&centre, &ground))
			return;
		const ParticleSystemTemplate *fire = TheParticleSystemManager->findTemplate(AsciiString(s_fire));
		const ParticleSystemTemplate *smoke = TheParticleSystemManager->findTemplate(AsciiString("SmolderingSmoke"));
		Int count = 0;
		for (Drawable *d = TheGameClient->firstDrawable(); d != nullptr && count < 6; d = d->getNextDrawable())
		{
			if (!d->isKindOf(KINDOF_STRUCTURE) || d->getObject() == nullptr)
				continue;
			const Coord3D *p = d->getPosition();
			const Real dx = p->x - ground.x, dy = p->y - ground.y;
			if (dx * dx + dy * dy > s_radius * s_radius)
				continue;
			Coord3D at = *p;
			at.z += 0.6f * d->getObject()->getGeometryInfo().getMaxHeightAbovePosition();
			const ParticleSystemTemplate *list[2] = { fire, smoke };
			for (Int k = 0; k < 2; ++k)
			{
				ParticleSystem *sys = list[k] ? TheParticleSystemManager->createParticleSystem(list[k]) : nullptr;
				if (sys)
					sys->setPosition(&at);
			}
			fprintf(stderr, "GX_TEST_FIRE: %s burns\n", d->getTemplate()->getName().str());
			++count;
		}
		fprintf(stderr, "GX_TEST_FIRE: %d structures (%s%s)\n", count, s_fire, fire ? "" : " not found");
	}
}

// GeneralsX @feature dhaap 08/12/2026 ModernHeatHaze reuses the fire classification
bool W3DFireLights::isFireParticleSystem(ParticleSystem *sys)
{
	return sys != nullptr && isFireSystem(sys);
}

bool W3DFireLights::isActive()
{
	return s_active;
}

void W3DFireLights::reset()
{
	releaseAll();
	s_lastSysID = 0;	// particle system IDs start over with the next map
}

void W3DFireLights::dropPending()
{
	s_numPending = 0;
}

void W3DFireLights::addMuzzleFlash(const Vector3 &pos, float scale, bool red)
{
	if (!s_active || s_numPending >= MAX_PENDING_FLASHES)
		return;
	++s_flashRequests;
	static UnsignedInt s_lastFlashLog = 0;
	static const Bool s_flashLog = getenv("GX_FIRELIGHTS_LOG") != nullptr;
	if (s_flashLog && WW3D::Get_Sync_Time() - s_lastFlashLog > 2000) { s_lastFlashLog = WW3D::Get_Sync_Time(); fprintf(stderr, "GX_FIRELIGHTS flash at %.0f %.0f %.0f\n", pos.X, pos.Y, pos.Z); }
	s_pending[s_numPending].pos = pos;
	s_pending[s_numPending].scale = scale;
	s_pending[s_numPending].red = red;
	++s_numPending;
}

// GeneralsX @feature dhaap 17/12/2026 ModernProjectiles
void W3DFireLights::addMotorLight(const Vector3 &pos, float intensity, bool red, float reach, float glow)
{
	if (!s_active || s_numMotorReqs >= (Int)(sizeof(s_motorReqs) / sizeof(s_motorReqs[0])))
		return;
	s_motorReqs[s_numMotorReqs].pos = pos;
	s_motorReqs[s_numMotorReqs].intensity = intensity;
	s_motorReqs[s_numMotorReqs].red = red;
	s_motorReqs[s_numMotorReqs].reach = reach;	// GeneralsX @feature dhaap 27/12/2026 ModernCookOff
	s_motorReqs[s_numMotorReqs].glow = glow;
	++s_numMotorReqs;
}

void W3DFireLights::update(RTS3DScene *scene, CameraClass *camera)
{
	devIgnite();

	const Bool want = scene != nullptr && camera != nullptr && TheGlobalData != nullptr && TheGlobalData->isModernFireLights()
		&& !TheGlobalData->m_headless && TheParticleSystemManager != nullptr;
	if (!want)
	{
		if (s_active)
			releaseAll();
		s_active = false;
		return;
	}
	s_active = true;

	const UnsignedInt nowMs = WW3D::Get_Sync_Time();
	Real dt = (Real)(nowMs - s_lastTimeMs) * 0.001f;
	s_lastTimeMs = nowMs;
	if (dt < 0.0f || dt > 0.25f)
		dt = 0.0f;
	const Real t = (Real)(nowMs % 600000u) * 0.001f;
	const Vector3 camPos = camera->Get_Position();
	const Real maxDistSq = FIRE_MAX_CAMERA_DIST * FIRE_MAX_CAMERA_DIST;

	// ---- 1. gather fire systems into clusters -------------------------------------------------------
	Cluster clusters[MAX_CLUSTERS];
	Int numClusters = 0;
	Vector3 throwerAt[4];	// GeneralsX @feature dhaap 28/12/2026
	Int numThrower = 0;
	ParticleSystemManager::ParticleSystemList &systems = TheParticleSystemManager->getAllParticleSystems();
	for (ParticleSystemManager::ParticleSystemListIt it = systems.begin(); it != systems.end(); ++it)
	{
		ParticleSystem *sys = *it;
		if (sys == nullptr)
			continue;
		const UnsignedInt count = sys->getParticleCount();
		// GeneralsX @feature dhaap 28/12/2026 ModernFireballLights (blind review: fire lights nothing around it): where a flame thrower's jet lands it
		// burns for as long as the jet plays on it: one flickering light per place (the jet's systems live half a second each
		// and are not lasting fires)
		if (count != 0 && TheGlobalData->isModernFireballLights() && sys->getFirstParticle() != nullptr && isThrowerTarget(sys))
		{
			const Coord3D *fp = sys->getFirstParticle()->getPosition();
			Bool nearThrower = false;	// not "near": a macro in windows.h
			for (Int k = 0; k < numThrower && !nearThrower; ++k)
				nearThrower = (throwerAt[k].X - fp->x) * (throwerAt[k].X - fp->x) + (throwerAt[k].Y - fp->y) * (throwerAt[k].Y - fp->y) < 45.0f * 45.0f;
			if (!nearThrower && numThrower < 4 && !hiddenByShroud(*fp))
			{
				throwerAt[numThrower++].Set(fp->x, fp->y, fp->z);
				addMotorLight(Vector3(fp->x, fp->y, fp->z + 6.0f), 1.5f * flicker((Real)nowMs * 0.001f, fp->x * 0.37f), false, 2.2f, 0.7f);
			}
			continue;
		}
		if (count == 0 || !isFireSystem(sys))
			continue;
		Coord3D p;
		sys->getWorldPosition(&p);
		if (hiddenByShroud(p))
			continue;
		const Vector3 pos(p.x, p.y, p.z);
		const Real camDistSq = (pos - camPos).Length2();
		if (camDistSq > maxDistSq)
			continue;
		// dying systems (destroyed, waiting for particles) dim with their particle count
		const Real w = (Real)count;
		Int c = 0;
		for (; c < numClusters; ++c)
		{
			const Vector3 centre = clusters[c].pos / clusters[c].weight;
			const Real dx = centre.X - pos.X, dy = centre.Y - pos.Y;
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

	// ---- 2. nearest visible clusters ------------------------------------------------------------
	Int order[MAX_CLUSTERS];
	Int numOrder = 0;
	for (Int c = 0; c < numClusters; ++c)
	{
		clusters[c].pos /= clusters[c].weight;
		clusters[c].pos.Z += FIRE_LIFT;
		clusters[c].distSq = (clusters[c].pos - camPos).Length2();
		const Real range = std::min(FIRE_MAX_RANGE, FIRE_MIN_RANGE + FIRE_RANGE_PER_SQRT * sqrtf(clusters[c].weight));
		if (camera->Cull_Sphere(SphereClass(clusters[c].pos, range)))
			continue;
		order[numOrder++] = c;
	}
	std::sort(order, order + numOrder, [&](Int a, Int b) { return clusters[a].distSq < clusters[b].distSq; });
	if (numOrder > MAX_FIRE_LIGHTS)
		numOrder = MAX_FIRE_LIGHTS;

	// ---- 3. match clusters to fire slots (keep a slot on the same fire so it never pops) -------
	for (Int s = 0; s < MAX_FIRE_LIGHTS; ++s)
		s_fires[s].wanted = false;
	Bool used[MAX_CLUSTERS] = {};
	for (Int k = 0; k < numOrder; ++k)
	{
		const Cluster &cl = clusters[order[k]];
		Int best = -1;
		Real bestD = FIRE_MATCH_DIST * FIRE_MATCH_DIST;
		for (Int s = 0; s < MAX_FIRE_LIGHTS; ++s)
		{
			if (s_fires[s].light == nullptr || s_fires[s].wanted)
				continue;
			const Real d = (s_fires[s].pos - cl.pos).Length2();
			if (d < bestD) { bestD = d; best = s; }
		}
		if (best >= 0)
		{
			FireSlot &f = s_fires[best];
			f.wanted = true;
			f.pos = cl.pos;
			f.range = std::min(FIRE_MAX_RANGE, FIRE_MIN_RANGE + FIRE_RANGE_PER_SQRT * sqrtf(cl.weight));
			f.intensity = std::min(FIRE_MAX_INTENSITY, FIRE_MIN_INTENSITY + FIRE_INTENSITY_PER_SQRT * sqrtf(cl.weight));
			used[k] = true;
		}
	}
	for (Int k = 0; k < numOrder; ++k)
	{
		if (used[k])
			continue;
		const Cluster &cl = clusters[order[k]];
		// a free slot, else the dimmest fading one
		Int pick = -1;
		Real pickFade = 2.0f;
		for (Int s = 0; s < MAX_FIRE_LIGHTS; ++s)
		{
			if (s_fires[s].wanted)
				continue;
			const Real fade = s_fires[s].light ? s_fires[s].fade : -1.0f;
			if (fade < pickFade) { pickFade = fade; pick = s; }
		}
		if (pick < 0)
			break;
		FireSlot &f = s_fires[pick];
		if (f.light == nullptr)
			f.light = acquireLight(scene);
		if (f.light == nullptr)
			break;
		f.wanted = true;
		f.fade = 0.0f;
		f.pos = cl.pos;
		f.range = std::min(FIRE_MAX_RANGE, FIRE_MIN_RANGE + FIRE_RANGE_PER_SQRT * sqrtf(cl.weight));
		f.intensity = std::min(FIRE_MAX_INTENSITY, FIRE_MIN_INTENSITY + FIRE_INTENSITY_PER_SQRT * sqrtf(cl.weight));
		f.seed = fmodf(cl.pos.X * 0.0137f + cl.pos.Y * 0.0291f, 6.2831853f);
	}

	// ---- 4. drive the fire lights ------------------------------------------------------------------
	for (Int s = 0; s < MAX_FIRE_LIGHTS; ++s)
	{
		FireSlot &f = s_fires[s];
		if (f.light == nullptr)
			continue;
		if (f.wanted)
			f.fade = std::min(1.0f, f.fade + (FIRE_FADE_IN_S > 0.0f ? dt / FIRE_FADE_IN_S : 1.0f));
		else
			f.fade -= dt / FIRE_FADE_OUT_S;
		if (f.fade <= 0.0f && !f.wanted)
		{
			releaseLight(f.light);
			f.fade = 0.0f;
			continue;
		}
		const Real fl = flicker(t, f.seed);
		const Real e = std::max(0.0f, f.fade) * f.intensity * fl;
		// brighter flicker peaks run a little hotter (yellower)
		const Real hot = std::min(1.0f, std::max(0.0f, (fl - 0.85f) * 4.0f));
		const Vector3 color = FIRE_COLOR * (1.0f - hot) + FIRE_COLOR_HOT * hot;
		W3DDynamicLight *light = f.light;
		light->setEnabled(true);
		light->Set_Position(f.pos);
		const Real range = f.range * (0.94f + 0.06f * fl);
		light->Set_Far_Attenuation_Range(range * 0.15f, range);
		light->Set_Ambient(color * (e * FIRE_AMBIENT));
		light->Set_Diffuse(color * (e * FIRE_DIFFUSE));
		light->setExternalGlow(color, e * FIRE_GLOW);
	}

	// ---- 5. muzzle flashes ----------------------------------------------------------------------
	// GeneralsX @feature dhaap 12/12/2026 weapons whose flash is only FireFX particles (no muzzle-flash sub-object) flash too:
	// every new muzzle flame / flare particle system queues a flash at its position (merged with a model flash on the same barrel)
	{
		UnsignedInt maxID = s_lastSysID;
		for (ParticleSystemManager::ParticleSystemListIt it = systems.begin(); it != systems.end(); ++it)
		{
			ParticleSystem *sys = *it;
			if (sys == nullptr)
				continue;
			const UnsignedInt id = (UnsignedInt)sys->getSystemID();
			if (id <= s_lastSysID)
				continue;
			if (id > maxID)
				maxID = id;
			const Real k = muzzleScale(sys);
			if (k <= 0.0f || s_numPending >= MAX_PENDING_FLASHES)
				continue;
			Coord3D p;
			sys->getWorldPosition(&p);
			if (hiddenByShroud(p))
				continue;
			s_pending[s_numPending].pos.Set(p.x, p.y, p.z);
			s_pending[s_numPending].scale = k;
			s_pending[s_numPending].red = sys->getTemplate() != nullptr && strncmp(sys->getTemplate()->getName().str(), "Heroic", 6) == 0;
			++s_numPending;
			++s_flashRequests;
			++s_particleFlashes;
		}
		s_lastSysID = maxID;
	}
	for (Int s = 0; s < MAX_FLASH_LIGHTS; ++s)
	{
		FlashSlot &f = s_flashes[s];
		if (f.light && ++f.age >= FLASH_FRAMES)
			releaseLight(f.light);
	}
	if (s_numPending > 0)
	{
		// nearest the camera first
		std::sort(s_pending, s_pending + s_numPending, [&](const PendingFlash &a, const PendingFlash &b)
			{ return (a.pos - camPos).Length2() < (b.pos - camPos).Length2(); });
		for (Int p = 0; p < s_numPending; ++p)
		{
			const PendingFlash &pf = s_pending[p];
			if ((pf.pos - camPos).Length2() > maxDistSq)
				break;
			Int pick = -1;
			for (Int s = 0; s < MAX_FLASH_LIGHTS && pick < 0; ++s)
				if (s_flashes[s].light && (s_flashes[s].pos - pf.pos).Length2() < FLASH_MERGE_DIST * FLASH_MERGE_DIST)
					pick = s;	// the same barrel again: restart its pulse
			for (Int s = 0; s < MAX_FLASH_LIGHTS && pick < 0; ++s)
				if (s_flashes[s].light == nullptr)
					pick = s;
			if (pick < 0)
				break;
			FlashSlot &f = s_flashes[pick];
			if (f.light == nullptr)
				f.light = acquireLight(scene);
			if (f.light == nullptr)
				break;
			f.pos = pf.pos;
			f.scale = pf.scale;
			f.red = pf.red;
			f.age = 0;
		}
		s_numPending = 0;
	}
	// dev: GX_FIRELIGHTS_LOG=1 prints the light counts every 2 s
	{
		static Int s_log = -1;
		static UnsignedInt s_lastLog = 0;
		if (s_log < 0) { const char *e = getenv("GX_FIRELIGHTS_LOG"); s_log = (e && *e) ? atoi(e) : 0; }
		if (s_log && nowMs - s_lastLog > 2000)
		{
			s_lastLog = nowMs;
			Int nf = 0, nm = 0;
			for (Int s = 0; s < MAX_FIRE_LIGHTS; ++s) nf += s_fires[s].light ? 1 : 0;
			for (Int s = 0; s < MAX_FLASH_LIGHTS; ++s) nm += s_flashes[s].light ? 1 : 0;
			fprintf(stderr, "GX_FIRELIGHTS: clusters %d visible %d fireLights %d flashLights %d flashRequests %d (particle %d)\n", numClusters, numOrder, nf, nm, s_flashRequests, s_particleFlashes);
			s_flashRequests = 0;
			if (s_log > 1)
			{
				for (ParticleSystemManager::ParticleSystemListIt it = systems.begin(); it != systems.end(); ++it)
				{
					ParticleSystem *sys = *it;
					if (sys && sys->getTemplate())
						fprintf(stderr, "  sys %s n=%u fire=%d add=%d oneshot=%d life=%u\n", sys->getTemplate()->getName().str(), sys->getParticleCount(), (int)isFireSystem(sys), (int)(sys->m_shaderType == ParticleSystemInfo::ADDITIVE), (int)sys->m_isOneShot, sys->m_systemLifetime);
				}
			}
		}
	}
	static const Real FLASH_ENVELOPE[FLASH_FRAMES] = { 1.0f, 0.55f, 0.2f };
	for (Int s = 0; s < MAX_FLASH_LIGHTS; ++s)
	{
		FlashSlot &f = s_flashes[s];
		if (f.light == nullptr)
			continue;
		const Real e = FLASH_ENVELOPE[f.age] * (f.red ? 0.6f : 1.0f);
		const Real range = FLASH_RANGE * f.scale * (0.7f + 0.3f * e);
		W3DDynamicLight *light = f.light;
		light->setEnabled(true);
		light->Set_Position(f.pos);
		light->Set_Far_Attenuation_Range(range * 0.1f, range);
		const Vector3 &color = f.red ? HEROIC_COLOR : FLASH_COLOR;
		light->Set_Ambient(color * (e * FLASH_AMBIENT));
		light->Set_Diffuse(color * (e * FLASH_DIFFUSE));
		light->setExternalGlow(color, e * FLASH_GLOW);
	}

	// GeneralsX @feature dhaap 17/12/2026 ModernProjectiles: rocket motor lights follow their missiles every frame; the
	// nearest requests get the pool, the rest none (no hand-over smoothing needed: the flame itself flickers)
	{
		std::sort(s_motorReqs, s_motorReqs + s_numMotorReqs, [&](const MotorReq &a, const MotorReq &b)
			{ return (a.pos - camPos).Length2() < (b.pos - camPos).Length2(); });
		for (Int s = 0; s < MAX_MOTOR_LIGHTS; ++s)
		{
			if (s >= s_numMotorReqs || (s_motorReqs[s].pos - camPos).Length2() > maxDistSq)
			{
				releaseLight(s_motorLights[s]);
				continue;
			}
			if (s_motorLights[s] == nullptr)
				s_motorLights[s] = acquireLight(scene);
			W3DDynamicLight *light = s_motorLights[s];
			if (light == nullptr)
				continue;
			const MotorReq &r = s_motorReqs[s];
			const Real e = r.intensity;
			const Real range = MOTOR_RANGE * (0.6f + 0.4f * std::min(e, 1.5f)) * r.reach;
			light->setEnabled(true);
			light->Set_Position(r.pos);
			light->Set_Far_Attenuation_Range(range * 0.1f, range);
			const Vector3 &color = r.red ? HEROIC_COLOR : MOTOR_COLOR;
			light->Set_Ambient(color * (e * MOTOR_AMBIENT));
			light->Set_Diffuse(color * (e * MOTOR_DIFFUSE));
			light->setExternalGlow(color, e * (MOTOR_GLOW + r.glow));
		}
		s_numMotorReqs = 0;
	}
}
