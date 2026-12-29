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

// GeneralsX @feature dhaap 17/12/2026 ModernProjectiles: see W3DProjectileFX.h.

#include "W3DDevice/GameClient/W3DProjectileFX.h"
#include <math.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <algorithm>
#include <vector>
#include <unordered_set>
#include "Common/GameType.h"
#include "Common/GlobalData.h"
#include "Common/GraphicsMaster.h"
#include "Common/Geometry.h"
#include "Common/KindOf.h"
#include "Common/NameKeyGenerator.h"
#include "Common/ThingTemplate.h"
#include "Common/DrawModule.h"
#include "GameClient/ClientRandomValue.h"
#include "GameClient/Drawable.h"
#include "GameClient/GameClient.h"
#include "GameClient/ParticleSys.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/ScriptEngine.h"
#include "GameLogic/Object.h"
#include "GameLogic/Weapon.h"
#include "GameLogic/Module/MissileAIUpdate.h"
#include "GameLogic/Module/AIUpdate.h"	// GeneralsX @feature dhaap 27/12/2026 ModernCookOff
#include "GameLogic/Locomotor.h"
#include "Common/GameUtility.h"
#include "Common/Player.h"
#include "GameLogic/Module/PhysicsUpdate.h"
#include "W3DDevice/GameClient/W3DEffekseer.h"
#include "W3DDevice/GameClient/W3DNukeFX.h"
#include "W3DDevice/GameClient/W3DParticleCannonFX.h"
#include "W3DDevice/GameClient/W3DFireLights.h"
#include "W3DDevice/GameClient/W3DDustTrails.h"
#include "GameLogic/TerrainLogic.h"
#include "WW3D2/camera.h"
#include "WW3D2/line3d.h"
#include "W3DDevice/GameClient/W3DDisplay.h"
#include "W3DDevice/GameClient/W3DScene.h"
#include "W3DDevice/GameClient/W3DDynamicLight.h"
#include "W3DDevice/GameClient/BaseHeightMap.h"
#include "WW3D2/ww3d.h"
#include "WWMath/sphere.h"
#include "WWMath/obbox.h"

// GeneralsX @build dhaap 26/12/2026 windows.h defines these as (empty) macros; this file uses the names
#undef near
#undef far

namespace
{
	enum Kind { KIND_MISSILE, KIND_SHELL };

	struct Track
	{
		DrawableID drawID = INVALID_DRAWABLE_ID;
		Kind kind = KIND_SHELL;
		UnsignedInt seenMs = 0;
		Bool wanted = false;			///< seen this frame
		Bool heroic = false;			// GeneralsX @bugfix dhaap 25/12/2026 heroic red: the stock exhaust is a "Heroic*" one (VeterancyProjectileExhaust): red flame
		Bool heroicTrail = false;		///< and its trail is a red streak, not grey smoke
		Bool ballistic = false;			///< big missile (rocket artillery): heavier, longer trail
		Real halfLength = 2.0f;			///< nozzle offset behind the drawn origin
		Bool measured = false;			///< halfLength taken from the drawn model
		Real scale = 1.0f;				///< size class (1 = small rocket)
		Coord3D lastNozzle = { 0.0f, 0.0f, 0.0f };
		Bool hasNozzle = false;
		Real smokeCarry = 0.0f;			///< path length since the last smoke puff
		Real flameCarry = 0.0f;			///< flame particles owed (fractional)
		Real seed = 0.0f;
		Int shownFrames = 0;
		// GeneralsX @feature dhaap 17/12/2026 ModernProjectiles : home-made rockets (GLA rocket buggy) wobble and
		// kick on the way out. Purely cosmetic: a client instance offset of the drawn model, fading out before the impact.
		Bool homemade = false;
		UnsignedInt bornMs = 0;
		Real wobAmp = 0.0f, wobW1 = 0.0f, wobW2 = 0.0f, wobP1 = 0.0f, wobP2 = 0.0f, wobRatio = 0.0f;
		Bool setInstance = false;			///< render frames decorated while visible (dev catch)
		// GeneralsX @feature dhaap 24/12/2026 ModernMissileLaunch: the drawn missile eases off the launcher (slow, then a hard catch-up) along the
		// logic path it lags behind; the lag is gone, with no jump, after easeT seconds. Logic (and the impact) is untouched.
		Bool ease = false;
		UnsignedInt litFrame = 0;		///< dev: logic frame the track began
		Coord3D litPos = { 0.0f, 0.0f, 0.0f };
		UnsignedInt easeFrame = 0;		///< logic frame of ignition (the clock: logic time, so the lag follows the flight at any game speed)
		Real easeT = 0.0f, easeV0 = -1.0f, easeVmax = 0.0f;	///< seconds; drawn start speed (units/s, < 0: a share of easeVmax)
		std::vector<Vector3> easePath;		///< drawn (unlagged) positions since ignition
		std::vector<Vector3> easeDir;		///< the missile's heading at each of them
		std::vector<Real> easeLen;			///< path length up to each of them
		ParticleSystemID smoke = INVALID_PARTICLE_SYSTEM_ID;
		ParticleSystemID flame = INVALID_PARTICLE_SYSTEM_ID;
		ParticleSystemID redBody = INVALID_PARTICLE_SYSTEM_ID;	// GeneralsX @bugfix dhaap 25/12/2026 heroic red: under the flame: light alone added to pale sand turns white, so a heroic flame has an opaque red body
		ParticleSystemID stockExhaust = INVALID_PARTICLE_SYSTEM_ID;	///< stopped by us (restarted if we let go while it burns)
		std::vector<ParticleSystemID> stockBone;	///< the model's own additive bone systems (SparksMedium spark spray), stopped by us
		Int boneScans = 0;	///< bone systems appear with the first draws: look a few frames
	};

	std::vector<Track> s_tracks;
	// GeneralsX @feature dhaap 25/12/2026 ModernMissileLaunch: missiles seen burning while not decorated (too far, over the budget, or the classic view was on
	// a frame ago): their launch is over, so they get no ease when a track starts for them in mid flight
	std::unordered_set<UnsignedInt> s_litBefore;
	Int s_centreAge[3] = { 0, 0, 0 };
	// GeneralsX @feature dhaap 25/12/2026 dev "catch spawned": the missile of the unit the dev "attack" command ordered
	ObjectID s_devProducer = INVALID_ID;
	Int s_prodAge = 0;			///< logic frames since that missile's motor lit (0 = none in flight)
	Coord3D s_prodLaunch = { 0.0f, 0.0f, 0.0f };
	DrawableID s_prodID = INVALID_DRAWABLE_ID;
	UnsignedInt s_prodSeen = 0;	///< logic frame that missile was last seen
	DrawableID s_centreID[3] = { INVALID_DRAWABLE_ID, INVALID_DRAWABLE_ID, INVALID_DRAWABLE_ID };	///< dev catch: per kind (0 any, 1 missile, 2 shell)
	const ParticleSystemTemplate *s_flameTemplate = nullptr;
	const ParticleSystemTemplate *s_smokeTemplate = nullptr;
	Bool s_templatesLooked = false;
	UnsignedInt s_lastMs = 0;
	UnsignedInt s_lastLogMs = 0;

	// tuning: GX_PROJFX=flameSize,flameAlpha,smokeAlpha,smokeSize,smokeLife,light,smokeSpacing
	Bool s_tuned = false;
	// GeneralsX @tweak dhaap 18/12/2026 user: a clearer missile smoke trail -> smoke alpha 1.0 -> 1.35, size 1.1, life 1.2
	Real s_flameSize = 1.0f, s_flameAlpha = 1.0f, s_smokeAlpha = 1.35f, s_smokeSize = 1.1f, s_smokeLife = 1.2f, s_light = 1.0f, s_smokeSpacing = 1.0f;
	Int s_log = 0;
	Int s_debugColour = 0;	///< GX_PROJFX_DEBUG=1: smoke pure red, flame pure green (locate them numerically in shots)
	Real s_easeTime = 0.8f;	// GeneralsX @feature dhaap 24/12/2026 ModernMissileLaunch: GX_PROJFX_EASE=<seconds> (dev; 0 = off)
	Real s_wobble = 1.0f;	///< GX_PROJFX_WOBBLE=<scale>[,all]: home-made rocket wobble (all = every small missile, dev)
	Bool s_homemadeAll = false;
	Int s_seenProjectiles = 0, s_seenMissiles = 0, s_seenBurning = 0, s_seenEmitFrames = 0;	///< dev log counters

	const Int MAX_DECORATED = 32;			///< missiles with our effects, nearest the camera
	const Real MAX_CAMERA_DIST = 1600.0f;
	const UnsignedInt FORGET_MS = 1500;
	const char *const SMOKE_SPRITE = "EXCloud01.tga";	///< soft round cloud (ModernVehicleDust)
	const char *const FLAME_SPRITE = "EXexplo03.tga";	///< fireball texture of the stock flame bits

	void loadTuning()
	{
		if (s_tuned)
			return;
		s_tuned = true;
		if (const char *e = getenv("GX_PROJFX"))
			sscanf(e, "%f,%f,%f,%f,%f,%f,%f", &s_flameSize, &s_flameAlpha, &s_smokeAlpha, &s_smokeSize, &s_smokeLife, &s_light, &s_smokeSpacing);
		if (const char *w = getenv("GX_PROJFX_WOBBLE"))
		{
			s_wobble = (Real)atof(w);
			s_homemadeAll = strstr(w, "all") != nullptr;
		}
		if (const char *ea = getenv("GX_PROJFX_EASE"))
			s_easeTime = (Real)atof(ea);
		if (const char *dbg = getenv("GX_PROJFX_DEBUG"))
			s_debugColour = atoi(dbg);
		const char *l = getenv("GX_PROJFX_LOG");
		s_log = l ? atoi(l) : 0;
	}

	void lookTemplates()
	{
		if (s_templatesLooked)
			return;
		s_templatesLooked = true;
		// the flame bits: an additive, non-"fire" / non-"muzzle" named template, so ModernFireLights neither clusters a fire
		// light nor a muzzle flash on it (the motor has its own light)
		s_flameTemplate = TheParticleSystemManager->findTemplate("InfernoTrail");
		s_smokeTemplate = TheParticleSystemManager->findTemplate("TechnicalDust");
		if (s_smokeTemplate == nullptr)
			s_smokeTemplate = TheParticleSystemManager->findTemplate("RocketBuggyDust");
		if (s_flameTemplate == nullptr)
			s_flameTemplate = s_smokeTemplate;
		if (s_log > 0)
			fprintf(stderr, "GX_PROJFX templates flame %s smoke %s\n", s_flameTemplate ? "found" : "missing", s_smokeTemplate ? "found" : "missing");
	}

	void clearKeys(ParticleSystem *sys)
	{
		for (Int k = 0; k < MAX_KEYFRAMES; ++k)
		{
			sys->m_alphaKey[k].var.setRange(0.0f, 0.0f);
			sys->m_alphaKey[k].frame = 0;
			sys->m_colorKey[k].color.red = sys->m_colorKey[k].color.green = sys->m_colorKey[k].color.blue = 0.0f;
			sys->m_colorKey[k].frame = 0;
		}
	}

	/// common per-instance setup of a client system that only emits through emitModern
	void baseSetup(ParticleSystem *sys)
	{
		sys->m_startSizeRate.setRange(0.0f, 0.0f);
		sys->m_angleZ.setRange(0.0f, 6.28f);
		sys->m_angularDamping.setRange(0.99f, 0.99f);
		sys->m_gravity = 0.0f;
		sys->m_colorScale.setRange(0.0f, 0.0f);
		sys->m_burstDelay.setRange(1000.0f, 1000.0f);
		sys->m_burstCount.setRange(0.0f, 0.0f);
		sys->m_initialDelay.setRange(0.0f, 0.0f);
		sys->m_emissionVolumeType = ParticleSystemInfo::SPHERE;
		sys->m_isEmissionVolumeHollow = false;
		sys->m_isEmitAboveGroundOnly = false;
		sys->m_isParticleUpTowardsEmitter = false;
		sys->m_windMotion = ParticleSystemInfo::WIND_MOTION_NOT_USED;
		sys->m_driftVelocity.x = sys->m_driftVelocity.y = sys->m_driftVelocity.z = 0.0f;
		sys->m_emissionVelocityType = ParticleSystemInfo::OUTWARD;
		clearKeys(sys);
		sys->setSaveable(FALSE);
		// effectively forever (destroyed when the projectile is gone). Not 0: on a template with a finite SystemLifetime that
		// ends the system as soon as it has no particles
		sys->setSystemLifetime(0x3fffffff);
		sys->stop();				// no 30 Hz emission of its own
	}

	// GeneralsX @feature dhaap 18/12/2026 animated sprites (scripts/tooling/make_flipbooks.py): the gas billows, tears and
	// thins by itself over the particle's life. Dev: GX_PROJFX_BOOK=0 draws the old still sprites.
	const Real BOOK_SIZE = 1.3f;	///< the gas fills less of its cell than the still sprites do
	Bool useBooks()
	{
		static const Bool on = !(getenv("GX_PROJFX_BOOK") && atoi(getenv("GX_PROJFX_BOOK")) == 0);
		return on;
	}

	void smokeBook(ParticleSystem *sys, Real start = 0.0f, Real end = 1.0f)
	{
		sys->m_particleTypeName = useBooks() ? "GXSmokeFB.tga" : SMOKE_SPRITE;
		if (!useBooks())
			return;
		sys->setFlipbook(4, 4, start, end);
		sys->setSizeMultiplier(BOOK_SIZE);
		sys->m_angleZ.setRange(-0.9f, 0.9f);	// its light is baked from above: tilt, never upside down
		sys->setTurnMode(ParticleSystem::TURN_FREE);	// GeneralsX @feature dhaap 28/12/2026 ModernSmokeLighting: the light follows the turn (applied when drawn)
	}

	// GeneralsX @feature dhaap 26/12/2026 sparks and glowing splinters: thin, pointed, along their own motion (GXSparkFB).
	// They were the whole-fireball sprite at a few pixels: orange lumps all around a blast (user report: blocky).
	void sparkBook(ParticleSystem *sys)
	{
		sys->m_particleTypeName = "GXSparkFB.tga";
		sys->setFlipbook(2, 4);
		sys->setMotionSprite(TRUE);
		sys->setSizeMultiplier(1.0f);
		sys->m_shaderType = ParticleSystemInfo::ADDITIVE;
	}

	void fireBook(ParticleSystem *sys)
	{
		sys->m_particleTypeName = useBooks() ? "GXFireFB.tga" : FLAME_SPRITE;
		if (!useBooks())
			return;
		sys->setFlipbook(3, 4);
		sys->setSizeMultiplier(BOOK_SIZE);
		// the colour of the burning gas is in the sprite
		for (Int k = 0; k < 2; ++k)
			sys->m_colorKey[k].color.red = sys->m_colorKey[k].color.green = sys->m_colorKey[k].color.blue = 1.0f;
	}

	/// motor flame: short-lived additive bits that ride with the missile (drift = its velocity), overlapping into a hot core
	ParticleSystem *createFlame(const Track &t, Bool redBody = false)
	{
		ParticleSystem *sys = TheParticleSystemManager->createParticleSystem(s_flameTemplate, FALSE);
		if (sys == nullptr)
			return nullptr;
		GraphicsMaster::markModernOnly((UnsignedInt)sys->getSystemID());	// GeneralsX @feature dhaap 25/12/2026 hidden while the classic view is on
		baseSetup(sys);
		sys->m_particleTypeName = FLAME_SPRITE;
		sys->m_shaderType = ParticleSystemInfo::ADDITIVE;
		sys->m_particleType = ParticleSystemInfo::PARTICLE;
		sys->m_lifetime.setRange(2.0f, 3.0f);
		const Real s = t.scale * s_flameSize;
		sys->m_startSize.setRange(0.7f * s, 1.0f * s);
		sys->m_sizeRate.setRange(0.1f * s, 0.2f * s);
		sys->m_sizeRateDamping.setRange(0.8f, 0.9f);
		sys->m_angularRateZ.setRange(-0.3f, 0.3f);
		sys->m_velDamping.setRange(0.85f, 0.9f);
		sys->m_emissionVolume.sphere.radius = 0.15f * s;
		sys->m_emissionVelocity.outward.speed.setRange(0.0f, 0.15f * s);
		sys->m_emissionVelocity.outward.otherSpeed.setRange(0.0f, 0.0f);
		const Real a = s_flameAlpha;
		// white-yellow core cooling to orange; additive, so alpha is the brightness
		sys->m_alphaKey[0].var.setRange(0.65f * a, 0.8f * a); sys->m_alphaKey[0].frame = 0;
		sys->m_alphaKey[1].var.setRange(0.45f * a, 0.6f * a); sys->m_alphaKey[1].frame = 1;
		sys->m_alphaKey[2].var.setRange(0.0f, 0.0f); sys->m_alphaKey[2].frame = 3;
		sys->m_colorKey[0].color.red = 1.0f; sys->m_colorKey[0].color.green = 0.78f; sys->m_colorKey[0].color.blue = 0.50f;
		sys->m_colorKey[0].frame = 0;
		sys->m_colorKey[1].color.red = 0.95f; sys->m_colorKey[1].color.green = 0.42f; sys->m_colorKey[1].color.blue = 0.14f;
		sys->m_colorKey[1].frame = 2;
		if (s_debugColour)
			for (Int k = 0; k < 2; ++k) { sys->m_colorKey[k].color.red = 0.0f; sys->m_colorKey[k].color.green = 1.0f; sys->m_colorKey[k].color.blue = 0.0f; }
		sys->setBlastReactive(FALSE);
		if (t.ballistic && useBooks() && !redBody)
		{
			// a booster burns wide and bright enough to show the gas in its flame
			fireBook(sys);
			sys->setFlipbook(3, 4, 0.12f, 0.6f);
			sys->m_lifetime.setRange(2.0f, 4.0f);
			sys->m_alphaKey[0].var.setRange(0.9f, 1.0f);
			sys->m_alphaKey[1].var.setRange(0.7f, 0.9f);
			sys->m_alphaKey[2].frame = 4;
			sys->setSizeMultiplier(1.6f * BOOK_SIZE);
		}
		if (t.heroic && !s_debugColour)
		{
			// GeneralsX @bugfix dhaap 25/12/2026 heroic red: the stock look of a heroic unit's missile
			sys->m_colorKey[0].color.red = 1.0f; sys->m_colorKey[0].color.green = 0.30f; sys->m_colorKey[0].color.blue = 0.20f;
			sys->m_colorKey[1].color.red = 1.0f; sys->m_colorKey[1].color.green = 0.07f; sys->m_colorKey[1].color.blue = 0.04f;
			if (redBody)
			{
				sys->m_particleTypeName = SMOKE_SPRITE;
				sys->m_shaderType = ParticleSystemInfo::ALPHA;
				sys->setShortSoftFade(TRUE);
				sys->m_lifetime.setRange(3.0f, 5.0f);
				sys->m_colorKey[0].color.green = 0.06f; sys->m_colorKey[0].color.blue = 0.03f;
				sys->m_colorKey[1].color.green = 0.03f; sys->m_colorKey[1].color.blue = 0.02f;
				sys->m_alphaKey[0].var.setRange(0.85f, 0.95f);
				sys->m_alphaKey[1].var.setRange(0.7f, 0.85f); sys->m_alphaKey[1].frame = 2;
				sys->m_alphaKey[2].frame = 5;
			}
			sys->m_colorKey[1].frame = 2;
		}
		return sys;
	}

	/// smoke trail: soft, lit alpha puffs left along the path; small at the nozzle, widen, linger, drift with the breeze
	ParticleSystem *createSmoke(const Track &t)
	{
		ParticleSystem *sys = TheParticleSystemManager->createParticleSystem(s_smokeTemplate, FALSE);
		if (sys == nullptr)
			return nullptr;
		GraphicsMaster::markModernOnly((UnsignedInt)sys->getSystemID());	// GeneralsX @feature dhaap 25/12/2026 hidden while the classic view is on
		baseSetup(sys);
		smokeBook(sys, 0.14f, 0.55f);
		if (useBooks())
			sys->setSizeMultiplier(0.95f + 0.60f * t.scale);	// the puffs must overlap into one body of smoke
		sys->m_shaderType = ParticleSystemInfo::ALPHA;
		sys->m_particleType = ParticleSystemInfo::PARTICLE;
		// GeneralsX @tweak dhaap 18/12/2026 user: the amount of smoke follows the missile's size (t.scale: 0.8 a small
		// AA / ATGM missile .. 1.6 a big rocket, 2.2 ballistic): a thin short wisp behind a small one, a dense lasting trail
		// behind a big one (size and puff spacing already scale with it)
		const Real amount = std::min(1.3f, std::max(0.7f, 0.55f + 0.3f * t.scale));
		const Real life = s_smokeLife * (t.ballistic ? 1.6f : (0.55f + 0.45f * t.scale));
		sys->m_lifetime.setRange(40.0f * life, 65.0f * life);
		const Real s = t.scale * s_smokeSize;
		const Real fat = t.ballistic ? 2.0f : 1.0f;	// a booster's plume is wider than its body from the nozzle on
		sys->m_startSize.setRange(0.6f * s * fat, (t.homemade ? 1.2f : 0.9f) * s * fat);
		sys->m_sizeRate.setRange(0.12f * s, t.homemade ? 0.16f * s : 0.18f * s);
		sys->m_sizeRateDamping.setRange(0.965f, 0.975f);
		sys->m_angularRateZ.setRange(-0.01f, 0.01f);
		sys->m_velDamping.setRange(0.93f, 0.96f);
		sys->m_emissionVolume.sphere.radius = 0.25f * s;
		sys->m_emissionVelocity.outward.speed.setRange(0.02f, 0.10f * s);
		sys->m_emissionVelocity.outward.otherSpeed.setRange(0.0f, 0.0f);
		const Real a = std::min(1.0f, 0.75f * s_smokeAlpha * amount);
		sys->m_alphaKey[0].var.setRange(0.5f * a, 0.6f * a); sys->m_alphaKey[0].frame = 0;	// no gap behind the flame
		sys->m_alphaKey[1].var.setRange(0.85f * a, a); sys->m_alphaKey[1].frame = 3;	// thin at the nozzle, densest a little behind
		sys->m_alphaKey[2].var.setRange(0.62f * a, 0.74f * a); sys->m_alphaKey[2].frame = (UnsignedInt)(25.0f * life);
		sys->m_alphaKey[3].var.setRange(0.28f * a, 0.38f * a); sys->m_alphaKey[3].frame = (UnsignedInt)(44.0f * life);
		sys->m_alphaKey[4].var.setRange(0.0f, 0.0f); sys->m_alphaKey[4].frame = (UnsignedInt)(65.0f * life);
		// motor exhaust smoke: warm light grey near the flame, a neutral pale grey as it thins
		sys->m_colorKey[0].color.red = 0.82f; sys->m_colorKey[0].color.green = 0.80f; sys->m_colorKey[0].color.blue = 0.77f;
		sys->m_colorKey[0].frame = 0;
		sys->m_colorKey[1].color.red = 0.88f; sys->m_colorKey[1].color.green = 0.88f; sys->m_colorKey[1].color.blue = 0.87f;
		sys->m_colorKey[1].frame = (UnsignedInt)(40.0f * life);
		if (t.heroic)
		{
			// GeneralsX @bugfix dhaap 25/12/2026 heroic red: the motor lights the newest smoke red (longer where stock draws a red streak), then it is plain smoke
			const UnsignedInt redFrames = t.heroicTrail ? 11u : 4u;
			sys->m_colorKey[0].color.red = 0.95f; sys->m_colorKey[0].color.green = 0.22f; sys->m_colorKey[0].color.blue = 0.16f;
			sys->m_colorKey[1].color.red = 0.88f; sys->m_colorKey[1].color.green = t.heroicTrail ? 0.52f : 0.68f; sys->m_colorKey[1].color.blue = t.heroicTrail ? 0.47f : 0.65f;
			sys->m_colorKey[1].frame = redFrames;
			sys->m_colorKey[2].color.red = sys->m_colorKey[2].color.green = 0.87f; sys->m_colorKey[2].color.blue = 0.86f;
			sys->m_colorKey[2].frame = redFrames + (t.heroicTrail ? 14u : 6u);
		}
		if (s_debugColour)
			for (Int k = 0; k < 2; ++k) { sys->m_colorKey[k].color.red = 1.0f; sys->m_colorKey[k].color.green = 0.0f; sys->m_colorKey[k].color.blue = 0.0f; }
		return sys;
	}

	ParticleSystem *findSys(ParticleSystemID id)
	{
		return id != INVALID_PARTICLE_SYSTEM_ID ? TheParticleSystemManager->findParticleSystem(id) : nullptr;
	}

	/// immediate: remove the particles now (option switched off); else let the trail fade out
	void destroySystem(ParticleSystemID &id, Bool immediate)
	{
		if (ParticleSystem *sys = findSys(id))
		{
			if (immediate)
				deleteInstance(sys);	// called outside the manager's update / draw loops
			else
				sys->destroy();
		}
		id = INVALID_PARTICLE_SYSTEM_ID;
	}

	void releaseTrack(Track &t, Bool immediate)
	{
		if (t.setInstance && TheGameClient != nullptr)
			if (Drawable *d = TheGameClient->findDrawableByID(t.drawID))
				d->setInstanceMatrix(nullptr);
		t.setInstance = false;
		destroySystem(t.flame, immediate);
		destroySystem(t.redBody, immediate);
		destroySystem(t.smoke, immediate);
		// we let go of a missile that still burns (budget, option off): give it its stock exhaust back
		if (ParticleSystem *stock = findSys(t.stockExhaust))
			stock->start();
		t.stockExhaust = INVALID_PARTICLE_SYSTEM_ID;
		for (ParticleSystemID id : t.stockBone)
			if (ParticleSystem *bone = findSys(id))
				bone->start();
		t.stockBone.clear();
	}

	Real hash01(Real x)
	{
		const Real s = sinf(x * 12.9898f) * 43758.5453f;
		return s - floorf(s);
	}

	/// breeze drift in units / logic frame (as ModernVehicleDust)
	void breeze(Real &wx, Real &wy)
	{
		Real dirX = 0.6f, dirY = 0.8f, k = 1.0f;
		if (TheScriptEngine != nullptr)
		{
			const BreezeInfo &info = TheScriptEngine->getBreezeInfo();
			const Real len = sqrtf(info.m_directionVec.x * info.m_directionVec.x + info.m_directionVec.y * info.m_directionVec.y);
			if (len > 0.001f) { dirX = info.m_directionVec.x / len; dirY = info.m_directionVec.y / len; }
			const Real def = 0.07f * PI / 4.0f;
			k = std::min(1.8f, std::max(0.5f, sqrtf(std::max(0.0f, info.m_intensity / def))));
		}
		wx = dirX * 0.16f * k;
		wy = dirY * 0.16f * k;
	}

	// ---- bullet impacts (stage 3) ----------------------------------------------------------------------------------------------
	// Shared client systems (stopped; emitModern only): sparks (additive), a grey puff off hard surfaces, terrain dust on the
	// ground. Impacts come from GameClient::s_bulletHitHook at logic time and are drawn at once; capped per render frame and
	// skipped far from the camera.
	ParticleSystemID s_sparkSys = INVALID_PARTICLE_SYSTEM_ID;
	ParticleSystemID s_puffSys = INVALID_PARTICLE_SYSTEM_ID;
	ParticleSystemID s_dustSys = INVALID_PARTICLE_SYSTEM_ID;
	const ParticleSystemTemplate *s_sparkTemplate = nullptr;
	Vector3 s_camPos(0.0f, 0.0f, 0.0f), s_camForward(0.0f, 0.0f, -1.0f);
	Bool s_hooksOn = false;
	Int s_impactsThisFrame = 0, s_burstsThisFrame = 0;
	// GeneralsX @feature dhaap 28/12/2026 (blind review: the glow on the ground is gone after one frame while the ball still burns)
	// the light of a fireball follows its fire: full while the gas burns, falling as it turns to soot, flickering with it
	struct BallLight { Coord3D pos; UnsignedInt born; Real life, scale, rise, phase; };
	std::vector<BallLight> s_ballLights;
	Int s_impactLog = 0;
	const Int MAX_IMPACTS_PER_FRAME = 24;
	const Real IMPACT_MAX_DIST = 1300.0f;

	Int s_impactMade = 0;
	Coord3D s_lastHit;

	ParticleSystem *impactSystem(ParticleSystemID &id, Int which)
	{
		if (ParticleSystem *sys = findSys(id))
			return sys;
		const ParticleSystemTemplate *tmpl = which == 0 ? (s_sparkTemplate ? s_sparkTemplate : s_flameTemplate) : s_smokeTemplate;
		if (tmpl == nullptr)
			return nullptr;
		ParticleSystem *sys = TheParticleSystemManager->createParticleSystem(tmpl, FALSE);
		if (sys == nullptr)
			return nullptr;
		GraphicsMaster::markModernOnly((UnsignedInt)sys->getSystemID());	// GeneralsX @feature dhaap 25/12/2026 hidden while the classic view is on
		baseSetup(sys);
		sys->m_particleType = ParticleSystemInfo::PARTICLE;
		// impacts sit on a hull or the ground: the default 14-unit soft-particle fade would dissolve them whole
		sys->setShortSoftFade(TRUE);
		if (which == 0)
		{
			// sparks: tiny hot bits thrown off the hit, falling, gone in a few frames
			sparkBook(sys);
			sys->m_lifetime.setRange(4.0f, 9.0f);
			sys->m_startSize.setRange(3.2f, 5.5f);
			sys->m_sizeRate.setRange(-0.08f, -0.04f);
			sys->m_sizeRateDamping.setRange(1.0f, 1.0f);
			sys->m_velDamping.setRange(0.86f, 0.92f);
			sys->m_gravity = -0.12f;
			sys->m_emissionVolume.sphere.radius = 0.2f;
			sys->m_emissionVelocity.outward.speed.setRange(1.0f, 2.4f);
			sys->m_alphaKey[0].var.setRange(0.9f, 1.0f); sys->m_alphaKey[0].frame = 0;
			sys->m_alphaKey[1].var.setRange(0.0f, 0.0f); sys->m_alphaKey[1].frame = 7;
			sys->m_colorKey[0].color.red = 1.0f; sys->m_colorKey[0].color.green = 0.85f; sys->m_colorKey[0].color.blue = 0.55f;
			sys->m_colorKey[1].color.red = 1.0f; sys->m_colorKey[1].color.green = 0.45f; sys->m_colorKey[1].color.blue = 0.15f;
			sys->m_colorKey[1].frame = 5;
			if (s_debugColour)
				for (Int k = 0; k < 2; ++k) { sys->m_colorKey[k].color.red = 0.0f; sys->m_colorKey[k].color.green = 1.0f; sys->m_colorKey[k].color.blue = 0.0f; }
			sys->setBlastReactive(FALSE);
		}
		else
		{
			// puff / dust: small soft lit cloud, quick to bloom, short to linger
			smokeBook(sys, 0.08f, 0.6f);
			sys->m_shaderType = ParticleSystemInfo::ALPHA;
			sys->m_lifetime.setRange(18.0f, 32.0f);
			sys->m_startSize.setRange(3.5f, 5.0f);
			sys->m_sizeRate.setRange(0.4f, 0.6f);
			sys->m_sizeRateDamping.setRange(0.9f, 0.93f);
			sys->m_velDamping.setRange(0.85f, 0.9f);
			sys->m_angularRateZ.setRange(-0.02f, 0.02f);
			sys->m_emissionVolume.sphere.radius = 0.4f;
			sys->m_emissionVelocity.outward.speed.setRange(0.05f, 0.25f);
			sys->m_driftVelocity.z = 0.03f;
			sys->m_alphaKey[0].var.setRange(0.0f, 0.0f); sys->m_alphaKey[0].frame = 0;
			sys->m_alphaKey[1].var.setRange(0.7f, 0.8f); sys->m_alphaKey[1].frame = 2;
			sys->m_alphaKey[2].var.setRange(0.38f, 0.45f); sys->m_alphaKey[2].frame = 12;
			sys->m_alphaKey[3].var.setRange(0.0f, 0.0f); sys->m_alphaKey[3].frame = 32;
		}
		if (const char *e = getenv("GX_PROJFX_IMPACT"))
			sys->setSizeMultiplier((Real)atof(e));	// dev: impact size scale
		id = sys->getSystemID();
		return sys;
	}

	void setColour(ParticleSystem *sys, Real r, Real g, Real b)
	{
		if (s_debugColour)
		{
			r = 1.0f; g = 0.0f; b = 0.0f;
		}
		for (Int k = 0; k < 2; ++k)
		{
			sys->m_colorKey[k].color.red = r; sys->m_colorKey[k].color.green = g; sys->m_colorKey[k].color.blue = b;
		}
		sys->m_colorKey[1].frame = 20;
	}

	void onBulletHit(const Coord3D *from, const Coord3D *to, const Object *victim)
	{
		if (to == nullptr || s_smokeTemplate == nullptr || TheGlobalData == nullptr || !TheGlobalData->isModernProjectiles() || TheGlobalData->m_headless)
			return;
		if (s_impactsThisFrame >= MAX_IMPACTS_PER_FRAME)
			return;
		const Real cx = to->x - s_camPos.X, cy = to->y - s_camPos.Y, cz = to->z - s_camPos.Z;
		if (cx * cx + cy * cy + cz * cz > IMPACT_MAX_DIST * IMPACT_MAX_DIST)
			return;
		if (victim != nullptr && victim->getDrawable() != nullptr)
		{
			Drawable *vd = const_cast<Object *>(victim)->getDrawable();
			if (vd->isDrawableEffectivelyHidden() || vd->getFullyObscuredByShroud())
				return;
		}
		++s_impactsThisFrame;
		// where the round meets the target: on the victim's side facing the shooter, a little random (client RNG)
		Coord3D hit = *to;
		Real dx = 0.0f, dy = 0.0f;
		if (from != nullptr)
		{
			dx = to->x - from->x; dy = to->y - from->y;
			const Real len = sqrtf(dx * dx + dy * dy);
			if (len > 0.001f) { dx /= len; dy /= len; }
		}
		const Bool hard = victim != nullptr && (victim->isKindOf(KINDOF_VEHICLE) || victim->isKindOf(KINDOF_STRUCTURE)) && !victim->isKindOf(KINDOF_INFANTRY);
		const Bool soft = victim != nullptr && !hard;	// infantry and the rest: no sparks; dust at the feet for the rounds that miss
		const Real ground = TheTerrainLogic ? TheTerrainLogic->getGroundHeight(to->x, to->y) : to->z;
		if (hard)
		{
			// on the hull surface facing the shooter (a particle inside the hull is hidden by it): distance from the centre to
			// the footprint edge along the incoming direction, box in the victim's own frame, else the radius; plus a little
			const GeometryInfo &geo = victim->getGeometryInfo();
			Real r = geo.getMajorRadius();
			// a little spread across the face (perpendicular to the shot)
			const Real side = GameClientRandomValueReal(-0.35f, 0.35f);
			if (geo.getGeomType() == GEOMETRY_BOX && geo.getMinorRadius() > 0.01f)
			{
				const Real ang = victim->getOrientation();
				const Real c = cosf(ang), sn = sinf(ang);
				const Real lx = fabsf(dx * c + dy * sn), ly = fabsf(-dx * sn + dy * c);
				const Real k = std::max(lx / geo.getMajorRadius(), ly / geo.getMinorRadius());
				if (k > 0.001f)
					r = 1.0f / k;
				hit.x += -dy * side * geo.getMinorRadius();
				hit.y += dx * side * geo.getMinorRadius();
			}
			else
			{
				hit.x += -dy * side * r;
				hit.y += dx * side * r;
			}
			r += 0.8f;
			hit.x -= dx * r;
			hit.y -= dy * r;
			hit.z = ground + GameClientRandomValueReal(0.25f, 0.8f) * std::max(3.0f, geo.getMaxHeightAbovePosition());
		}
		else
		{
			if (soft)
			{
				if (GameClientRandomValueReal(0.0f, 1.0f) > 0.35f)
					return;
				const Real r = 1.5f + victim->getGeometryInfo().getMajorRadius();
				hit.x += GameClientRandomValueReal(-r, r) + dx * r * 0.5f;
				hit.y += GameClientRandomValueReal(-r, r) + dy * r * 0.5f;
			}
			hit.z = (TheTerrainLogic ? TheTerrainLogic->getGroundHeight(hit.x, hit.y) : ground) + 0.3f;
		}
		if (const char *e = getenv("GX_PROJFX_IMPZ"))
			hit.z += (Real)atof(e);	// dev: lift impacts (occlusion test)
		if (hard)
		{
			if (ParticleSystem *sp = impactSystem(s_sparkSys, 0))
				s_impactMade += sp->emitModern(hit, hit, GameClientRandomValue(2, 5));
			if (ParticleSystem *pf = impactSystem(s_puffSys, 1))
			{
				setColour(pf, 0.68f, 0.66f, 0.62f);
				s_impactMade += pf->emitModern(hit, hit, 1);
			}
		}
		else
		{
			Real amount, r, g, b;
			if (!W3DDustTrails::groundDust(hit.x, hit.y, amount, r, g, b))
				return;
			if (ParticleSystem *ds = impactSystem(s_dustSys, 1))
			{
				setColour(ds, r, g, b);
				s_impactMade += ds->emitModern(hit, hit, amount > 0.6f ? 2 : 1);
			}
		}
		s_lastHit = hit;
		++s_impactLog;
	}

	// ---- tank shells (stage 4) ------------------------------------------------------------------------------------------------
	// A tank gun shot is over in a blink: a muzzle blast of smoke that hangs in front of the gun, a ring of dust kicked off
	// the ground by the blast, the spent case thrown out of the turret, and the shell itself as a short hot streak (a tracer
	// pellet / glowing slug). A kinetic hit on armour throws sparks. All client particles; the shell and its flight are stock.
	struct Shell { DrawableID id; Coord3D last; Bool seen; Line3DClass *streak; Bool artillery; Int frames; Bool launched; Bool heroic; Line3DClass *more[2] = { nullptr, nullptr }; };
	std::vector<Shell> s_shells;
	ParticleSystemID s_muzzleSmokeSys = INVALID_PARTICLE_SYSTEM_ID, s_slugSys = INVALID_PARTICLE_SYSTEM_ID;
	ParticleSystemID s_casingSys = INVALID_PARTICLE_SYSTEM_ID, s_blastDustSys = INVALID_PARTICLE_SYSTEM_ID;
	ParticleSystemID s_redFlashSys = INVALID_PARTICLE_SYSTEM_ID;	///< body of a heroic gun flash
	ParticleSystemID s_flashSys = INVALID_PARTICLE_SYSTEM_ID, s_clodSys = INVALID_PARTICLE_SYSTEM_ID, s_columnSys = INVALID_PARTICLE_SYSTEM_ID;	// stage 5
	ParticleSystemID s_fireballSys = INVALID_PARTICLE_SYSTEM_ID, s_burstSmokeSys = INVALID_PARTICLE_SYSTEM_ID;
	ParticleSystemID s_heavyFireSys = INVALID_PARTICLE_SYSTEM_ID, s_heavySmokeSys = INVALID_PARTICLE_SYSTEM_ID;	// heavy warheads
	// GeneralsX @feature dhaap 24/12/2026 ModernFireballs: flash, fire, the fire's smoke, burning fragments, their smoke, embers
	ParticleSystemID s_xFlashSys = INVALID_PARTICLE_SYSTEM_ID, s_xFireSys = INVALID_PARTICLE_SYSTEM_ID, s_xSmokeSys = INVALID_PARTICLE_SYSTEM_ID;
	ParticleSystemID s_xFragSys = INVALID_PARTICLE_SYSTEM_ID, s_xTrailSys = INVALID_PARTICLE_SYSTEM_ID, s_xEmberSys = INVALID_PARTICLE_SYSTEM_ID;
	struct DevPoint { Coord3D pos; Int age; } s_devPoint[3] = {};	// [2]: dev "fx" (only devMark sets it)	///< dev catch: last artillery muzzle / impact, frames since (0 = none)
	const Int MAX_SHELLS = 48;
	const Real CASING_GRAVITY = -0.12f;
	Int s_shellLog = 0, s_casingLog = 0, s_shellHitLog = 0;
	Real s_streakGain = 0.9f;

	Bool isArtilleryShell(const Drawable *d)
	{
		// stage 5: lobbed gun artillery (Inferno / Nuke cannon, artillery barrage) gets a bigger blast and a fainter streak
		const char *nm = d->getTemplate()->getName().str();
		return strstr(nm, "InfernoTankShell") != nullptr || strstr(nm, "CannonShell") != nullptr || strstr(nm, "ArtilleryBarrageShell") != nullptr
			|| strstr(nm, "StrategyCenterArtilleryShell") != nullptr;
	}

	Bool isTankShell(const Drawable *d)
	{
		const char *nm = d->getTemplate()->getName().str();
		return strstr(nm, "TankShell") != nullptr || isArtilleryShell(d);
	}

	ParticleSystem *shellSystem(ParticleSystemID &id, Int which)
	{
		static const Int skip = getenv("GX_PROJFX_SKIP") ? atoi(getenv("GX_PROJFX_SKIP")) : 0;	// dev: bit <which> set = not drawn
		if (skip & (1 << which))
			return nullptr;
		if (ParticleSystem *sys = findSys(id))
			return sys;
		const ParticleSystemTemplate *tmpl = (which == 1 || which == 4 || which == 7 || which == 9 || which == 11 || which == 12 || which == 14 || which == 16 || which == 17) ? s_flameTemplate : s_smokeTemplate;
		if (tmpl == nullptr)
			return nullptr;
		ParticleSystem *sys = TheParticleSystemManager->createParticleSystem(tmpl, FALSE);
		if (sys == nullptr)
			return nullptr;
		GraphicsMaster::markModernOnly((UnsignedInt)sys->getSystemID());	// GeneralsX @feature dhaap 25/12/2026 hidden while the classic view is on
		baseSetup(sys);
		sys->m_particleType = ParticleSystemInfo::PARTICLE;
		sys->setShortSoftFade(TRUE);
		if (which == 0)
		{
			// muzzle blast smoke: thick at first, spreads and hangs, lit grey
			smokeBook(sys);
			sys->m_shaderType = ParticleSystemInfo::ALPHA;
			sys->m_lifetime.setRange(40.0f, 70.0f);
			sys->m_startSize.setRange(5.0f, 7.5f);
			sys->m_sizeRate.setRange(0.6f, 0.9f);
			sys->m_sizeRateDamping.setRange(0.93f, 0.95f);
			sys->m_velDamping.setRange(0.88f, 0.92f);
			sys->m_angularRateZ.setRange(-0.02f, 0.02f);
			sys->m_emissionVolume.sphere.radius = 1.0f;
			sys->m_emissionVelocity.outward.speed.setRange(0.2f, 0.8f);
			sys->m_driftVelocity.z = 0.04f;
			sys->m_alphaKey[0].var.setRange(0.0f, 0.0f); sys->m_alphaKey[0].frame = 0;
			sys->m_alphaKey[1].var.setRange(0.35f, 0.65f); sys->m_alphaKey[1].frame = 3;
			sys->m_alphaKey[2].var.setRange(0.22f, 0.45f); sys->m_alphaKey[2].frame = 25;
			sys->m_alphaKey[3].var.setRange(0.0f, 0.0f); sys->m_alphaKey[3].frame = 70;
			setColour(sys, 0.8f, 0.78f, 0.75f);
		}
		else if (which == 1)
		{
			// the shell in flight: a hot pellet smeared into a short streak (soft round additive dots along the frame's path;
			// the star-shaped spark sprite read as a row of asterisks)
			sys->m_particleTypeName = SMOKE_SPRITE;
			sys->m_shaderType = ParticleSystemInfo::ADDITIVE;
			sys->m_lifetime.setRange(1.0f, 2.0f);
			sys->m_startSize.setRange(1.4f, 1.7f);
			sys->m_sizeRate.setRange(-0.5f, -0.4f);
			sys->m_emissionVolume.sphere.radius = 0.0f;
			sys->m_emissionVelocity.outward.speed.setRange(0.0f, 0.0f);
			sys->m_alphaKey[0].var.setRange(1.0f, 1.0f); sys->m_alphaKey[0].frame = 0;
			sys->m_alphaKey[1].var.setRange(0.0f, 0.0f); sys->m_alphaKey[1].frame = 2;
			sys->m_colorKey[0].color.red = 1.0f; sys->m_colorKey[0].color.green = 0.88f; sys->m_colorKey[0].color.blue = 0.62f;
			sys->m_colorKey[1].color.red = 1.0f; sys->m_colorKey[1].color.green = 0.55f; sys->m_colorKey[1].color.blue = 0.2f;
			sys->m_colorKey[1].frame = 2;
			sys->setBlastReactive(FALSE);
		}
		else if (which == 2)
		{
			// spent case: brass, tumbling, falling (velocity, lifetime and fade set per throw)
			// (EXShell.tga has no alpha: it is meant for additive glints and showed as a pale quad; a small soft dot instead)
			sys->m_particleTypeName = SMOKE_SPRITE;
			sys->m_shaderType = ParticleSystemInfo::ALPHA;
			sys->m_startSize.setRange(1.5f, 1.8f);
			sys->m_sizeRate.setRange(0.0f, 0.0f);
			sys->m_angularRateZ.setRange(-0.25f, 0.25f);
			sys->m_velDamping.setRange(0.995f, 0.995f);
			sys->m_gravity = CASING_GRAVITY;
			sys->m_emissionVolumeType = ParticleSystemInfo::POINT;
			sys->m_emissionVelocityType = ParticleSystemInfo::ORTHO;
			setColour(sys, 0.72f, 0.56f, 0.26f);
			sys->setBlastReactive(FALSE);
		}
		else if (which == 4 || which == 17)
		{
			// muzzle flash: burning propellant gas thrown out of the barrel, a tongue that is gone in a few frames
			sys->m_shaderType = ParticleSystemInfo::ADDITIVE;
			sys->m_lifetime.setRange(3.0f, 5.0f);
			sys->m_startSize.setRange(3.0f, 4.5f);
			sys->m_sizeRate.setRange(0.5f, 0.9f);
			sys->m_sizeRateDamping.setRange(0.8f, 0.85f);
			sys->m_velDamping.setRange(0.7f, 0.8f);
			sys->m_angularRateZ.setRange(-0.05f, 0.05f);
			sys->m_emissionVolumeType = ParticleSystemInfo::POINT;
			sys->m_emissionVelocityType = ParticleSystemInfo::ORTHO;
			sys->m_alphaKey[0].var.setRange(0.9f, 1.0f); sys->m_alphaKey[0].frame = 0;
			sys->m_alphaKey[1].var.setRange(0.55f, 0.7f); sys->m_alphaKey[1].frame = 2;
			sys->m_alphaKey[2].var.setRange(0.0f, 0.0f); sys->m_alphaKey[2].frame = 6;
			sys->m_colorKey[0].color.red = 1.0f; sys->m_colorKey[0].color.green = 0.86f; sys->m_colorKey[0].color.blue = 0.6f;
			sys->m_colorKey[1].color.red = 0.9f; sys->m_colorKey[1].color.green = 0.4f; sys->m_colorKey[1].color.blue = 0.13f;
			sys->m_colorKey[1].frame = 4;
			if (which == 17)
			{
				// GeneralsX @bugfix dhaap 25/12/2026 heroic red: the opaque red body under a heroic gun's flash
				sys->m_particleTypeName = SMOKE_SPRITE;
				sys->m_shaderType = ParticleSystemInfo::ALPHA;
				sys->m_colorKey[0].color.red = sys->m_colorKey[1].color.red = 1.0f;
				sys->m_colorKey[0].color.green = 0.06f; sys->m_colorKey[1].color.green = 0.03f;
				sys->m_colorKey[0].color.blue = 0.03f; sys->m_colorKey[1].color.blue = 0.02f;
			}
			else
				fireBook(sys);
			sys->setBlastReactive(FALSE);
		}
		else if (which == 5)
		{
			// earth thrown up by an impact: small dark clods on ballistic paths
			sys->m_particleTypeName = SMOKE_SPRITE;
			sys->m_shaderType = ParticleSystemInfo::ALPHA;
			sys->m_lifetime.setRange(22.0f, 38.0f);
			sys->m_startSize.setRange(0.5f, 1.7f);	// crumbs: bigger ones read as balls
			sys->m_sizeRate.setRange(0.0f, 0.02f);
			sys->m_velDamping.setRange(0.97f, 0.99f);
			sys->m_gravity = -0.11f;
			sys->m_emissionVolumeType = ParticleSystemInfo::POINT;
			sys->m_emissionVelocityType = ParticleSystemInfo::ORTHO;
			sys->m_alphaKey[0].var.setRange(1.0f, 1.0f); sys->m_alphaKey[0].frame = 0;
			sys->m_alphaKey[1].var.setRange(1.0f, 1.0f); sys->m_alphaKey[1].frame = 24;
			sys->m_alphaKey[2].var.setRange(0.0f, 0.0f); sys->m_alphaKey[2].frame = 38;
			sys->setBlastReactive(FALSE);
		}
		else if (which == 7)
		{
			// burst fireball: burning gas, white-yellow for a blink, orange, deep red, then swallowed by its own smoke
			sys->m_shaderType = ParticleSystemInfo::ADDITIVE;
			sys->m_lifetime.setRange(8.0f, 14.0f);
			sys->m_sizeRate.setRange(0.5f, 0.9f);
			sys->m_sizeRateDamping.setRange(0.8f, 0.85f);
			sys->m_velDamping.setRange(0.78f, 0.85f);
			sys->m_angularRateZ.setRange(-0.04f, 0.04f);
			sys->m_emissionVelocity.outward.speed.setRange(0.1f, 0.6f);
			sys->m_driftVelocity.z = 0.12f;
			sys->m_alphaKey[0].var.setRange(0.45f, 0.6f); sys->m_alphaKey[0].frame = 0;	// several overlap: brighter ones clip to a white disc
			sys->m_alphaKey[1].var.setRange(0.5f, 0.65f); sys->m_alphaKey[1].frame = 6;
			sys->m_alphaKey[2].var.setRange(0.0f, 0.0f); sys->m_alphaKey[2].frame = 14;
			sys->m_colorKey[0].color.red = 1.0f; sys->m_colorKey[0].color.green = 0.78f; sys->m_colorKey[0].color.blue = 0.45f;
			sys->m_colorKey[1].color.red = 0.8f; sys->m_colorKey[1].color.green = 0.28f; sys->m_colorKey[1].color.blue = 0.07f;
			sys->m_colorKey[1].frame = 6;
			fireBook(sys);
			sys->setBlastReactive(FALSE);
		}
		else if (which == 8)
		{
			// burst smoke: dark soot at first, greying as it thins and rises
			smokeBook(sys);
			sys->m_shaderType = ParticleSystemInfo::ALPHA;
			sys->m_lifetime.setRange(40.0f, 70.0f);
			sys->m_sizeRate.setRange(0.4f, 0.7f);
			sys->m_sizeRateDamping.setRange(0.94f, 0.96f);
			sys->m_velDamping.setRange(0.84f, 0.9f);
			sys->m_angularRateZ.setRange(-0.02f, 0.02f);
			sys->m_emissionVelocity.outward.speed.setRange(0.2f, 0.9f);
			sys->m_driftVelocity.z = 0.14f;
			sys->m_alphaKey[0].var.setRange(0.0f, 0.0f); sys->m_alphaKey[0].frame = 0;
			sys->m_alphaKey[1].var.setRange(0.05f, 0.15f); sys->m_alphaKey[1].frame = 4;	// the fireball is seen first
			sys->m_alphaKey[2].var.setRange(0.7f, 0.88f); sys->m_alphaKey[2].frame = 11;
			sys->m_alphaKey[3].var.setRange(0.35f, 0.5f); sys->m_alphaKey[3].frame = 32;
			sys->m_alphaKey[4].var.setRange(0.0f, 0.0f); sys->m_alphaKey[4].frame = 70;
			sys->m_colorKey[0].color.red = 0.30f; sys->m_colorKey[0].color.green = 0.28f; sys->m_colorKey[0].color.blue = 0.26f;
			sys->m_colorKey[1].color.red = 0.60f; sys->m_colorKey[1].color.green = 0.58f; sys->m_colorKey[1].color.blue = 0.55f;
			sys->m_colorKey[1].frame = 45;
		}
		else if (which == 9)
		{
			// heavy warhead fireball: a short-lived ball of burning gas, swallowed by its own smoke in about a second
			sys->m_shaderType = ParticleSystemInfo::ADDITIVE;
			sys->m_lifetime.setRange(22.0f, 30.0f);
			sys->m_sizeRate.setRange(0.5f, 0.9f);
			sys->m_sizeRateDamping.setRange(0.9f, 0.93f);
			sys->m_velDamping.setRange(0.82f, 0.88f);
			sys->m_angularRateZ.setRange(-0.03f, 0.03f);
			sys->m_driftVelocity.z = 0.15f;	// hot gas rises
			sys->m_alphaKey[0].var.setRange(0.75f, 0.9f); sys->m_alphaKey[0].frame = 0;
			sys->m_alphaKey[1].var.setRange(0.6f, 0.75f); sys->m_alphaKey[1].frame = 12;
			sys->m_alphaKey[2].var.setRange(0.0f, 0.0f); sys->m_alphaKey[2].frame = 30;
			sys->m_colorKey[0].color.red = 1.0f; sys->m_colorKey[0].color.green = 0.85f; sys->m_colorKey[0].color.blue = 0.6f;
			sys->m_colorKey[1].color.red = 0.85f; sys->m_colorKey[1].color.green = 0.4f; sys->m_colorKey[1].color.blue = 0.15f;
			sys->m_colorKey[1].frame = 14;
			fireBook(sys);
			sys->setBlastReactive(FALSE);
		}
		else if (which == 10)
		{
			// heavy warhead smoke: shot up by the blast and the heat, it slows, spreads and drifts off with the wind
			// (colour, rise and size per burst)
			smokeBook(sys);
			sys->m_shaderType = ParticleSystemInfo::ALPHA;
			sys->m_lifetime.setRange(300.0f, 420.0f);	// still there when the next salvo lands (Scud reload: 10 s)
			sys->m_sizeRate.setRange(0.35f, 0.7f);
			sys->m_sizeRateDamping.setRange(0.985f, 0.99f);
			sys->m_velDamping.setRange(0.93f, 0.95f);
			sys->m_angularRateZ.setRange(-0.006f, 0.006f);
			sys->m_emissionVolumeType = ParticleSystemInfo::POINT;
			sys->m_emissionVelocityType = ParticleSystemInfo::ORTHO;
			sys->m_alphaKey[0].var.setRange(0.0f, 0.0f); sys->m_alphaKey[0].frame = 0;
			sys->m_alphaKey[1].var.setRange(0.08f, 0.15f); sys->m_alphaKey[1].frame = 10;	// the fireball is seen first
			sys->m_alphaKey[2].var.setRange(0.75f, 0.9f); sys->m_alphaKey[2].frame = 26;
			sys->m_alphaKey[3].var.setRange(0.42f, 0.52f); sys->m_alphaKey[3].frame = 150;
			sys->m_alphaKey[4].var.setRange(0.0f, 0.0f); sys->m_alphaKey[4].frame = 420;
		}
		else if (which == 11)
		{
			// GeneralsX @feature dhaap 24/12/2026 ModernFireballs: the flash of the detonation, gone in a few frames
			// (the hot first frames of the fire sprite: the cloud sprite drew a square under additive blending)
			fireBook(sys);
			sys->setFlipbook(3, 4, 0.0f, 0.25f);
			sys->m_shaderType = ParticleSystemInfo::ADDITIVE;
			sys->m_lifetime.setRange(4.0f, 6.0f);
			sys->m_sizeRate.setRange(0.9f, 1.3f);
			sys->m_sizeRateDamping.setRange(0.7f, 0.75f);
			sys->m_emissionVolumeType = ParticleSystemInfo::POINT;
			sys->m_emissionVelocityType = ParticleSystemInfo::ORTHO;
			sys->m_alphaKey[0].var.setRange(0.85f, 0.95f); sys->m_alphaKey[0].frame = 0;
			sys->m_alphaKey[1].var.setRange(0.0f, 0.0f); sys->m_alphaKey[1].frame = 4;
			sys->m_colorKey[0].color.red = 1.0f; sys->m_colorKey[0].color.green = 1.0f; sys->m_colorKey[0].color.blue = 0.8f;
			sys->m_colorKey[1].color.red = 1.0f; sys->m_colorKey[1].color.green = 0.85f; sys->m_colorKey[1].color.blue = 0.5f;
			sys->m_colorKey[1].frame = 4;
			sys->setBlastReactive(FALSE);
		}
		else if (which == 12 || which == 16)
		{
			// GeneralsX @feature dhaap 24/12/2026 ModernFireballs: burning gas (12) / embers burning on after a big blast (16); keys and life per burst
			if (which == 12)
			{
				fireBook(sys);
				if (useBooks())
					sys->setFlipbook(3, 4, 0.06f, 1.0f);
				sys->m_shaderType = ParticleSystemInfo::ADDITIVE;
			}
			else
			{
				// small fires where burning fuel fell: they lick and flicker (a glowing lump standing still looked like a block)
				fireBook(sys);
				sys->setFlipbook(3, 4, 0.0f, 0.75f);
				sys->setFlipbookPeriod(34.0f);
				sys->m_shaderType = ParticleSystemInfo::ADDITIVE;
			}
			sys->m_sizeRateDamping.setRange(0.84f, 0.88f);	// bursts open, then only rolls
			sys->m_velDamping.setRange(0.86f, 0.9f);
			sys->m_angularRateZ.setRange(-0.04f, 0.04f);
			sys->m_emissionVolumeType = ParticleSystemInfo::POINT;
			sys->m_emissionVelocityType = ParticleSystemInfo::ORTHO;
			sys->setBlastReactive(FALSE);
		}
		else if (which == 13)
		{
			// GeneralsX @feature dhaap 24/12/2026 ModernFireballs: the fire's own smoke: lit by it from inside at first, soot as it burns out, grey as it thins
			smokeBook(sys);
			sys->m_shaderType = ParticleSystemInfo::ALPHA;
			sys->m_sizeRateDamping.setRange(0.965f, 0.975f);
			sys->m_velDamping.setRange(0.88f, 0.92f);
			sys->m_angularRateZ.setRange(-0.01f, 0.01f);
			sys->m_emissionVolumeType = ParticleSystemInfo::POINT;
			sys->m_emissionVelocityType = ParticleSystemInfo::ORTHO;
		}
		else if (which == 14)
		{
			// GeneralsX @feature dhaap 24/12/2026 ModernFireballs: burning fragments thrown out on arcs
			sparkBook(sys);
			sys->m_sizeRate.setRange(-0.02f, -0.01f);
			sys->m_velDamping.setRange(0.965f, 0.975f);
			sys->m_gravity = -0.12f;
			sys->m_emissionVolumeType = ParticleSystemInfo::POINT;
			sys->m_emissionVelocityType = ParticleSystemInfo::ORTHO;
			sys->m_colorKey[0].color.red = 1.0f; sys->m_colorKey[0].color.green = 0.72f; sys->m_colorKey[0].color.blue = 0.4f;
			sys->m_colorKey[1].color.red = 0.9f; sys->m_colorKey[1].color.green = 0.42f; sys->m_colorKey[1].color.blue = 0.14f;
			sys->m_colorKey[1].frame = 24;
			sys->m_colorKey[2].color.red = 0.0f; sys->m_colorKey[2].color.green = 0.0f; sys->m_colorKey[2].color.blue = 0.0f;	// cools to nothing
			sys->m_colorKey[2].frame = 40;
			sys->setBlastReactive(FALSE);
		}
		else if (which == 15)
		{
			// GeneralsX @feature dhaap 24/12/2026 ModernFireballs: the smoke a burning fragment leaves along its path (each puff shows when the fragment passes)
			smokeBook(sys, 0.1f, 0.8f);
			sys->m_shaderType = ParticleSystemInfo::ALPHA;
			sys->m_sizeRate.setRange(0.06f, 0.1f);
			sys->m_sizeRateDamping.setRange(0.98f, 0.99f);
			sys->m_velDamping.setRange(0.9f, 0.9f);
			sys->m_emissionVolumeType = ParticleSystemInfo::POINT;
			sys->m_emissionVelocityType = ParticleSystemInfo::ORTHO;
			sys->m_driftVelocity.z = 0.03f;
			setColour(sys, 0.15f, 0.14f, 0.13f);
			sys->setBlastReactive(FALSE);
		}
		else if (which == 6)
		{
			// impact dust column: shot up with the earth, opens out, sinks back and drifts for a couple of seconds
			smokeBook(sys);
			sys->m_shaderType = ParticleSystemInfo::ALPHA;
			sys->m_lifetime.setRange(50.0f, 85.0f);
			sys->m_startSize.setRange(6.0f, 12.0f);
			sys->m_sizeRate.setRange(0.6f, 1.2f);
			sys->m_sizeRateDamping.setRange(0.94f, 0.96f);
			sys->m_velDamping.setRange(0.86f, 0.9f);
			sys->m_angularRateZ.setRange(-0.02f, 0.02f);
			sys->m_emissionVolumeType = ParticleSystemInfo::POINT;
			sys->m_emissionVelocityType = ParticleSystemInfo::ORTHO;
			sys->m_alphaKey[0].var.setRange(0.1f, 0.2f); sys->m_alphaKey[0].frame = 0;
			sys->m_alphaKey[1].var.setRange(0.8f, 0.95f); sys->m_alphaKey[1].frame = 6;
			sys->m_alphaKey[2].var.setRange(0.45f, 0.55f); sys->m_alphaKey[2].frame = 30;
			sys->m_alphaKey[3].var.setRange(0.0f, 0.0f); sys->m_alphaKey[3].frame = 85;
		}
		else
		{
			// blast dust: pushed out low over the ground by the muzzle blast (velocity set per puff)
			smokeBook(sys);
			sys->m_shaderType = ParticleSystemInfo::ALPHA;
			sys->m_lifetime.setRange(30.0f, 50.0f);
			sys->m_startSize.setRange(3.0f, 4.5f);
			sys->m_sizeRate.setRange(0.35f, 0.5f);
			sys->m_sizeRateDamping.setRange(0.92f, 0.94f);
			sys->m_velDamping.setRange(0.86f, 0.9f);
			sys->m_angularRateZ.setRange(-0.02f, 0.02f);
			sys->m_emissionVolumeType = ParticleSystemInfo::POINT;
			sys->m_emissionVelocityType = ParticleSystemInfo::ORTHO;
			sys->m_alphaKey[0].var.setRange(0.0f, 0.0f); sys->m_alphaKey[0].frame = 0;
			sys->m_alphaKey[1].var.setRange(0.6f, 0.7f); sys->m_alphaKey[1].frame = 3;
			sys->m_alphaKey[2].var.setRange(0.3f, 0.38f); sys->m_alphaKey[2].frame = 20;
			sys->m_alphaKey[3].var.setRange(0.0f, 0.0f); sys->m_alphaKey[3].frame = 50;
		}
		if (s_debugColour && which != 1 && which != 4 && which != 7 && which != 9)
			setColour(sys, which == 2 ? 0.0f : 1.0f, which == 2 ? 1.0f : 0.0f, 0.0f);
		id = sys->getSystemID();
		return sys;
	}

	void setOrtho(ParticleSystem *sys, Real vx, Real vy, Real vz, Real jitter)
	{
		sys->m_emissionVelocity.ortho.x.setRange(vx - jitter, vx + jitter);
		sys->m_emissionVelocity.ortho.y.setRange(vy - jitter, vy + jitter);
		sys->m_emissionVelocity.ortho.z.setRange(vz - jitter * 0.5f, vz + jitter * 0.5f);
	}

	/// a tongue along the barrel: fast bits from the muzzle out, narrowing with distance
	void gunFlash(const Coord3D &muzzle, const Vector3 &dir, Int n, Real big, Bool heroic)
	{
		for (Int layer = heroic ? 0 : 1; layer < 2; ++layer)
		{
			ParticleSystem *fl = layer == 0 ? shellSystem(s_redFlashSys, 17) : shellSystem(s_flashSys, 4);
			if (fl == nullptr)
				continue;
			const RGBColor k0 = fl->m_colorKey[0].color, k1 = fl->m_colorKey[1].color;
			if (heroic && layer == 1)
			{
				// GeneralsX @bugfix dhaap 25/12/2026 heroic red: a small hot core in the red gas (shared system: its colours go back below)
				fl->m_colorKey[0].color.red = 1.0f; fl->m_colorKey[0].color.green = 0.80f; fl->m_colorKey[0].color.blue = 0.66f;
				fl->m_colorKey[1].color.red = 1.0f; fl->m_colorKey[1].color.green = 0.30f; fl->m_colorKey[1].color.blue = 0.18f;
			}
			const Real wide = heroic ? (layer == 0 ? 1.3f : 0.85f) : 1.0f;
			const Real reach = heroic ? 0.55f : 1.0f;	// solid gas far from the muzzle looks like a blob of paint: keep it on the barrel
			for (Int k = 0; k < n; ++k)
			{
				const Real f = (Real)k / (Real)n;
				const Real v = (0.4f + 2.0f * f) * big * reach, j = (0.12f + 0.35f * f) * big;	// opens into a cone
				fl->m_startSize.setRange((2.9f - 1.6f * f) * big * wide, (3.7f - 1.9f * f) * big * wide);
				setOrtho(fl, dir.X * v, dir.Y * v, dir.Z * v, j);
				const Real d = 7.0f * f * big * reach - (heroic ? 0.8f * big : 0.0f);
				const Coord3D p = { muzzle.x + dir.X * d, muzzle.y + dir.Y * d, muzzle.z + dir.Z * d };
				fl->emitModern(p, p, 1);
			}
			fl->m_colorKey[0].color = k0; fl->m_colorKey[1].color = k1;
		}
	}

	// GeneralsX @bugfix dhaap 25/12/2026 heroic red: was this shell fired by a unit whose weapon has its own fire effect at the unit's level (VeterancyFireFX = HEROIC ...)
	Bool heroicShell(const Drawable *d, const Object *shell)
	{
		const Object *gun = TheGameLogic ? TheGameLogic->findObjectByID(shell->getProducerID()) : nullptr;
		if (gun == nullptr)
			return false;
		for (Int s = 0; s < WEAPONSLOT_COUNT; ++s)
		{
			const Weapon *w = gun->getWeaponInWeaponSlot((WeaponSlotType)s);
			const ThingTemplate *p = w ? w->getTemplate()->getProjectileTemplate() : nullptr;
			if (p != nullptr && p->getName() == d->getTemplate()->getName() && W3DProjectileFX::isHeroicFire(gun, s))
				return true;
		}
		return false;
	}

	/// first sight of a shell: muzzle smoke, blast dust, the spent case
	void shellLaunch(Object *obj, const Coord3D &muzzle, const Vector3 &dir, Bool artillery, Bool heroic)
	{
		// only a gun on the ground blasts: a shell born in the air (off-map barrage, aircraft) has no muzzle here
		Object *tank = TheGameLogic ? TheGameLogic->findObjectByID(obj->getProducerID()) : nullptr;
		if (tank == nullptr || tank->isKindOf(KINDOF_AIRCRAFT) || !(tank->isKindOf(KINDOF_VEHICLE) || tank->isKindOf(KINDOF_STRUCTURE)))
			return;
		++s_shellLog;
		const Real big = artillery ? 1.7f : 1.0f;
		if (s_log > 2)	// dev: catch muzzle / impact for tank guns as well
		{
			s_devPoint[0].pos = muzzle; s_devPoint[0].age = 1;
		}
		if (artillery)
		{
			W3DFireLights::addMuzzleFlash(Vector3(muzzle.x, muzzle.y, muzzle.z), 2.0f, heroic);	// a heavy gun lights its surroundings
			s_devPoint[0].pos = muzzle; s_devPoint[0].age = 1;
		}
		gunFlash(muzzle, dir, artillery ? 12 : (heroic ? 9 : 6), big * (heroic && !artillery ? 1.3f : 1.0f), heroic);
		if (heroic && !artillery)
			W3DFireLights::addMuzzleFlash(Vector3(muzzle.x, muzzle.y, muzzle.z), 1.2f, true);
		if (ParticleSystem *sm = shellSystem(s_muzzleSmokeSys, 0))
		{
			// the blast cloud forms in front of the muzzle
			const Coord3D near = { muzzle.x + dir.X * 3.0f * big, muzzle.y + dir.Y * 3.0f * big, muzzle.z + dir.Z * 3.0f * big };
			const Coord3D ahead = { muzzle.x + dir.X * 10.0f * big, muzzle.y + dir.Y * 10.0f * big, muzzle.z + dir.Z * 10.0f * big };
			// a howitzer's blast cloud is wider than the vehicle
			// many puffs of uneven size thrown out at uneven speed, drifting off with the breeze: a torn cloud, not a ball
			if (artillery) { sm->m_startSize.setRange(2.5f, 6.5f); sm->m_sizeRate.setRange(0.2f, 0.65f); sm->m_emissionVolume.sphere.radius = 3.0f; sm->m_emissionVelocity.outward.speed.setRange(0.2f, 2.2f); }
			else { sm->m_startSize.setRange(2.5f, 6.0f); sm->m_sizeRate.setRange(0.3f, 0.85f); sm->m_emissionVolume.sphere.radius = 1.5f; sm->m_emissionVelocity.outward.speed.setRange(0.1f, 1.3f); }
			Real wx, wy;
			breeze(wx, wy);
			sm->m_driftVelocity.x = wx; sm->m_driftVelocity.y = wy;
			const Int made = sm->emitModern(near, ahead, artillery ? 30 : 18);
			if (s_log > 1)
			{
				const Coord3D *tp = tank->getPosition();
				fprintf(stderr, "GX_PROJFX launch %s smoke %d muzzle (%.1f,%.1f,%.1f) dir (%.2f,%.2f,%.2f) unit (%.1f,%.1f,%.1f)\n", obj->getTemplate()->getName().str(), made,
					muzzle.x, muzzle.y, muzzle.z, dir.X, dir.Y, dir.Z, tp->x, tp->y, tp->z);
			}
		}
		// blast dust off the ground under and in front of the muzzle
		const Real ground = TheTerrainLogic ? TheTerrainLogic->getGroundHeight(muzzle.x, muzzle.y) : muzzle.z;
		Real amount, r, g, b;
		if (muzzle.z - ground < (artillery ? 45.0f : 14.0f) &&	// a raised howitzer barrel ends ~36 units up
			 W3DDustTrails::groundDust(muzzle.x + dir.X * 4.0f, muzzle.y + dir.Y * 4.0f, amount, r, g, b))
		{
			if (ParticleSystem *ds = shellSystem(s_blastDustSys, 3))
			{
				setColour(ds, r * 0.78f, g * 0.76f, b * 0.72f);
				if (artillery) ds->m_startSize.setRange(5.0f, 9.0f); else ds->m_startSize.setRange(3.0f, 5.5f);
				const Real h2 = sqrtf(dir.X * dir.X + dir.Y * dir.Y);
				const Real fx = h2 > 0.01f ? dir.X / h2 : 1.0f, fy = h2 > 0.01f ? dir.Y / h2 : 0.0f;
				const Int n = (amount > 0.6f ? 10 : 7) + (artillery ? 6 : 0);
				for (Int k = 0; k < n; ++k)
				{
					const Real a = 6.2832f * ((Real)k + GameClientRandomValueReal(0.0f, 0.6f)) / (Real)n;
					const Real cx = cosf(a), cy = sinf(a);
					// the blast pushes hardest along the barrel
					const Real push = (0.9f + 0.9f * std::max(0.0f, cx * fx + cy * fy)) * (artillery ? 1.4f : 1.0f);
					Coord3D p = { muzzle.x + fx * 3.0f + cx * 2.0f, muzzle.y + fy * 3.0f + cy * 2.0f, 0.0f };
					p.z = (TheTerrainLogic ? TheTerrainLogic->getGroundHeight(p.x, p.y) : ground) + 2.5f;	// off the ground: no hard cut line
					setOrtho(ds, cx * push, cy * push, 0.06f, 0.15f);
					ds->emitModern(p, p, 1);
				}
			}
		}
		// spent case out of the turret rear, falling to the ground beside the tank
		if (!tank->isKindOf(KINDOF_VEHICLE))
			return;
		if (ParticleSystem *cs = shellSystem(s_casingSys, 2))
		{
			const Coord3D *tp = tank->getPosition();
			const GeometryInfo &geo = tank->getGeometryInfo();
			const Real h2 = sqrtf(dir.X * dir.X + dir.Y * dir.Y);
			const Real fx = h2 > 0.01f ? dir.X / h2 : 1.0f, fy = h2 > 0.01f ? dir.Y / h2 : 0.0f;
			const Real sideSign = GameClientRandomValueReal(0.0f, 1.0f) < 0.5f ? -1.0f : 1.0f;
			const Real height = std::max(3.0f, geo.getMaxHeightAbovePosition() * 0.85f);
			Coord3D p = { tp->x - fx * geo.getMajorRadius() * 0.25f, tp->y - fy * geo.getMajorRadius() * 0.25f, tp->z + height };
			const Real vz = GameClientRandomValueReal(0.8f, 1.1f);
			const Real vb = GameClientRandomValueReal(0.25f, 0.4f), vs = GameClientRandomValueReal(0.35f, 0.55f) * sideSign;
			setOrtho(cs, -fx * vb - fy * vs, -fy * vb + fx * vs, vz, 0.0f);
			// fall time to the ground: z(t) = h + vz t + g t^2 / 2 (gravity per frame), then a short fade
			const Real gz = -CASING_GRAVITY;
			const Real fall = (vz + sqrtf(vz * vz + 2.0f * gz * height)) / gz;
			const Real life = std::max(6.0f, fall);
			cs->m_lifetime.setRange(life, life);
			cs->m_alphaKey[0].var.setRange(1.0f, 1.0f); cs->m_alphaKey[0].frame = 0;
			cs->m_alphaKey[1].var.setRange(1.0f, 1.0f); cs->m_alphaKey[1].frame = (UnsignedInt)std::max(1.0f, life - 2.0f);
			cs->m_alphaKey[2].var.setRange(0.0f, 0.0f); cs->m_alphaKey[2].frame = (UnsignedInt)life;
			cs->emitModern(p, p, 1);
			++s_casingLog;
		}
	}


	// GeneralsX @feature dhaap 24/12/2026 ModernMissileLaunch: does this missile ease off its launcher, and how long. Scud-class rockets keep their ballistic launch; bombs,
	// artillery shells and spray streams are not motor missiles.
	void easeSetup(Track &t, Drawable *d, Object *obj, MissileAIUpdate *m)
	{
		const char *nm = d->getTemplate()->getName().str();
		if (strstr(nm, "SCUD") != nullptr || strstr(nm, "Scud") != nullptr || strstr(nm, "Bomb") != nullptr || strstr(nm, "Shell") != nullptr
			|| strstr(nm, "Stream") != nullptr || strstr(nm, "Projectile") != nullptr || strstr(nm, "Bullet") != nullptr || strstr(nm, "Spray") != nullptr)
			return;
		Bool air = FALSE;
		if (TheGameLogic != nullptr)
			if (Object *launcher = TheGameLogic->findObjectByID(obj->getProducerID()))
				air = launcher->isKindOf(KINDOF_AIRCRAFT);
		Coord3D vel = { 0.0f, 0.0f, 0.0f };
		if (PhysicsBehavior *phys = obj->getPhysics())
			vel = *phys->getVelocity();
		const Real v = sqrtf(vel.x * vel.x + vel.y * vel.y + vel.z * vel.z) * LOGICFRAMES_PER_SECOND;
		Coord3D target = *m->getTargetPosForFX();
		if (TheGameLogic != nullptr && m->getVictimIDForFX() != INVALID_ID)
			if (Object *victim = TheGameLogic->findObjectByID(m->getVictimIDForFX()))
				target = *victim->getPosition();
		const Coord3D *p = obj->getPosition();
		const Real dist = sqrtf((target.x - p->x) * (target.x - p->x) + (target.y - p->y) * (target.y - p->y) + (target.z - p->z) * (target.z - p->z));
		// caught up well before the target: a short shot gets a short ease, a point-blank one none
		const Real T = std::min(s_easeTime * (air ? 1.15f : 1.0f), (air ? 0.48f : 0.4f) * dist / std::max(v, 150.0f));
		if (T < 0.15f)
			return;
		const Real k = t.homemade ? 0.5f : 1.0f;	// a buggy's ripple of small rockets kicks out faster: a long ease stacks them over the cab
		t.ease = true;
		t.easeT = k * T;
		t.easeFrame = TheGameLogic ? TheGameLogic->getFrame() : 0;
		t.easeV0 = air ? 0.3f * v : (t.homemade ? 0.35f * v : -1.0f);	// off a pylon it carries the aircraft's speed but the motor has yet to push; off a rail it starts from rest
		t.easeVmax = v;
		if (s_log > 1)
			fprintf(stderr, "GX_PROJFX ease %s air %d T %.2f v %.0f dist %.0f\n", nm, air ? 1 : 0, T, v, dist);
	}

	/// the instance transform that puts the drawn missile back along its own path by the launch lag; FALSE once caught up
	Bool easeStep(Track &t, Drawable *d, const Coord3D &vel, UnsignedInt nowMs, Matrix3D &inst)
	{
		(void)nowMs;
		const Real age = TheGameLogic ? ((Real)(TheGameLogic->getFrame() - t.easeFrame) - 1.0f + Drawable::getMotionPhase()) / (Real)LOGICFRAMES_PER_SECOND : 0.0f;
		const Real u = std::max(0.0f, age) / t.easeT;
		Matrix3D scratch;
		const Matrix3D *motion = d->getMotionTransform(scratch);
		const Vector3 P = motion->Get_Translation();
		if (u >= 1.0f || u < 0.0f)
		{
			t.ease = false;
			t.easePath.clear();
			t.easeLen.clear();
			t.easeDir.clear();
			if (!t.homemade)
				d->setInstanceMatrix(nullptr);
			return FALSE;
		}
		if (t.easePath.empty())
		{
			t.easePath.push_back(P);
			t.easeLen.push_back(0.0f);
			t.easeDir.push_back(motion->Get_X_Vector());
		}
		else
		{
			const Real seg = (P - t.easePath.back()).Length();
			if (seg > 0.25f)
			{
				t.easePath.push_back(P);
				t.easeLen.push_back(t.easeLen.back() + seg);
				t.easeDir.push_back(motion->Get_X_Vector());
			}
		}
		const Real D = t.easeLen.back() + (P - t.easePath.back()).Length();
		t.easeVmax = std::max(t.easeVmax, sqrtf(vel.x * vel.x + vel.y * vel.y + vel.z * vel.z) * LOGICFRAMES_PER_SECOND);
		const Real v0 = t.easeV0 >= 0.0f ? std::min(t.easeV0, t.easeVmax) : 0.1f * t.easeVmax;
		// lag(u) = dv T u (1-u^2)^2: drawn speed starts at v0, passes the logic speed at u = 0.45 and overtakes it by 0.8 dv at
		// u = 0.77 (the boost), then meets it again with the lag at zero (no jump, no kink in the trail)
		Real lag = (t.easeVmax - v0) * t.easeT * u * (1.0f - u * u) * (1.0f - u * u);
		lag = std::min(lag, 0.9f * D);
		if (lag < 0.05f)
			return FALSE;
		Real at = D - lag;
		// find the drawn point on the path (the live position is its last point)
		Vector3 Pd = P, dir = motion->Get_X_Vector();
		const Int n = (Int)t.easePath.size();
		for (Int i = 1; i <= n; ++i)
		{
			const Vector3 &A = t.easePath[i - 1];
			const Vector3 B = i < n ? t.easePath[i] : P;
			const Real la = t.easeLen[i - 1], lb = i < n ? t.easeLen[i] : D;
			if (at <= lb || i == n)
			{
				const Real f = lb > la ? std::max(0.0f, std::min(1.0f, (at - la) / (lb - la))) : 1.0f;
				Pd = A + (B - A) * f;
				// headed as it was when logic flew through this point (the path's own direction swings the nose while a missile drops or slides off its pylon)
				const Vector3 da = t.easeDir[i - 1], db = i < n ? t.easeDir[i] : motion->Get_X_Vector();
				dir = da + (db - da) * f;
				break;
			}
		}
		dir.Normalize();
		Vector3 off, lt;
		Matrix3D::Inverse_Rotate_Vector(*motion, Pd - P, &off);
		Matrix3D::Inverse_Rotate_Vector(*motion, dir, &lt);
		const Real yaw = std::max(-0.6f, std::min(0.6f, atan2f(lt.Y, lt.X)));
		const Real pitch = std::max(-0.6f, std::min(0.6f, -atan2f(lt.Z, sqrtf(lt.X * lt.X + lt.Y * lt.Y))));
		if (s_log > 1)
			fprintf(stderr, "GX_PROJFX easestep id %u u %.2f D %.1f lag %.1f off (%.1f,%.1f,%.1f) yaw %.2f pitch %.2f vmax %.0f\n", (unsigned)t.drawID, u, D, lag, off.X, off.Y, off.Z, yaw, pitch, t.easeVmax);
		inst.Make_Identity();
		inst.Rotate_Z(yaw);
		inst.Rotate_Y(pitch);
		inst.Set_Translation(off);
		return TRUE;
	}

	Bool fireball(const Coord3D *pos, Real scale);

	void groundBurst(const Coord3D &at, Real k = 1.0f, const Real *tint = nullptr);

	/// a shell or missile bursts (GameClient::s_shellBurstHook, in place of the stock glow ball)
	Bool shellBurst(const Coord3D *pos, Real radius)
	{
		if (pos == nullptr || s_smokeTemplate == nullptr || s_flameTemplate == nullptr)
			return FALSE;
		// GeneralsX @feature dhaap 24/12/2026 ModernFireballs: a small one of the same fireball (fire, its smoke, fragments)
		if (TheGlobalData != nullptr && TheGlobalData->isModernFireballs())
		{
			const Real k = std::min(1.6f, std::max(0.75f, radius / 9.5f));
			const Real ground = TheTerrainLogic ? TheTerrainLogic->getGroundHeight(pos->x, pos->y) : pos->z;
			if (pos->z - ground < 4.0f)
				groundBurst(*pos, 0.8f * k);	// a hit on the ground throws up a spurt of earth
			return fireball(pos, 1.4f * k);
		}
		if (s_burstsThisFrame >= MAX_IMPACTS_PER_FRAME)
			return TRUE;
		++s_burstsThisFrame;
		const Real s = std::min(1.6f, std::max(0.75f, radius / 9.5f));
		const Coord3D p = { pos->x, pos->y, pos->z + 1.0f * s };
		if (ParticleSystem *sm = shellSystem(s_burstSmokeSys, 8))
		{
			sm->m_emissionVolume.sphere.radius = 1.8f * s;
			sm->m_startSize.setRange(3.5f * s, 6.5f * s);
			sm->emitModern(p, p, 7);
		}
		if (ParticleSystem *fb = shellSystem(s_fireballSys, 7))
		{
			fb->m_emissionVolume.sphere.radius = 1.0f * s;
			fb->m_startSize.setRange(4.0f * s, 7.5f * s);
			fb->emitModern(p, p, 6);
		}
		if (ParticleSystem *sp = impactSystem(s_sparkSys, 0))
			sp->emitModern(p, p, GameClientRandomValue(4, 8));
		return TRUE;
	}

	/// an artillery shell hits the ground: earth fountain, dust column and a low skirt of dust (terrain colour)
	void groundBurst(const Coord3D &at, Real k, const Real *tint)	// k: size of the burst (1 = a howitzer shell); tint: gas colour
	{
		s_devPoint[1].pos = at; s_devPoint[1].age = 1;
		Real amount, r, g, b;
		if (TheTerrainLogic && TheTerrainLogic->isUnderwater(at.x, at.y))
			return;
		if (!W3DDustTrails::groundDust(at.x, at.y, amount, r, g, b))
		{
			amount = 0.5f; r = 0.60f; g = 0.57f; b = 0.53f;	// pavement: no driving dust, but a shell throws up stone and grit
		}
		if (tint != nullptr)
		{
			r *= tint[0]; g *= tint[1]; b *= tint[2];
		}
		const Coord3D base = { at.x, at.y, (TheTerrainLogic ? TheTerrainLogic->getGroundHeight(at.x, at.y) : at.z) + 1.5f };
		const Real sv = sqrtf(k);	// throw speeds
		const Real book = useBooks() ? BOOK_SIZE : 1.0f;
		if (ParticleSystem *cl = shellSystem(s_clodSys, 5))
		{
			cl->setSizeMultiplier(std::min(1.6f, k));
			setColour(cl, r * 0.35f, g * 0.33f, b * 0.30f);	// damp soil from below the surface is darker than the dust
			if (k > 1.5f)
				setColour(cl, r * 0.5f, g * 0.46f, b * 0.4f);	// a heavy burst digs up more than the dark top soil
			const Int n = (Int)((amount > 0.6f ? 56 : 38) * std::min(1.6f, k));
			for (Int i = 0; i < n; ++i)
			{
				const Real a = GameClientRandomValueReal(0.0f, 6.2832f), v = GameClientRandomValueReal(0.15f, 1.3f) * sv;
				setOrtho(cl, cosf(a) * v, sinf(a) * v, (GameClientRandomValueReal(0.9f, 3.0f) - 0.4f * v) * sv, 0.0f);
				cl->emitModern(base, base, 1);
			}
			cl->setSizeMultiplier(1.0f);
		}
		if (ParticleSystem *co = shellSystem(s_columnSys, 6))
		{
			setColour(co, r * 0.72f, g * 0.67f, b * 0.61f);	// darker than the surface: on pale sand a surface-coloured cloud vanishes
			co->setSizeMultiplier(book * k);
			const Int n = (Int)(24.0f * std::min(1.5f, k));
			for (Int i = 0; i < n; ++i)
			{
				const Real up = (Real)i / (Real)(n - 1);	// the top of the column is fast and narrow
				const Real a = GameClientRandomValueReal(0.0f, 6.2832f), v = GameClientRandomValueReal(0.4f, 1.1f) * (1.0f - 0.6f * up) * sv;
				setOrtho(co, cosf(a) * v, sinf(a) * v, (0.4f + 3.2f * up) * sv, 0.25f);
				co->emitModern(base, base, 1);
			}
			co->setSizeMultiplier(book);
		}
		if (ParticleSystem *ds = shellSystem(s_blastDustSys, 3))
		{
			setColour(ds, r * 1.0f, g * 0.95f, b * 0.88f);
			ds->m_startSize.setRange(4.0f, 11.0f);
			ds->setSizeMultiplier(book * k);
			const Int n = (Int)(34.0f * std::min(1.8f, k));
			for (Int i = 0; i < n; ++i)
			{
				const Real a = 6.2832f * ((Real)i + GameClientRandomValueReal(0.0f, 2.5f)) / (Real)n, v = GameClientRandomValueReal(0.6f, 3.8f) * (k > 1.5f ? 1.6f * sv : sv);	// uneven: a torn skirt, not a ring of balls
				setOrtho(ds, cosf(a) * v, sinf(a) * v, 0.08f, 0.1f);
				const Coord3D low = { base.x + cosf(a) * 3.0f * k, base.y + sinf(a) * 3.0f * k, base.z + 2.5f + 0.5f * k };	// clear of the soft ground fade, still low
				ds->emitModern(low, low, 1);
			}
			ds->setSizeMultiplier(book);
		}
	}

	/// GeneralsX @feature dhaap 24/12/2026 ModernProjectiles: a heavy warhead (Scud) bursts on the ground: a short fireball, earth and a dust skirt thrown out
	/// (groundBurst, larger), and a smoke column driven up by the heat that slows, spreads and drifts with the wind
	Bool heavyBurst(const Coord3D *pos, Int kind, Real scale)
	{
		if (pos == nullptr || s_smokeTemplate == nullptr || s_flameTemplate == nullptr)
			return FALSE;
		const Real cx = pos->x - s_camPos.X, cy = pos->y - s_camPos.Y, cz = pos->z - s_camPos.Z;
		if (cx * cx + cy * cy + cz * cz > 2500.0f * 2500.0f)
			return TRUE;	// far away: nothing (the stock burst is not wanted either)
		const Real s = 2.4f * scale;
		const Real ground = TheTerrainLogic ? TheTerrainLogic->getGroundHeight(pos->x, pos->y) : pos->z;
		const Coord3D at = { pos->x, pos->y, std::max(pos->z, ground) };
		if (s_log > 3)
			fprintf(stderr, "GX_PROJFX heavy burst kind %d scale %.1f\n", kind, scale);
		static const Real s_tints[3][3] = { { 1.0f, 1.0f, 1.0f }, { 0.92f, 1.08f, 0.72f }, { 0.94f, 0.86f, 1.12f } };
		groundBurst(at, 2.2f * scale, s_tints[kind >= 0 && kind < 3 ? kind : 0]);
		// earth thrown up in jets: each a line of soil puffs at rising speeds along one direction, so it reads as a streak
		Real amount, gr, gg, gb;
		if (!W3DDustTrails::groundDust(at.x, at.y, amount, gr, gg, gb))
		{
			gr = 0.60f; gg = 0.57f; gb = 0.53f;
		}
		if (ParticleSystem *cl = shellSystem(s_clodSys, 5))
		{
			// each jet: a dense line of crumbs at spread speeds along one direction, so it reads as a spike of soil that
			// arcs over and rains back
			const Coord3D low = { at.x, at.y, ground + 1.5f };
			for (Int j = 0; j < 11; ++j)
			{
				const Real a = GameClientRandomValueReal(0.0f, 6.2832f), tilt = GameClientRandomValueReal(0.15f, 0.75f);
				const Real speed = GameClientRandomValueReal(2.4f, 3.6f) * scale;
				const Real shade = GameClientRandomValueReal(0.42f, 0.62f);	// soil brown, not black
				setColour(cl, gr * shade, gg * shade * 0.94f, gb * shade * 0.86f);
				for (Int i = 0; i < 30; ++i)
				{
					const Real f = GameClientRandomValueReal(0.25f, 1.0f);
					cl->setSizeMultiplier(GameClientRandomValueReal(0.7f, 2.2f));
					setOrtho(cl, cosf(a) * sinf(tilt) * speed * f, sinf(a) * sinf(tilt) * speed * f, cosf(tilt) * speed * f, 0.08f);
					cl->emitModern(low, low, 1);
				}
			}
			cl->setSizeMultiplier(1.0f);
		}
		if (ParticleSystem *co = shellSystem(s_columnSys, 6))
		{
			// the dust the jets drag up: a few puffs along each, slower to stop than the burst column
			setColour(co, gr * 0.55f, gg * 0.5f, gb * 0.45f);
			const Real book = useBooks() ? BOOK_SIZE : 1.0f;
			co->setSizeMultiplier(book * 0.5f * s);
			co->m_velDamping.setRange(0.93f, 0.95f);
			for (Int j = 0; j < 8; ++j)
			{
				const Real a = GameClientRandomValueReal(0.0f, 6.2832f), tilt = GameClientRandomValueReal(0.2f, 0.7f);
				const Real speed = GameClientRandomValueReal(1.3f, 2.0f) * scale;
				for (Int i = 0; i < 4; ++i)
				{
					const Real f = 0.3f + 0.23f * (Real)i;
					setOrtho(co, cosf(a) * sinf(tilt) * speed * f, sinf(a) * sinf(tilt) * speed * f, cosf(tilt) * speed * f, 0.03f);
					co->emitModern(at, at, 1);
				}
			}
			co->m_velDamping.setRange(0.86f, 0.9f);
			co->setSizeMultiplier(book);
		}
		if (ParticleSystem *fb = shellSystem(s_heavyFireSys, 9))
		{
			// burning gas: a low, wide ball, a few tongues thrown up with it
			for (Int i = 0; i < 16; ++i)
			{
				const Real a = GameClientRandomValueReal(0.0f, 6.2832f), v = GameClientRandomValueReal(0.3f, 1.4f) * s;
				fb->m_startSize.setRange(6.0f * s, 11.0f * s);
				setOrtho(fb, cosf(a) * v, sinf(a) * v, GameClientRandomValueReal(0.2f, 1.1f) * s, 0.1f * s);
				const Real rr = i < 5 ? 0.0f : GameClientRandomValueReal(0.8f, 2.2f) * s;	// a filled core, ragged edges
				const Coord3D p = { at.x + cosf(a) * rr, at.y + sinf(a) * rr, ground + GameClientRandomValueReal(2.0f, 6.0f) * s };
				fb->emitModern(p, p, 1);
			}
		}
		if (ParticleSystem *sm = shellSystem(s_heavySmokeSys, 10))
		{
			// soot at first; toxin and anthrax gas keep a tint as they thin
			Real r0 = 0.20f, g0 = 0.18f, b0 = 0.16f, r1 = 0.55f, g1 = 0.52f, b1 = 0.48f;
			if (kind == 1) { r0 = 0.25f; g0 = 0.30f; b0 = 0.12f; r1 = 0.60f; g1 = 0.72f; b1 = 0.32f; }
			else if (kind == 2) { r0 = 0.24f; g0 = 0.19f; b0 = 0.30f; r1 = 0.60f; g1 = 0.52f; b1 = 0.74f; }
			if (s_debugColour) { r0 = r1 = 1.0f; g0 = g1 = b0 = b1 = 0.0f; }
			sm->m_colorKey[0].color.red = r0; sm->m_colorKey[0].color.green = g0; sm->m_colorKey[0].color.blue = b0; sm->m_colorKey[0].frame = 0;
			sm->m_colorKey[1].color.red = r1; sm->m_colorKey[1].color.green = g1; sm->m_colorKey[1].color.blue = b1; sm->m_colorKey[1].frame = 150;
			Real wx, wy;
			breeze(wx, wy);
			sm->m_driftVelocity.x = wx; sm->m_driftVelocity.y = wy; sm->m_driftVelocity.z = 0.02f;	// still warm: keeps rising slowly
			// a stem of fast, narrow puffs and a wide, slow base: the heat carries the middle highest
			const Int n = 30;
			for (Int i = 0; i < n; ++i)
			{
				const Real f = (Real)i / (Real)(n - 1);
				const Real a = GameClientRandomValueReal(0.0f, 6.2832f);
				const Real out = GameClientRandomValueReal(0.1f, 0.5f) * s * (1.2f - f);
				sm->m_startSize.setRange((4.0f + 3.0f * f) * s, (7.0f + 4.0f * f) * s);
				// the lowest puffs hardly rise: the column stays rooted in the burst; the high ones lean downwind (stronger wind aloft)
				setOrtho(sm, cosf(a) * out + wx * 6.0f * f, sinf(a) * out + wy * 6.0f * f, (0.05f + 1.75f * f * f + 0.3f * f) * s * GameClientRandomValueReal(0.8f, 1.15f), 0.05f * s);
				const Coord3D p = { at.x + cosf(a) * 2.5f * s * (1.0f - f), at.y + sinf(a) * 2.5f * s * (1.0f - f), ground + (1.2f + 2.0f * f) * s };
				sm->emitModern(p, p, 1);
			}
			// a low remnant that spreads slowly and outlives the column: the next salvo lands in it and its smoke merges
			sm->m_lifetime.setRange(520.0f, 640.0f);
			sm->m_alphaKey[3].var.setRange(0.38f, 0.46f); sm->m_alphaKey[3].frame = 260;
			sm->m_alphaKey[4].frame = 640;
			for (Int i = 0; i < 9; ++i)
			{
				const Real a = GameClientRandomValueReal(0.0f, 6.2832f), out = GameClientRandomValueReal(0.15f, 0.45f) * s;
				sm->m_startSize.setRange(8.0f * s, 12.0f * s);
				setOrtho(sm, cosf(a) * out, sinf(a) * out, GameClientRandomValueReal(0.05f, 0.25f) * s, 0.03f * s);
				const Coord3D p = { at.x + cosf(a) * 3.0f * s, at.y + sinf(a) * 3.0f * s, ground + 1.5f * s };
				sm->emitModern(p, p, 1);
			}
			sm->m_lifetime.setRange(300.0f, 420.0f);
			sm->m_alphaKey[3].var.setRange(0.42f, 0.52f); sm->m_alphaKey[3].frame = 150;
			sm->m_alphaKey[4].frame = 420;
		}
		if (ParticleSystem *sp = impactSystem(s_sparkSys, 0))
			sp->emitModern(at, at, 14);
		W3DFireLights::addMuzzleFlash(Vector3(at.x, at.y, at.z + 10.0f), 3.0f);
		return TRUE;
	}

	void empBurst(const Coord3D *pos, Real scale)	// GameClient::s_empHook
	{
		W3DEffekseer::burst(W3DEffekseer::LOOK_EMP, *pos, scale);
	}

	// GeneralsX @feature dhaap 24/12/2026 ModernFireballs: an explosion (vehicle, aircraft, building, bomb, missile, demo charge; GameClient::s_fireballHook from an
	/// explosion FX list, in place of its stock flame sprites): a flash, then a ball of burning gas that rolls up and turns into
	/// its own black smoke (the smoke is born in the same volume, lit orange from inside, and takes over as the fire burns out),
	/// burning fragments on arcs that trail smoke, sparks, a dust kick on the ground and, after a big one, embers that burn on.
	/// scale: 1 = a tank dying, 2.3 = a building, 3.6 = a fuel-air bomb.
	Bool fireball(const Coord3D *pos, Real scale)
	{
		if (pos == nullptr || s_smokeTemplate == nullptr || s_flameTemplate == nullptr)
			return FALSE;
		const Real cx = pos->x - s_camPos.X, cy = pos->y - s_camPos.Y, cz = pos->z - s_camPos.Z;
		if (cx * cx + cy * cy + cz * cz > 2500.0f * 2500.0f)
			return TRUE;	// far away: nothing
		if (s_burstsThisFrame >= MAX_IMPACTS_PER_FRAME)
			return TRUE;
		++s_burstsThisFrame;
		static const Real s_gain = getenv("GX_FIREBALL_SCALE") ? (Real)atof(getenv("GX_FIREBALL_SCALE")) : 1.0f;	// dev
		const Real s0 = scale * s_gain;
		const Real s = powf(s0, 1.25f);	// sizes: a bomb is much more than a tank by more than its shake says
		const Real n = std::min(2.6f, s0);	// particle counts grow slower than the size
		const Real ground = TheTerrainLogic ? TheTerrainLogic->getGroundHeight(pos->x, pos->y) : pos->z;
		const Bool onGround = pos->z - ground < 8.0f * s;
		const Coord3D at = { pos->x, pos->y, std::max(pos->z, ground) + 1.5f * s };
		if (s_log > 3)
			fprintf(stderr, "GX_PROJFX fireball scale %.2f %s\n", s, onGround ? "ground" : "air");
		const Real life = (26.0f + 14.0f * s0) * GameClientRandomValueReal(0.9f, 1.1f);	// burning time of the ball, frames
		const UnsignedInt L = (UnsignedInt)life;
		Real wx, wy;
		breeze(wx, wy);
		// GeneralsX @tweak dhaap 26/12/2026 no two alike: every blast leans its own way, rises more or less and carries more or less soot
		const Real leanA = GameClientRandomValueReal(0.0f, 6.2832f), lean = GameClientRandomValueReal(0.0f, onGround ? 0.45f : 0.7f) * s;
		const Real leanX = cosf(leanA) * lean, leanY = sinf(leanA) * lean;
		const Real rise = GameClientRandomValueReal(0.75f, 1.35f) * (onGround ? 1.0f : 0.6f);
		const Real soot = GameClientRandomValueReal(0.0f, 1.0f);
		// GeneralsX @tweak dhaap 26/12/2026 tongues of flame thrown out of the ball, each with its own smoke behind it. High explosive
		// throws more of them and further; in the air they go every way, not only along the ground
		const Bool heavy = s0 >= 2.0f;
		const Int tongues = std::min(12, (heavy ? (Int)(4.0f + 2.5f * n) : (Int)(2.0f + 1.5f * n)) + (onGround ? 0 : 4));
		Coord3D jet[12];
		for (Int i = 0; i < tongues; ++i)
		{
			const Real a = GameClientRandomValueReal(0.0f, 6.2832f), v = GameClientRandomValueReal(0.7f, 1.35f) * s;	// faster ones part from the ball and read as lumps
			jet[i].x = cosf(a) * v; jet[i].y = sinf(a) * v;
			jet[i].z = (onGround ? GameClientRandomValueReal(0.2f, 0.9f) : GameClientRandomValueReal(-0.9f, 1.3f)) * s;
		}

		if (ParticleSystem *fl = shellSystem(s_xFlashSys, 11))
		{
			fl->m_startSize.setRange(9.0f * s, 11.0f * s);
			fl->m_alphaKey[0].var.setRange(0.65f, 0.75f);
			setOrtho(fl, 0.0f, 0.0f, 0.0f, 0.0f);
			fl->emitModern(at, at, 1);
		}
		W3DFireLights::addMuzzleFlash(Vector3(at.x, at.y, at.z + 4.0f * s), 0.9f + 0.65f * s);
		// GeneralsX @feature dhaap 29/12/2026 ModernEffekseer: glowing fragments as streaks along their flight; a big blast on the ground
		// also drives a skirt of dust outward
		W3DEffekseer::burst(s0 < 0.95f || s0 == 1.4f ? W3DEffekseer::LOOK_CHIPS : W3DEffekseer::LOOK_STREAKS, at, std::min(3.2f, 0.75f * s));
		if (onGround && s0 >= 1.9f && !(TheTerrainLogic && TheTerrainLogic->isUnderwater(at.x, at.y)))
		{
			RGBColor dust;
			Real amount;
			if (!W3DDustTrails::groundDust(at.x, at.y, amount, dust.red, dust.green, dust.blue))
			{
				dust.red = 0.60f; dust.green = 0.57f; dust.blue = 0.53f;
			}
			// the ring is not lit by its shader: thrown dust catches a little more light than the ground it came from
			const RGBColor &amb = TheGlobalData->m_terrainAmbient[0], &sun = TheGlobalData->m_terrainDiffuse[0];
			dust.red *= std::min(1.0f, 0.15f + 0.8f * (amb.red + sun.red));
			dust.green *= std::min(1.0f, 0.15f + 0.8f * (amb.green + sun.green));
			dust.blue *= std::min(1.0f, 0.15f + 0.8f * (amb.blue + sun.blue));
			const Coord3D low = { at.x, at.y, ground };
			W3DEffekseer::burst(W3DEffekseer::LOOK_RING, low, std::min(4.0f, 0.55f * s), &dust);
		}
		// GeneralsX @tweak dhaap 26/12/2026 the stock lists light the ground under a blast on it only: an aircraft burst without any light
		if (!onGround && TheDisplay != nullptr)
		{
			RGBColor c;
			c.red = 1.0f; c.green = 0.62f; c.blue = 0.30f;
			TheDisplay->createLightPulse(&at, &c, 8.0f * s, (pos->z - ground) + 35.0f * s, 2, L);
		}

		// the fire's smoke first, so the fire draws over it while it burns
		if (ParticleSystem *sm = shellSystem(s_xSmokeSys, 13))
		{
			const Real smokeLife = (150.0f + 60.0f * s) * GameClientRandomValueReal(0.9f, 1.1f);
			sm->m_lifetime.setRange(0.8f * smokeLife, smokeLife);
			sm->m_colorKey[0].color.red = 0.34f; sm->m_colorKey[0].color.green = 0.22f; sm->m_colorKey[0].color.blue = 0.14f; sm->m_colorKey[0].frame = 0;
			const Real dark = 0.31f - 0.09f * soot;	// never flat black: the folds must stay readable
			sm->m_colorKey[1].color.red = dark; sm->m_colorKey[1].color.green = 0.93f * dark; sm->m_colorKey[1].color.blue = 0.87f * dark; sm->m_colorKey[1].frame = (UnsignedInt)(0.9f * life);
			sm->m_colorKey[2].color.red = dark + 0.09f; sm->m_colorKey[2].color.green = 0.97f * dark + 0.085f; sm->m_colorKey[2].color.blue = 0.93f * dark + 0.08f; sm->m_colorKey[2].frame = (UnsignedInt)(life + 50.0f);
			sm->m_colorKey[3].color.red = 0.50f; sm->m_colorKey[3].color.green = 0.48f; sm->m_colorKey[3].color.blue = 0.46f; sm->m_colorKey[3].frame = (UnsignedInt)smokeLife;
			if (s_debugColour)
				for (Int k = 0; k < 4; ++k) { sm->m_colorKey[k].color.red = 1.0f; sm->m_colorKey[k].color.green = sm->m_colorKey[k].color.blue = 0.0f; }
			sm->m_alphaKey[0].var.setRange(0.0f, 0.0f); sm->m_alphaKey[0].frame = 0;
			sm->m_alphaKey[1].var.setRange(0.22f, 0.40f); sm->m_alphaKey[1].frame = (UnsignedInt)(0.38f * life);	// the fire is seen first, then it works its way through the smoke
			sm->m_alphaKey[2].var.setRange(0.62f, 0.78f); sm->m_alphaKey[2].frame = (UnsignedInt)(0.85f * life);
			sm->m_alphaKey[3].var.setRange(0.36f, 0.48f); sm->m_alphaKey[3].frame = (UnsignedInt)(life + 0.35f * smokeLife);
			sm->m_alphaKey[4].var.setRange(0.0f, 0.0f); sm->m_alphaKey[4].frame = (UnsignedInt)smokeLife;
			sm->m_sizeRate.setRange(0.25f * sqrtf(s), 0.45f * sqrtf(s));
			sm->m_driftVelocity.x = wx * 0.6f; sm->m_driftVelocity.y = wy * 0.6f; sm->m_driftVelocity.z = 0.1f + 0.03f * s;	// the hot gas goes on rising
			const Int count = (Int)(7.0f + 4.0f * n);
			for (Int i = 0; i < count; ++i)
			{
				const Real a = GameClientRandomValueReal(0.0f, 6.2832f), r = sqrtf(GameClientRandomValueReal(0.0f, 1.0f));
				const Real out = r * GameClientRandomValueReal(0.3f, 1.15f) * s;
				sm->m_startSize.setRange(4.5f * s, 11.0f * s);
				const Real tone = GameClientRandomValueReal(0.72f, 1.35f);	// puffs of different soot: folds instead of one flat ball
				for (Int k = 1; k < 3; ++k)
				{
					const Real b = (k == 1 ? dark : dark + 0.09f) * tone;
					sm->m_colorKey[k].color.red = b; sm->m_colorKey[k].color.green = 0.95f * b; sm->m_colorKey[k].color.blue = 0.9f * b;
				}
				// the middle rises fastest: the ball rolls up into a cap
				setOrtho(sm, cosf(a) * out + leanX, sinf(a) * out + leanY, rise * (0.35f + 0.6f * (1.0f - r)) * s * GameClientRandomValueReal(0.8f, 1.2f), 0.05f * s);
				const Coord3D p = { at.x + cosf(a) * r * 2.5f * s, at.y + sinf(a) * r * 2.5f * s, at.z + GameClientRandomValueReal(-0.5f, 2.0f) * s };
				sm->emitModern(p, p, 1);
			}
			// smoke drawn out behind the tongues: arms that join them to the ball
			if (heavy || !onGround)
				for (Int i = 0; i < tongues; ++i)
					for (Int j = 0; j < 2; ++j)
					{
						const Real f = j == 0 ? 0.92f : 0.6f;
						sm->m_startSize.setRange((2.4f + 1.4f * (Real)j) * s, (3.6f + 1.6f * (Real)j) * s);
						setOrtho(sm, jet[i].x * f, jet[i].y * f, jet[i].z * f, 0.06f * s);
						const Coord3D p = { at.x + 0.6f * jet[i].x, at.y + 0.6f * jet[i].y, at.z };
						sm->emitModern(p, p, 1);
					}
			// a big one drives a column up out of the ball: narrow, fast, slowing and spreading into a cap
			if (s0 >= 2.0f)
			{
				const Int stem = (Int)(6.0f + 4.0f * n);
				for (Int i = 0; i < stem; ++i)
				{
					const Real f = (Real)i / (Real)(stem - 1);
					const Real a = GameClientRandomValueReal(0.0f, 6.2832f);
					sm->m_startSize.setRange((3.5f + 2.0f * f) * s, (5.0f + 3.0f * f) * s);
					setOrtho(sm, cosf(a) * 0.1f * s, sinf(a) * 0.1f * s, (0.6f + 1.4f * f) * s * GameClientRandomValueReal(0.9f, 1.1f), 0.04f * s);
					const Coord3D p = { at.x + cosf(a) * 0.8f * s, at.y + sinf(a) * 0.8f * s, at.z + 0.5f * s };
					sm->emitModern(p, p, 1);
				}
			}
		}

		if (s_ballLights.size() < 24 && TheGameClient != nullptr)
		{
			const BallLight b = { at, TheGameClient->getFrame(), 1.5f * life, s, rise * 0.5f * s, GameClientRandomValueReal(0.0f, 6.2832f) };
			s_ballLights.push_back(b);
		}

		if (ParticleSystem *fb = shellSystem(s_xFireSys, 12))
		{
			// The gas is heat + density (GXBlastFB): each sprite is a rolling fireball of its own that cools, sooty crests first, and hides
			// what is behind it. A few large ones; many small ones on top of each other became a flat yellow disc.
			fb->m_sizeRate.setRange(0.95f * sqrtf(s), 1.4f * sqrtf(s));
			fb->m_driftVelocity.x = fb->m_driftVelocity.y = 0.0f; fb->m_driftVelocity.z = 0.12f + 0.03f * s;
			const Int count = (Int)(5.0f + 3.0f * n);
			for (Int i = 0; i < count; ++i)
			{
				const Bool core = i < count / 3;
				const Real l = life * (core ? GameClientRandomValueReal(1.1f, 1.4f) : GameClientRandomValueReal(0.8f, 1.35f));	// burns out here and there
				fb->m_lifetime.setRange(l, l);
				// green / red = temperature, red = brightness
				const Real hot = core ? 1.0f : GameClientRandomValueReal(0.74f, 0.95f);
				fb->m_colorKey[0].color.red = 1.0f; fb->m_colorKey[0].color.green = hot; fb->m_colorKey[0].color.blue = 0.7f * hot; fb->m_colorKey[0].frame = 0;
				fb->m_colorKey[1].color.red = 1.0f; fb->m_colorKey[1].color.green = 0.92f * hot; fb->m_colorKey[1].color.blue = 0.5f * hot; fb->m_colorKey[1].frame = (UnsignedInt)((core ? 0.45f : 0.3f) * l);
				fb->m_colorKey[2].color.red = 0.85f; fb->m_colorKey[2].color.green = 0.62f * hot; fb->m_colorKey[2].color.blue = 0.3f * hot; fb->m_colorKey[2].frame = (UnsignedInt)l;
				fb->m_colorKey[3] = fb->m_colorKey[2]; fb->m_colorKey[3].frame = 0;
				if (s_debugColour)
					for (Int k = 0; k < 3; ++k) { fb->m_colorKey[k].color.red = fb->m_colorKey[k].color.blue = 0.0f; fb->m_colorKey[k].color.green = 1.0f; }
				const Real a = GameClientRandomValueReal(0.0f, 6.2832f);
				const Real r = core ? GameClientRandomValueReal(0.0f, 0.35f) : sqrtf(GameClientRandomValueReal(0.15f, 1.0f));
				const Real u = GameClientRandomValueReal(0.0f, 1.0f);
				const Real out = r * (0.35f + 0.45f * u) * s;	// uneven: a ragged edge, not a disc; slow enough to stay one ball, not lumps around it
				const Real z = (core ? 8.0f + 2.5f * u : 10.0f - 3.0f * u) * s * (heavy ? 1.2f : 1.0f);	// the ones thrown out furthest are smaller
				fb->m_startSize.setRange(z, z);
				setOrtho(fb, cosf(a) * out + leanX, sinf(a) * out + leanY, rise * (0.35f + 0.85f * (1.0f - r)) * s * GameClientRandomValueReal(0.8f, 1.2f), 0.06f * s);
				const Coord3D p = { at.x + cosf(a) * r * 2.9f * s, at.y + sinf(a) * r * 2.9f * s, at.z + GameClientRandomValueReal(-0.3f, 2.4f) * s };
				fb->emitModern(p, p, 1);
			}
			// the tongues: ahead of the ball, burnt out before they part from it
			fb->m_colorKey[2].frame = (UnsignedInt)(0.6f * life);
			for (Int i = 0; i < tongues; ++i)
			{
				const Real far = sqrtf(jet[i].x * jet[i].x + jet[i].y * jet[i].y) / (1.35f * s);
				const Real l = life * (0.72f - 0.27f * far) * GameClientRandomValueReal(0.9f, 1.1f);
				fb->m_lifetime.setRange(l, l);
				fb->m_startSize.setRange((4.2f - 0.8f * far) * s, (6.4f - 1.6f * far) * s);
				setOrtho(fb, jet[i].x, jet[i].y, jet[i].z, 0.1f * s);
				const Coord3D p = { at.x + 0.9f * jet[i].x, at.y + 0.9f * jet[i].y, at.z };
				fb->emitModern(p, p, 1);
			}
			// the last of the fire, deep red, smouldering inside its smoke as it rises
			fb->m_lifetime.setRange(1.5f * life, 1.9f * life);
			fb->m_sizeRate.setRange(0.4f * sqrtf(s), 0.7f * sqrtf(s));
			fb->m_colorKey[0].color.red = 0.12f; fb->m_colorKey[0].color.green = 0.09f; fb->m_colorKey[0].color.blue = 0.04f; fb->m_colorKey[0].frame = 0;	// shows as the ball thins
			fb->m_colorKey[1].color.red = 0.9f; fb->m_colorKey[1].color.green = 0.68f; fb->m_colorKey[1].color.blue = 0.3f; fb->m_colorKey[1].frame = (UnsignedInt)(0.6f * life);
			fb->m_colorKey[2].color.red = 0.6f; fb->m_colorKey[2].color.green = 0.36f; fb->m_colorKey[2].color.blue = 0.1f; fb->m_colorKey[2].frame = (UnsignedInt)(1.9f * life);
			const Int late = (Int)(2.0f + 1.0f * n);
			for (Int i = 0; i < late; ++i)
			{
				const Real a = GameClientRandomValueReal(0.0f, 6.2832f), r = GameClientRandomValueReal(0.0f, 1.2f) * s;
				fb->m_startSize.setRange(4.0f * s, 6.0f * s);
				setOrtho(fb, cosf(a) * 0.15f * s, sinf(a) * 0.15f * s, (0.45f + 0.3f * GameClientRandomValueReal(0.0f, 1.0f)) * s, 0.04f * s);
				const Coord3D p = { at.x + cosf(a) * r, at.y + sinf(a) * r, at.z + 0.5f * s };
				fb->emitModern(p, p, 1);
			}
		}

		// burning fragments: hot bits on ballistic arcs, each leaving a thin line of smoke where it has been
		{
			ParticleSystem *fr = shellSystem(s_xFragSys, 14);
			ParticleSystem *tr = shellSystem(s_xTrailSys, 15);
			// an aircraft breaks up in the air: more pieces, which burn all the way down
			const Int count = (Int)((9.0f + 9.0f * n) * (onGround ? 1.0f : 1.3f));
			for (Int i = 0; fr != nullptr && i < count; ++i)
			{
				const Real a = GameClientRandomValueReal(0.0f, 6.2832f), tilt = GameClientRandomValueReal(0.25f, 1.1f);
				const Real big = GameClientRandomValueReal(0.0f, 1.0f);
				const Bool piece = i < (s0 >= 2.0f ? 4 + (Int)(2.0f * n) : 2 + (Int)n);	// a few pieces that trail smoke, the rest are sparks: faster, thinner, gone sooner
				const Real v = (piece ? GameClientRandomValueReal(1.6f, 2.8f) : GameClientRandomValueReal(2.2f, 5.2f)) * sqrtf(s);
				const Real vx = cosf(a) * sinf(tilt) * v, vy = sinf(a) * sinf(tilt) * v, vz = cosf(tilt) * v;
				const Real fl = piece ? (onGround ? GameClientRandomValueReal(28.0f, 48.0f) * sqrtf(s) : GameClientRandomValueReal(50.0f, 80.0f)) : GameClientRandomValueReal(8.0f, 24.0f) * sqrtf(s);
				fr->m_lifetime.setRange(fl, fl);
				const Real fz = (piece ? 6.0f + 4.0f * big : 4.5f + 5.0f * big * big) * sqrtf(s);	// sprite size; the splinter in it is a tenth as thick
				fr->m_colorKey[1].frame = (UnsignedInt)(0.6f * fl);
				fr->m_colorKey[2].frame = (UnsignedInt)fl;
				fr->m_startSize.setRange(fz, fz);
				fr->m_alphaKey[0].var.setRange(1.0f, 1.0f); fr->m_alphaKey[0].frame = 0;
				fr->m_alphaKey[1].var.setRange(0.8f, 0.9f); fr->m_alphaKey[1].frame = (UnsignedInt)(0.7f * fl);
				fr->m_alphaKey[2].var.setRange(0.0f, 0.0f); fr->m_alphaKey[2].frame = (UnsignedInt)fl;
				setOrtho(fr, vx, vy, vz, 0.0f);
				fr->emitModern(at, at, 1);
				if (tr == nullptr || !piece)
					continue;	// the small ones burn clean
				// its path, frame by frame as the particle moves (velocity damping, then gravity); a puff every few frames
				const Real pz0 = 0.5f * fz;	// puff size
				Real gone = 0.0f;
				Real px = at.x, py = at.y, pz = at.z, ux = vx, uy = vy, uz = vz;
				for (Int f = 1; f < (Int)fl; ++f)
				{
					ux *= 0.97f; uy *= 0.97f; uz = uz * 0.97f - 0.12f;
					px += ux; py += uy; pz += uz;
					if (pz < ground)
						break;
					// by distance, closer than the puffs are wide: a line of smoke, not beads; it thins out as the piece burns down
					gone += sqrtf(ux * ux + uy * uy + uz * uz);
					if (gone < 0.45f * pz0)
						continue;
					gone = 0.0f;
					const Real left = 1.0f - (Real)f / fl;
					tr->m_lifetime.setRange((Real)f + 45.0f, (Real)f + 55.0f);
					tr->m_startSize.setRange(pz0 * (0.5f + 0.5f * left), pz0 * (0.75f + 0.5f * left));
					tr->m_alphaKey[0].var.setRange(0.0f, 0.0f); tr->m_alphaKey[0].frame = 0;
					tr->m_alphaKey[1].var.setRange(0.0f, 0.0f); tr->m_alphaKey[1].frame = (UnsignedInt)f;
					tr->m_alphaKey[2].var.setRange(0.12f + 0.28f * left, 0.16f + 0.36f * left); tr->m_alphaKey[2].frame = (UnsignedInt)f + 2;
					tr->m_alphaKey[3].var.setRange(0.0f, 0.0f); tr->m_alphaKey[3].frame = (UnsignedInt)f + 45;
					setOrtho(tr, 0.0f, 0.0f, 0.0f, 0.02f);
					const Coord3D q = { px, py, pz };
					tr->emitModern(q, q, 1);
				}
			}
		}
		if (ParticleSystem *sp = impactSystem(s_sparkSys, 0))
			sp->emitModern(at, at, (Int)(8.0f + 6.0f * n));

		if (onGround)
		{
			// the blast kicks the dust out low along the ground
			Real amount, r, g, b;
			if (!W3DDustTrails::groundDust(at.x, at.y, amount, r, g, b))
			{
				r = 0.60f; g = 0.57f; b = 0.53f;
			}
			if (ParticleSystem *ds = shellSystem(s_blastDustSys, 3))
			{
				const Real book = useBooks() ? BOOK_SIZE : 1.0f;
				setColour(ds, r * 0.85f, g * 0.8f, b * 0.74f);
				ds->m_startSize.setRange(4.0f, 9.0f);
				ds->setSizeMultiplier(book * sqrtf(s));
				const Int count = (Int)(16.0f + 10.0f * n);
				const Coord3D base = { at.x, at.y, ground + 1.5f };
				for (Int i = 0; i < count; ++i)
				{
					const Real a = 6.2832f * ((Real)i + GameClientRandomValueReal(0.0f, 2.0f)) / (Real)count, v = GameClientRandomValueReal(1.2f, 3.2f) * sqrtf(s);
					setOrtho(ds, cosf(a) * v, sinf(a) * v, 0.06f, 0.1f);
					const Coord3D low = { base.x + cosf(a) * 2.5f * s, base.y + sinf(a) * 2.5f * s, base.z + 2.0f + 0.5f * s };
					ds->emitModern(low, low, 1);
				}
				ds->setSizeMultiplier(book);
			}
			// a big one leaves burning bits on the ground for a few seconds
			if (s0 >= 1.1f)
				if (ParticleSystem *em = shellSystem(s_xEmberSys, 16))
				{
					const Int count = (Int)(4.0f + 3.0f * n);
					for (Int i = 0; i < count; ++i)
					{
						const Real el = GameClientRandomValueReal(50.0f, 150.0f);
						em->m_lifetime.setRange(el, el);
						const Real big = GameClientRandomValueReal(0.0f, 1.0f);
						em->m_startSize.setRange(2.2f + 5.0f * big * big, 3.0f + 6.0f * big * big);
						em->m_sizeRate.setRange(0.0f, 0.01f);
						em->m_colorKey[0].color.red = 1.0f; em->m_colorKey[0].color.green = 0.7f; em->m_colorKey[0].color.blue = 0.45f; em->m_colorKey[0].frame = 0;
						em->m_colorKey[1].color.red = 0.9f; em->m_colorKey[1].color.green = 0.6f; em->m_colorKey[1].color.blue = 0.2f; em->m_colorKey[1].frame = (UnsignedInt)(0.6f * el);
						em->m_colorKey[2].color.red = em->m_colorKey[2].color.green = em->m_colorKey[2].color.blue = 0.0f; em->m_colorKey[2].frame = (UnsignedInt)el;
						setOrtho(em, 0.0f, 0.0f, 0.03f, 0.01f);
						const Real a = GameClientRandomValueReal(0.0f, 6.2832f), rr = GameClientRandomValueReal(1.0f, 4.5f) * s;
						const Real gx = at.x + cosf(a) * rr, gy = at.y + sinf(a) * rr;
						const Coord3D p = { gx, gy, (TheTerrainLogic ? TheTerrainLogic->getGroundHeight(gx, gy) : ground) + 1.0f };
						em->emitModern(p, p, 1);
					}
				}
		}
		return TRUE;
	}

	/// a shell gone above the ground hit something standing (vehicle, structure): kinetic sparks and a puff
	void onProjectileGone(const Drawable *draw)
	{
		if (draw != nullptr && s_log > 3 && draw->isKindOf(KINDOF_PROJECTILE))
		{
			// dev (GX_PROJFX_LOG=4): "catch impact" for any projectile, missiles included
			s_devPoint[1].pos = *draw->getPosition(); s_devPoint[1].age = 1;
			fprintf(stderr, "GX_PROJFX gone %s at (%.0f,%.0f,%.0f)\n", draw->getTemplate()->getName().str(), draw->getPosition()->x, draw->getPosition()->y, draw->getPosition()->z);
		}
		if (draw == nullptr || !isTankShell(draw) || TheGlobalData == nullptr || !TheGlobalData->isModernProjectiles())
			return;
		const Coord3D *p = draw->getPosition();
		const Real cx = p->x - s_camPos.X, cy = p->y - s_camPos.Y, cz = p->z - s_camPos.Z;
		if (cx * cx + cy * cy + cz * cz > IMPACT_MAX_DIST * IMPACT_MAX_DIST)
			return;
		const Real ground = TheTerrainLogic ? TheTerrainLogic->getGroundHeight(p->x, p->y) : p->z;
		if (s_log > 2)
			{ s_devPoint[1].pos = *p; s_devPoint[1].age = 1; }
		if (isArtilleryShell(draw))
		{
			// GeneralsX @feature dhaap 25/12/2026 ModernNuke: W3DNukeFX throws up its own dust
			if (TheGlobalData->isModernNuke() && strcmp(draw->getTemplate()->getName().str(), "NukeCannonShell") == 0)
				return;
			if (p->z - ground < 6.0f)
				groundBurst(*p);
			else
				{ s_devPoint[1].pos = *p; s_devPoint[1].age = 1; }
		}
		if (p->z - ground < 2.5f)
			return;	// a ground hit: the stock explosion and the crater/dust effects carry it
		if (ParticleSystem *sp = impactSystem(s_sparkSys, 0))
			sp->emitModern(*p, *p, GameClientRandomValue(4, 7));
		if (ParticleSystem *pf = impactSystem(s_puffSys, 1))
		{
			setColour(pf, 0.6f, 0.58f, 0.55f);
			pf->emitModern(*p, *p, 2);
		}
		++s_shellHitLog;
	}

	/// forget shells not seen this frame (all = every one), giving a still-existing shell its model back
	void releaseShells(Bool all)
	{
		for (size_t i = 0; i < s_shells.size();)
		{
			if (all || !s_shells[i].seen)
			{
				if (TheGameClient != nullptr)
					if (Drawable *d = TheGameClient->findDrawableByID(s_shells[i].id))
						d->setInstanceMatrix(nullptr);
				if (s_shells[i].streak != nullptr)
				{
					if (W3DDisplay::m_3DScene != nullptr)
						W3DDisplay::m_3DScene->Remove_Render_Object(s_shells[i].streak);
					REF_PTR_RELEASE(s_shells[i].streak);
				}
				for (Line3DClass *&line : s_shells[i].more)
					if (line != nullptr)
					{
						if (W3DDisplay::m_3DScene != nullptr)
							W3DDisplay::m_3DScene->Remove_Render_Object(line);
						REF_PTR_RELEASE(line);
					}
				s_shells[i] = s_shells.back();
				s_shells.pop_back();
				continue;
			}
			++i;
		}
	}

	/// per render frame for a shell in flight: first sight launch effects, then the hot streak over this frame's path
	void shellTick(Drawable *d, Object *obj)
	{
		Matrix3D scratch;
		const Matrix3D &m = *d->getMotionTransform(scratch);
		const Vector3 t = m.Get_Translation();
		const Coord3D cur = { t.X, t.Y, t.Z };
		Shell *sh = nullptr;
		for (Shell &e : s_shells)
			if (e.id == d->getID()) { sh = &e; break; }
		if (sh == nullptr)
		{
			if ((Int)s_shells.size() >= MAX_SHELLS)
				return;
			Shell ns = { d->getID(), cur, true, nullptr, isArtilleryShell(d), 0, false, heroicShell(d, obj) };
			if (s_log > 1)
				fprintf(stderr, "GX_PROJFX shell %s heroic %d\n", d->getTemplate()->getName().str(), ns.heroic ? 1 : 0);
			s_shells.push_back(ns);
			// the shell body is not seen in flight, only its hot streak: shrink the stock model away (client instance matrix)
			if (d->isInstanceIdentity())
			{
				Matrix3D inst(true);
				inst.Scale(0.001f);
				d->setInstanceMatrix(&inst);
			}
			return;	// launch effects next frame, along the direction the shell actually moves (the model axis need not be forward)
		}
		sh->seen = true;
		// dev catch (W3DDevControl "catch shell"): the oldest shell on screen
		if (++sh->frames > s_centreAge[2]) { s_centreAge[2] = sh->frames; s_centreID[2] = sh->id; }
		const Real dx = cur.x - sh->last.x, dy = cur.y - sh->last.y, dz = cur.z - sh->last.z;
		const Real len = sqrtf(dx * dx + dy * dy + dz * dz);
		if (!sh->launched && len > 0.05f && len < 200.0f)
		{
			sh->launched = true;
			shellLaunch(obj, sh->last, Vector3(dx / len, dy / len, dz / len), sh->artillery, sh->heroic);
		}
		if (len > 0.05f && len < 200.0f && W3DDisplay::m_3DScene != nullptr && !sh->artillery)	// a lobbed shell is not seen in flight
		{
			// a glowing slug smeared by motion: a thin additive line over the newest part of this frame's path
			const Real k = std::min(1.0f, std::max(0.25f, 8.0f / len));
			const Vector3 head(cur.x, cur.y, cur.z), tail(cur.x - dx * k, cur.y - dy * k, cur.z - dz * k);
			if (sh->streak == nullptr)
			{
				sh->streak = NEW Line3DClass(tail, head, 0.3f, 1.0f, 0.6f, 0.3f, 1.0f);
				W3DDisplay::m_3DScene->Add_Render_Object(sh->streak);
			}
			if (sh->heroic)
			{
				// GeneralsX @bugfix dhaap 25/12/2026 heroic red: solid, light added to pale sand turns white
				// a hot nose, a red body, and a thin tail that fades: not a stick
				for (Line3DClass *&line : sh->more)
					if (line == nullptr)
					{
						line = NEW Line3DClass(tail, head, 0.3f, 1.0f, 0.1f, 0.05f, 1.0f);
						W3DDisplay::m_3DScene->Add_Render_Object(line);
					}
				const Vector3 back = head - tail;
				sh->streak->Reset(head - back * 0.55f, head - back * 0.12f, 0.50f);
				sh->streak->Re_Color(1.0f, 0.10f, 0.05f);
				sh->streak->Set_Opacity(1.0f);
				sh->more[0]->Reset(head - back * 0.18f, head, 0.62f);
				sh->more[0]->Re_Color(1.0f, 0.62f, 0.42f);
				sh->more[0]->Set_Opacity(1.0f);
				sh->more[1]->Reset(head - back * 1.15f, head - back * 0.5f, 0.26f);
				sh->more[1]->Re_Color(0.85f, 0.07f, 0.04f);
				sh->more[1]->Set_Opacity(0.55f);
			}
			else
			{
				sh->streak->Reset(tail, head, 0.3f);
				const Real gn = s_streakGain;
				sh->streak->Re_Color(1.0f * gn, 0.6f * gn, 0.28f * gn);
				sh->streak->Set_Additive();
			}
		}
		sh->last = cur;
	}

	MissileAIUpdate *missileModule(Object *obj)
	{
		static const NameKeyType key = NAMEKEY("MissileAIUpdate");
		return (MissileAIUpdate *)obj->findUpdateModule(key);
	}

	// ---- ammunition cook-off ----------------------------------------------------------------------------------------------------
	// GeneralsX @feature dhaap 27/12/2026 ModernCookOff : a knocked-out tank may burn its ammunition off. After the
	// normal death explosion a narrow jet of white-yellow flame vents straight up out of the turret ring for a few seconds,
	// flickering and surging, with fast dark smoke above it; now and then a charge pops (a flash, sparks and burning bits on
	// arcs, a blink of light on the ground); then it dies down into the ordinary burning wreck. Client only: the notice comes
	// from GameClient::s_vehicleDiedHook, everything is decided with the client random stream and read from the logic, never
	// written to it. Tracked combat vehicles that carry ammunition or flame fuel; about six in ten cook off.
	struct CookOff
	{
		ObjectID tank = INVALID_ID;		///< the dying vehicle (still there while its slow death runs)
		ObjectID hull = INVALID_ID;		///< the wreck it left, followed while it burns
		Bool blown = false;				///< the vehicle is gone (final explosion)
		Coord3D pos = { 0.0f, 0.0f, 0.0f };	///< turret ring, world
		Real lift = 0.0f;				///< turret ring above the object's origin
		Real scale = 1.0f;				///< 1 = a main battle tank
		Real power = 1.0f;				///< this one's strength
		Real wait = 0.0f;				///< seconds from the final explosion to the jet / waited for it so far
		Real t = 0.0f;					///< seconds the jet has burned
		Real dur = 4.0f, tail = 2.5f;	///< seconds of jet, then of the small flame it dies down into
		Real leanX = 0.0f, leanY = 0.0f, seed = 0.0f;
		Real popAt[5] = { 0.0f, 0.0f, 0.0f, 0.0f, 0.0f };
		Bool popLull[5] = { false, false, false, false, false };	///< the jet falters just before this one
		Int pops = 0, nextPop = 0;
		Real surge = 0.0f;				///< extra strength after a pop, decaying
		Real flameCarry = 0.0f, coreCarry = 0.0f, smokeCarry = 0.0f, sparkCarry = 0.0f;
	};
	std::vector<CookOff> s_cookOffs;
	ParticleSystemID s_cJetSys = INVALID_PARTICLE_SYSTEM_ID, s_cCoreSys = INVALID_PARTICLE_SYSTEM_ID, s_cSmokeSys = INVALID_PARTICLE_SYSTEM_ID;
	ParticleSystemID s_cSparkSys = INVALID_PARTICLE_SYSTEM_ID;
	const size_t MAX_COOKOFFS = 12;
	const Int s_cookLog = getenv("GX_COOKOFF_LOG") ? atoi(getenv("GX_COOKOFF_LOG")) : 0;	///< dev

	/// tracked, armed with a gun / missiles / a flame thrower: the vehicles that carry ammunition (or fuel) under armour
	Bool isCookOffVehicle(const Object *obj)
	{
		if (!obj->isKindOf(KINDOF_VEHICLE) || !obj->isKindOf(KINDOF_CAN_ATTACK) || obj->isKindOf(KINDOF_AIRCRAFT) || obj->isKindOf(KINDOF_DRONE)
			|| obj->isKindOf(KINDOF_DOZER) || obj->isKindOf(KINDOF_TRANSPORT) || obj->isKindOf(KINDOF_HARVESTER) || obj->isKindOf(KINDOF_BOAT)
			|| obj->isKindOf(KINDOF_PROJECTILE) || obj->isKindOf(KINDOF_HULK))
			return FALSE;
		const AIUpdateInterface *ai = obj->getAIUpdateInterface();
		const Locomotor *loco = ai != nullptr ? ai->getCurLocomotor() : nullptr;
		if (loco == nullptr || loco->getAppearance() != LOCO_TREADS)
			return FALSE;
		for (Int slot = 0; slot < WEAPONSLOT_COUNT; ++slot)
		{
			const Weapon *w = obj->getWeaponInWeaponSlot((WeaponSlotType)slot);
			if (w == nullptr)
				continue;
			switch (w->getDamageType())
			{
				case DAMAGE_ARMOR_PIERCING: case DAMAGE_EXPLOSION: case DAMAGE_GATTLING: case DAMAGE_SMALL_ARMS: case DAMAGE_COMANCHE_VULCAN:
				case DAMAGE_FLAME: case DAMAGE_INFANTRY_MISSILE: case DAMAGE_JET_MISSILES: case DAMAGE_STEALTHJET_MISSILES:
					return TRUE;	// shells, rounds, missiles, flame fuel (a laser, microwave or jammer vehicle has nothing to burn off)
				default:
					break;
			}
		}
		return FALSE;
	}

	void onVehicleDied(const Object *obj, Bool crushed)
	{
		if (obj == nullptr || crushed || TheGlobalData == nullptr || !TheGlobalData->isModernCookOff() || s_cookOffs.size() >= MAX_COOKOFFS)
			return;
		if (!isCookOffVehicle(obj))
			return;
		const Coord3D *p = obj->getPosition();
		const Real cx = p->x - s_camPos.X, cy = p->y - s_camPos.Y, cz = p->z - s_camPos.Z;
		if (cx * cx + cy * cy + cz * cz > 2500.0f * 2500.0f)
			return;
		if (obj->getShroudedStatus(rts::getObservedOrLocalPlayer()->getPlayerIndex()) > OBJECTSHROUD_PARTIAL_CLEAR)
			return;	// not seen: no effect, like the death FX itself
		static const Real s_chance = getenv("GX_COOKOFF_CHANCE") ? (Real)atof(getenv("GX_COOKOFF_CHANCE")) : 0.6f;	// dev
		if (GameClientRandomValueReal(0.0f, 1.0f) >= s_chance)
			return;
		CookOff c;
		c.tank = obj->getID();
		const GeometryInfo &geo = obj->getGeometryInfo();
		c.scale = std::min(1.45f, std::max(0.8f, geo.getMajorRadius() / 13.0f));
		c.lift = 0.5f * geo.getMaxHeightAbovePosition();
		c.pos = *p;
		c.pos.z += c.lift;
		c.power = GameClientRandomValueReal(0.7f, 1.25f);
		c.wait = GameClientRandomValueReal(0.25f, 0.9f);
		c.dur = GameClientRandomValueReal(3.0f, 6.0f);
		c.tail = GameClientRandomValueReal(2.0f, 3.5f);
		const Real a = GameClientRandomValueReal(0.0f, 6.2832f), lean = GameClientRandomValueReal(0.0f, 0.14f);
		c.leanX = cosf(a) * lean; c.leanY = sinf(a) * lean;
		c.seed = GameClientRandomValueReal(0.0f, 100.0f);
		c.pops = GameClientRandomValue(2, 5);
		for (Int i = 0; i < c.pops; ++i)
			c.popAt[i] = GameClientRandomValueReal(0.35f, c.dur * 0.92f);
		std::sort(c.popAt, c.popAt + c.pops);
		for (Int i = 0; i < c.pops; ++i)
			c.popLull[i] = GameClientRandomValueReal(0.0f, 1.0f) < 0.5f;
		s_cookOffs.push_back(c);
		if (s_cookLog)
			fprintf(stderr, "GX_COOKOFF %s scale %.2f power %.2f dur %.1f pops %d\n", obj->getTemplate()->getName().str(), c.scale, c.power, c.dur, c.pops);
	}

	ParticleSystem *cookSystem(ParticleSystemID &id, Int which)
	{
		if (ParticleSystem *sys = findSys(id))
			return sys;
		const ParticleSystemTemplate *tmpl = which == 2 ? s_smokeTemplate : s_flameTemplate;
		if (tmpl == nullptr)
			return nullptr;
		ParticleSystem *sys = TheParticleSystemManager->createParticleSystem(tmpl, FALSE);
		if (sys == nullptr)
			return nullptr;
		GraphicsMaster::markModernOnly((UnsignedInt)sys->getSystemID());	// hidden while the classic view is on
		baseSetup(sys);
		sys->m_particleType = ParticleSystemInfo::PARTICLE;
		sys->setShortSoftFade(TRUE);
		sys->m_emissionVolumeType = ParticleSystemInfo::POINT;
		sys->m_emissionVelocityType = ParticleSystemInfo::ORTHO;
		if (which == 0)
		{
			// the jet: burning propellant gas driven up out of the hatch. Heat + density sprites: the first, hottest part of the
			// fireball book, cooling as it climbs (velocity, life, size and heat per puff)
			fireBook(sys);
			if (useBooks())
				sys->setFlipbook(3, 4, 0.07f, 0.45f);
			sys->m_shaderType = ParticleSystemInfo::ADDITIVE;
			sys->m_velDamping.setRange(0.9f, 0.93f);
			sys->m_sizeRateDamping.setRange(0.9f, 0.92f);
			sys->m_angularRateZ.setRange(-0.05f, 0.05f);
			sys->setBlastReactive(FALSE);
		}
		else if (which == 1)
		{
			// its white-hot root and the flash of a pop: light, not gas
			fireBook(sys);
			sys->setFlipbook(3, 4, 0.0f, 0.25f);
			sys->setGlowOnly(TRUE);
			sys->m_shaderType = ParticleSystemInfo::ADDITIVE;
			sys->m_velDamping.setRange(0.86f, 0.9f);
			sys->m_sizeRateDamping.setRange(0.8f, 0.85f);
			sys->setBlastReactive(FALSE);
		}
		else if (which == 2)
		{
			// the smoke off the top of the jet: black, fast at first, slowing, spreading and greying
			smokeBook(sys, 0.04f, 0.9f);
			sys->m_shaderType = ParticleSystemInfo::ALPHA;
			sys->m_velDamping.setRange(0.95f, 0.965f);
			sys->m_sizeRateDamping.setRange(0.975f, 0.985f);
			sys->m_angularRateZ.setRange(-0.012f, 0.012f);
		}
		else
		{
			// sparks and burning bits of propellant thrown out by a pop, on arcs
			sparkBook(sys);
			sys->m_sizeRate.setRange(-0.02f, -0.01f);
			sys->m_velDamping.setRange(0.975f, 0.985f);
			sys->m_gravity = -0.12f;
			sys->m_colorKey[0].color.red = 1.0f; sys->m_colorKey[0].color.green = 0.86f; sys->m_colorKey[0].color.blue = 0.55f;
			sys->m_colorKey[1].color.red = 1.0f; sys->m_colorKey[1].color.green = 0.5f; sys->m_colorKey[1].color.blue = 0.16f;
			sys->m_colorKey[2].color.red = 0.0f; sys->m_colorKey[2].color.green = 0.0f; sys->m_colorKey[2].color.blue = 0.0f;	// cools to nothing
			sys->setBlastReactive(FALSE);
		}
		id = sys->getSystemID();
		return sys;
	}

	/// The manager draws its systems in list order. The death explosion's own smoke systems are made after ours exist, and would
	/// draw over the jet that burns up through them: put ours behind them in the list when a jet lights.
	void cookDrawLast(ParticleSystemID id)
	{
		ParticleSystem *sys = findSys(id);
		if (sys == nullptr)
			return;
		ParticleSystemManager::ParticleSystemList &all = TheParticleSystemManager->getAllParticleSystems();
		ParticleSystemManager::ParticleSystemListIt it = std::find(all.begin(), all.end(), sys);
		if (it != all.end())
			all.splice(all.end(), all, it);
	}

	/// Sprites are drawn back to front, one by one, so the death explosion's smoke that hangs between the camera and the hull would
	/// swallow the jet that burns up through it. The flame is the brightest thing there: it is placed a little toward the camera
	/// (along the line of sight, so it stays where it is on the screen) and draws in front of the smoke around the hull.
	Coord3D cookTowardCamera(const Coord3D &p, Real by)
	{
		Vector3 d(s_camPos.X - p.x, s_camPos.Y - p.y, s_camPos.Z - p.z);
		const Real len = d.Length();
		if (len < 4.0f * by)
			return p;
		const Coord3D q = { p.x + d.X * by / len, p.y + d.Y * by / len, p.z + d.Z * by / len };
		return q;
	}

	/// a charge goes: a flash, a lick of fire, sparks and burning bits on arcs, a puff of smoke, a blink of light
	void cookPop(const CookOff &c, Real strength)
	{
		const Real s = c.scale;
		const Coord3D real = { c.pos.x, c.pos.y, c.pos.z + 1.5f * s };
		const Coord3D at = cookTowardCamera(real, 16.0f * s);
		if (ParticleSystem *fl = cookSystem(s_cCoreSys, 1))
		{
			fl->m_lifetime.setRange(3.0f, 5.0f);
			fl->m_startSize.setRange(7.0f * s * strength, 9.0f * s * strength);
			fl->m_sizeRate.setRange(0.8f, 1.2f);
			fl->m_colorKey[0].color.red = 1.0f; fl->m_colorKey[0].color.green = 0.97f; fl->m_colorKey[0].color.blue = 0.8f; fl->m_colorKey[0].frame = 0;
			fl->m_colorKey[1].color.red = 0.0f; fl->m_colorKey[1].color.green = 0.0f; fl->m_colorKey[1].color.blue = 0.0f; fl->m_colorKey[1].frame = 5;
			setOrtho(fl, 0.0f, 0.0f, 0.3f, 0.0f);
			fl->emitModern(at, at, 1);
		}
		if (ParticleSystem *jet = cookSystem(s_cJetSys, 0))
		{
			const Int n = GameClientRandomValue(2, 3);
			for (Int i = 0; i < n; ++i)
			{
				const Real a = GameClientRandomValueReal(0.0f, 6.2832f), out = GameClientRandomValueReal(0.3f, 0.9f) * s * strength;
				const Real l = GameClientRandomValueReal(8.0f, 13.0f);
				jet->m_lifetime.setRange(l, l);
				jet->m_startSize.setRange(4.0f * s * strength, 6.0f * s * strength);
				jet->m_sizeRate.setRange(0.7f * s, 1.0f * s);
				jet->m_colorKey[0].color.red = 1.0f; jet->m_colorKey[0].color.green = 1.0f; jet->m_colorKey[0].color.blue = 0.75f; jet->m_colorKey[0].frame = 0;
				jet->m_colorKey[1].color.red = 1.0f; jet->m_colorKey[1].color.green = 0.85f; jet->m_colorKey[1].color.blue = 0.45f; jet->m_colorKey[1].frame = (UnsignedInt)(0.4f * l);
				jet->m_colorKey[2].color.red = 0.5f; jet->m_colorKey[2].color.green = 0.3f; jet->m_colorKey[2].color.blue = 0.12f; jet->m_colorKey[2].frame = (UnsignedInt)l;
				setOrtho(jet, cosf(a) * out, sinf(a) * out, GameClientRandomValueReal(0.5f, 1.2f) * s, 0.05f);
				jet->emitModern(at, at, 1);
			}
		}
		if (ParticleSystem *sp = cookSystem(s_cSparkSys, 3))
		{
			const Int n = (Int)(GameClientRandomValueReal(10.0f, 18.0f) * strength);
			for (Int i = 0; i < n; ++i)
			{
				const Bool tracer = i < 3;	// a few rounds go off like tracers: fast, steep, far
				const Real a = GameClientRandomValueReal(0.0f, 6.2832f);
				const Real tilt = tracer ? GameClientRandomValueReal(0.05f, 0.75f) : GameClientRandomValueReal(0.2f, 1.25f);
				const Real v = (tracer ? GameClientRandomValueReal(4.5f, 7.0f) : GameClientRandomValueReal(1.6f, 4.2f)) * sqrtf(s);
				const Real l = tracer ? GameClientRandomValueReal(28.0f, 50.0f) : GameClientRandomValueReal(14.0f, 38.0f);
				const Real big = GameClientRandomValueReal(0.0f, 1.0f);
				const Real z = tracer ? 7.0f + 3.0f * big : 4.0f + 4.5f * big * big;	// sprite size; the splinter in it is a tenth as thick
				sp->m_lifetime.setRange(l, l);
				sp->m_startSize.setRange(z, z);
				sp->m_colorKey[1].frame = (UnsignedInt)(0.6f * l);
				sp->m_colorKey[2].frame = (UnsignedInt)l;
				sp->m_alphaKey[0].var.setRange(1.0f, 1.0f); sp->m_alphaKey[0].frame = 0;
				sp->m_alphaKey[1].var.setRange(0.8f, 0.9f); sp->m_alphaKey[1].frame = (UnsignedInt)(0.7f * l);
				sp->m_alphaKey[2].var.setRange(0.0f, 0.0f); sp->m_alphaKey[2].frame = (UnsignedInt)l;
				setOrtho(sp, cosf(a) * sinf(tilt) * v, sinf(a) * sinf(tilt) * v, cosf(tilt) * v, 0.0f);
				sp->emitModern(at, at, 1);
			}
		}
		W3DFireLights::addMuzzleFlash(Vector3(real.x, real.y, real.z + 5.0f * s), (0.8f + 0.4f * strength) * s);
	}

	void updateCookOffs(Real dt, Real windX, Real windY)
	{
		if (TheGlobalData == nullptr || !TheGlobalData->isModernCookOff())
		{
			if (!s_cookOffs.empty() || s_cJetSys != INVALID_PARTICLE_SYSTEM_ID)
			{
				// switched off: what burns goes out now
				s_cookOffs.clear();
				destroySystem(s_cJetSys, true);
				destroySystem(s_cCoreSys, true);
				destroySystem(s_cSmokeSys, true);
				destroySystem(s_cSparkSys, true);
			}
			return;
		}
		const Real frames = dt * 30.0f;	// particle speeds and lives are per logic frame
		if (!s_cookOffs.empty())
		{
			cookSystem(s_cSmokeSys, 2);	// drawn in this order: the flame over its smoke
			cookSystem(s_cJetSys, 0);
		}
		for (size_t i = 0; i < s_cookOffs.size();)
		{
			CookOff &c = s_cookOffs[i];
			Bool done = false;
			if (!c.blown)
			{
				// its slow death is still running: wait for the final explosion (a vehicle that never blows up is forgotten)
				if (const Object *tank = TheGameLogic->findObjectByID(c.tank))
				{
					c.pos = *tank->getPosition();
					c.pos.z += c.lift;
					c.t += dt;
					done = c.t > 8.0f;
				}
				else
				{
					c.blown = true;
					c.t = -c.wait;
					// the wreck it left, if any: the nearest hulk on the spot
					Real best = 20.0f * 20.0f;
					for (const Object *o = TheGameLogic->getFirstObject(); o != nullptr; o = o->getNextObject())
					{
						if (!o->isKindOf(KINDOF_HULK))
							continue;
						const Coord3D *q = o->getPosition();
						const Real d2 = (q->x - c.pos.x) * (q->x - c.pos.x) + (q->y - c.pos.y) * (q->y - c.pos.y);
						if (d2 < best)
						{
							best = d2;
							c.hull = o->getID();
						}
					}
					if (s_cookLog)
						fprintf(stderr, "GX_COOKOFF blown, wreck %s, jet in %.2f s (logic frame %u)\n", c.hull != INVALID_ID ? "found" : "none", c.wait, TheGameLogic->getFrame());
				}
			}
			else
			{
				if (c.hull != INVALID_ID)
				{
					const Object *hull = TheGameLogic->findObjectByID(c.hull);
					const Drawable *draw = hull != nullptr ? hull->getDrawable() : nullptr;
					if (hull == nullptr)
						done = true;	// the wreck is gone
					else
					{
						const Coord3D *q = draw != nullptr ? draw->getPosition() : hull->getPosition();
						c.pos.x = q->x; c.pos.y = q->y; c.pos.z = q->z + c.lift;
					}
				}
				const Bool lit = c.t < 0.0f && c.t + dt >= 0.0f;
				c.t += dt;
				if (c.t > c.dur + c.tail)
					done = true;
				if (lit)
				{
					cookSystem(s_cCoreSys, 1);
					cookSystem(s_cSparkSys, 3);
					cookDrawLast(s_cJetSys);
					cookDrawLast(s_cCoreSys);
					cookDrawLast(s_cSparkSys);
				}
			}
			if (done)
			{
				c = s_cookOffs.back();
				s_cookOffs.pop_back();
				continue;
			}
			++i;
			if (!c.blown || c.t < 0.0f || dt <= 0.0f)
				continue;

			// ---- strength: quick to full, flickering, surging after a pop, faltering before some, sagging, then the small flame ----
			const Real t = c.t, s = c.scale;
			Real e;
			if (t < c.dur)
			{
				const Real up = std::min(1.0f, t / 0.25f);
				const Real sag = t < 0.6f * c.dur ? 1.0f : 1.0f - 0.6f * (t - 0.6f * c.dur) / (0.4f * c.dur);
				e = up * up * (3.0f - 2.0f * up) * sag;
			}
			else
			{
				const Real k = 1.0f - (t - c.dur) / c.tail;
				e = 0.4f * k * sqrtf(k);
			}
			const Real flick = 0.74f + 0.16f * sinf(t * 27.0f + c.seed) * sinf(t * 11.3f + 1.7f * c.seed) + 0.1f * sinf(t * 61.0f + 3.1f * c.seed);
			while (c.nextPop < c.pops && t >= c.popAt[c.nextPop])
			{
				const Real strength = GameClientRandomValueReal(0.7f, 1.3f);
				cookPop(c, strength);
				c.surge = std::max(c.surge, 0.35f + 0.4f * strength);
				++c.nextPop;
			}
			c.surge *= expf(-3.0f * dt);
			e *= c.power * flick * (1.0f + c.surge);
			if (c.nextPop < c.pops && c.popLull[c.nextPop] && c.popAt[c.nextPop] - t < 0.22f)
				e *= 0.35f;	// chokes for a moment, then the charge goes
			if (e < 0.02f)
				continue;
			const Bool jetting = t < c.dur;
			const Real wob = 0.05f * sinf(t * 7.3f + c.seed) , wob2 = 0.05f * sinf(t * 5.9f + 2.3f * c.seed);
			const Real dx = c.leanX + wob, dy = c.leanY + wob2;
			const Coord3D base = cookTowardCamera(c.pos, 16.0f * s);

			// ---- the jet ----
			if (ParticleSystem *jet = cookSystem(s_cJetSys, 0))
			{
				c.flameCarry += frames * (jetting ? 4.5f : 1.6f) * (0.5f + 0.5f * std::min(1.0f, e));
				const Real v0 = (jetting ? 3.0f + 3.0f * e : 0.5f + 1.2f * e) * s;	// units / frame at the hatch
				while (c.flameCarry >= 1.0f)
				{
					c.flameCarry -= 1.0f;
					const Real l = (jetting ? GameClientRandomValueReal(8.0f, 12.0f) : GameClientRandomValueReal(9.0f, 15.0f));
					const Real hot = jetting ? GameClientRandomValueReal(0.9f, 1.0f) : GameClientRandomValueReal(0.7f, 0.86f);
					jet->m_lifetime.setRange(l, l);
					// green / red = temperature, red = brightness (and, fading, the gas thinning out)
					jet->m_colorKey[0].color.red = 1.0f; jet->m_colorKey[0].color.green = hot; jet->m_colorKey[0].color.blue = 0.75f * hot; jet->m_colorKey[0].frame = 0;
					jet->m_colorKey[1].color.red = 1.0f; jet->m_colorKey[1].color.green = 0.88f * hot; jet->m_colorKey[1].color.blue = 0.5f * hot; jet->m_colorKey[1].frame = (UnsignedInt)(0.55f * l);
					jet->m_colorKey[2].color.red = 0.22f; jet->m_colorKey[2].color.green = 0.14f * hot; jet->m_colorKey[2].color.blue = 0.06f * hot; jet->m_colorKey[2].frame = (UnsignedInt)l;
					const Real z = (jetting ? 2.9f : 3.0f) * s * (0.8f + 0.4f * e);
					jet->m_startSize.setRange(z, 1.25f * z);
					jet->m_sizeRate.setRange(0.32f * s, 0.52f * s);	// narrow at the hatch, opening as it slows
					const Real v = v0 * GameClientRandomValueReal(0.85f, 1.15f);
					const Real side = jetting ? 0.05f * v : 0.12f * s;
					setOrtho(jet, dx * v, dy * v, v, side);
					const Real f = GameClientRandomValueReal(0.0f, 1.0f);	// along this frame's travel: a column, not beads
					const Coord3D p = { base.x + dx * v * f, base.y + dy * v * f, base.z + v * f };
					jet->emitModern(p, p, 1);
				}
			}
			if (ParticleSystem *core = jetting ? cookSystem(s_cCoreSys, 1) : nullptr)
			{
				c.coreCarry += frames * 2.0f;
				while (c.coreCarry >= 1.0f)
				{
					c.coreCarry -= 1.0f;
					core->m_lifetime.setRange(4.0f, 7.0f);
					core->m_startSize.setRange(3.0f * s * (0.5f + 0.5f * e), 4.0f * s * (0.5f + 0.5f * e));
					core->m_sizeRate.setRange(0.15f, 0.3f);
					const Real b = std::min(1.0f, 0.5f + 0.5f * e);
					core->m_colorKey[0].color.red = b; core->m_colorKey[0].color.green = 0.92f * b; core->m_colorKey[0].color.blue = 0.66f * b; core->m_colorKey[0].frame = 0;
					core->m_colorKey[1].color.red = 0.0f; core->m_colorKey[1].color.green = 0.0f; core->m_colorKey[1].color.blue = 0.0f; core->m_colorKey[1].frame = 7;
					const Real v = (2.6f + 2.6f * e) * s;
					setOrtho(core, dx * v, dy * v, v, 0.03f * v);
					const Real f = GameClientRandomValueReal(0.0f, 1.0f);
					const Coord3D p = { base.x + dx * v * f, base.y + dy * v * f, base.z + v * f };
					core->emitModern(p, p, 1);
				}
			}

			// burning grains of propellant carried up with the gas and showered around
			if (ParticleSystem *sp = jetting ? cookSystem(s_cSparkSys, 3) : nullptr)
			{
				c.sparkCarry += frames * 0.7f * std::min(1.3f, e);
				while (c.sparkCarry >= 1.0f)
				{
					c.sparkCarry -= 1.0f;
					const Real a = GameClientRandomValueReal(0.0f, 6.2832f), tilt = GameClientRandomValueReal(0.0f, 0.4f);
					const Real v = GameClientRandomValueReal(2.6f, 5.2f) * (0.6f + 0.4f * e) * sqrtf(s);
					const Real l = GameClientRandomValueReal(14.0f, 34.0f);
					const Real z = 3.5f + 3.0f * GameClientRandomValueReal(0.0f, 1.0f);
					sp->m_lifetime.setRange(l, l);
					sp->m_startSize.setRange(z, z);
					sp->m_colorKey[1].frame = (UnsignedInt)(0.6f * l);
					sp->m_colorKey[2].frame = (UnsignedInt)l;
					sp->m_alphaKey[0].var.setRange(1.0f, 1.0f); sp->m_alphaKey[0].frame = 0;
					sp->m_alphaKey[1].var.setRange(0.8f, 0.9f); sp->m_alphaKey[1].frame = (UnsignedInt)(0.7f * l);
					sp->m_alphaKey[2].var.setRange(0.0f, 0.0f); sp->m_alphaKey[2].frame = (UnsignedInt)l;
					setOrtho(sp, dx * v + cosf(a) * sinf(tilt) * v, dy * v + sinf(a) * sinf(tilt) * v, cosf(tilt) * v, 0.0f);
					const Coord3D p = { base.x, base.y, base.z + 2.0f * s };
					sp->emitModern(p, p, 1);
				}
			}

			// ---- its smoke ----
			if (ParticleSystem *sm = cookSystem(s_cSmokeSys, 2))
			{
				c.smokeCarry += frames * (jetting ? 0.6f * (0.5f + 0.5f * std::min(1.2f, e)) : 0.22f);
				while (c.smokeCarry >= 1.0f)
				{
					c.smokeCarry -= 1.0f;
					const Real l = GameClientRandomValueReal(75.0f, 120.0f);
					sm->m_lifetime.setRange(l, l);
					const Real dark = GameClientRandomValueReal(0.1f, 0.2f);
					sm->m_colorKey[0].color.red = 0.36f; sm->m_colorKey[0].color.green = 0.21f; sm->m_colorKey[0].color.blue = 0.12f; sm->m_colorKey[0].frame = 0;	// lit by the jet under it
					sm->m_colorKey[1].color.red = dark; sm->m_colorKey[1].color.green = 0.95f * dark; sm->m_colorKey[1].color.blue = 0.9f * dark; sm->m_colorKey[1].frame = 8;
					sm->m_colorKey[2].color.red = dark + 0.06f; sm->m_colorKey[2].color.green = dark + 0.055f; sm->m_colorKey[2].color.blue = dark + 0.05f; sm->m_colorKey[2].frame = (UnsignedInt)(0.5f * l);
					sm->m_colorKey[3].color.red = 0.42f; sm->m_colorKey[3].color.green = 0.41f; sm->m_colorKey[3].color.blue = 0.4f; sm->m_colorKey[3].frame = (UnsignedInt)l;
					sm->m_alphaKey[0].var.setRange(0.0f, 0.0f); sm->m_alphaKey[0].frame = 0;
					sm->m_alphaKey[1].var.setRange(0.65f, 0.85f); sm->m_alphaKey[1].frame = 4;
					sm->m_alphaKey[2].var.setRange(0.4f, 0.55f); sm->m_alphaKey[2].frame = (UnsignedInt)(0.45f * l);
					sm->m_alphaKey[3].var.setRange(0.0f, 0.0f); sm->m_alphaKey[3].frame = (UnsignedInt)l;
					sm->m_startSize.setRange(3.0f * s, 4.5f * s);
					sm->m_sizeRate.setRange(0.3f * s, 0.5f * s);
					sm->m_driftVelocity.x = windX * 0.6f; sm->m_driftVelocity.y = windY * 0.6f; sm->m_driftVelocity.z = 0.14f;
					const Real v = (jetting ? 1.0f + 1.3f * e : 0.45f + 0.5f * e) * s * GameClientRandomValueReal(0.8f, 1.2f);
					setOrtho(sm, dx * v, dy * v, v, 0.12f * s);
					const Real h = (jetting ? 17.0f + 13.0f * e : 4.0f + 5.0f * e) * s * GameClientRandomValueReal(0.8f, 1.15f);	// the top of the flame goes over into it
					const Coord3D p = { base.x + dx * h, base.y + dy * h, base.z + h };
					sm->emitModern(p, p, 1);
				}
			}

			// ---- its light on the hull and the ground ----
			W3DFireLights::addMotorLight(Vector3(c.pos.x, c.pos.y, c.pos.z + 7.0f * s), std::min(1.5f, (jetting ? 1.5f : 1.0f) * e * s), false, 2.4f, 0.35f);
		}
	}
}

// GeneralsX @bugfix dhaap 25/12/2026 heroic red: stock gives some weapons a red fire effect at the heroic level; no other weapon turns red
bool W3DProjectileFX::isHeroicFire(const Object *shooter, int slot)
{
	const Weapon *w = shooter ? shooter->getWeaponInWeaponSlot((WeaponSlotType)slot) : nullptr;
	if (w == nullptr || shooter->getVeterancyLevel() != LEVEL_HEROIC)
		return false;
	const FXList *fx = w->getTemplate()->getFireFX(LEVEL_HEROIC);
	return fx != nullptr && fx != w->getTemplate()->getFireFX(LEVEL_REGULAR);
}

bool W3DProjectileFX::heroicMuzzle(const Object *shooter, int slot, const Matrix3D &muzzle, float scale)
{
	if (!s_hooksOn || TheGlobalData == nullptr || !TheGlobalData->isModernProjectiles() || !isHeroicFire(shooter, slot) || s_flameTemplate == nullptr || s_smokeTemplate == nullptr)
		return false;
	if (shooter->getWeaponInWeaponSlot((WeaponSlotType)slot)->getTemplate()->getProjectileTemplate() != nullptr)
		return true;	// a tank gun: shellLaunch draws it
	if (scale <= 0.0f)
		return true;	// only asked
	const Vector3 p = muzzle.Get_Translation();
	const Vector3 d = p - s_camPos;
	if (d.Length2() > MAX_CAMERA_DIST * MAX_CAMERA_DIST)
		return true;
	Vector3 dir = muzzle.Get_X_Vector();
	dir.Normalize();
	const Coord3D at = { p.X, p.Y, p.Z };
	gunFlash(at, dir, 5, scale, true);
	if (s_log > 1)
		fprintf(stderr, "GX_PROJFX heroic muzzle %s\n", shooter->getTemplate()->getName().str());
	if (s_log > 2)	// dev: "catch muzzle"
		{ s_devPoint[0].pos = at; s_devPoint[0].age = 1; }
	return true;
}

// GeneralsX @perf dhaap 26/12/2026 Vulkan pipelines are built at their first draw: particle blends, ground and meshes under a point light
static std::vector<ParticleSystemID> s_warmBefore;
static W3DDynamicLight *s_warmLight = nullptr;
static RTS3DScene *s_warmScene = nullptr;
static Bool s_warmScorch = FALSE;

void W3DProjectileFX::beginWarmPass(RTS3DScene *scene)
{
	s_warmBefore.clear();
	s_warmLight = nullptr;
	s_warmScene = scene;
	if (TheParticleSystemManager == nullptr || TheTacticalView == nullptr || TheTerrainLogic == nullptr || TheGlobalData == nullptr || !TheGlobalData->m_useFX)
		return;
	for (ParticleSystem *sys : TheParticleSystemManager->getAllParticleSystems())
		s_warmBefore.push_back(sys->getSystemID());
	const Coord2D look = TheTacticalView->getPosition2D();
	const Coord3D at = { look.x, look.y, TheTerrainLogic->getGroundHeight(look.x, look.y) };
	if (GameClient::s_fireballHook != nullptr)
		GameClient::s_fireballHook(&at, 1.35f);
	if (GameClient::s_shellBurstHook != nullptr)
		GameClient::s_shellBurstHook(&at, 0.0f);
	W3DParticleCannonFX::warm();	// GeneralsX @feature dhaap 28/12/2026 ModernParticleCannon
	W3DEffekseer::warm();	// GeneralsX @feature dhaap 29/12/2026 ModernEffekseer
	W3DNukeFX::warm();	// GeneralsX @perf dhaap 27/12/2026 nuclear and fuel-air sprites (glow-only flash, ground-hugging shadow)
	if (TheTerrainRenderObject != nullptr)
	{
		TheTerrainRenderObject->keepScorches(FALSE);
		TheTerrainRenderObject->addScorch(Vector3(at.x, at.y, at.z), 25.0f, SCORCH_1);
		s_warmScorch = TRUE;
	}
	if (scene != nullptr && (s_warmLight = scene->getADynamicLight()) != nullptr)
	{
		s_warmLight->Set_Ambient(Vector3(0.5f, 0.4f, 0.3f));
		s_warmLight->Set_Diffuse(Vector3(1.0f, 0.8f, 0.6f));
		s_warmLight->Set_Position(Vector3(at.x, at.y, at.z + 20.0f));
		s_warmLight->Set_Far_Attenuation_Range(100.0f, 500.0f);
		s_warmLight->Set_Flag(LightClass::FAR_ATTENUATION, true);
		s_warmLight->setModernPulse(Vector3(1.0f, 0.8f, 0.6f), 0.0f, 1000.0f);	// its glow on the ground (W3DLightSplat) too
	}
}

void W3DProjectileFX::endWarmPass()
{
	W3DEffekseer::stopAll();
	W3DParticleCannonFX::endWarm();	// GeneralsX @feature dhaap 28/12/2026 ModernParticleCannon
	if (s_warmLight != nullptr && s_warmScene != nullptr)
		s_warmScene->removeDynamicLight(s_warmLight);	// not back to the pool: whoever takes it next would get a fading blast light
	s_warmScene = nullptr;
	s_warmLight = nullptr;
	if (s_warmScorch && TheTerrainRenderObject != nullptr)
		TheTerrainRenderObject->keepScorches(TRUE);
	s_warmScorch = FALSE;
	if (TheParticleSystemManager == nullptr)
		return;
	std::vector<ParticleSystem *> made;
	for (ParticleSystem *sys : TheParticleSystemManager->getAllParticleSystems())
		if (std::find(s_warmBefore.begin(), s_warmBefore.end(), sys->getSystemID()) == s_warmBefore.end())
			made.push_back(sys);
	for (ParticleSystem *sys : made)
		deleteInstance(sys);	// with its particles; destroy() would let them live on
	s_warmBefore.clear();
	W3DFireLights::dropPending();
}

void W3DProjectileFX::reset()
{
	s_tracks.clear();
	s_litBefore.clear();
	s_sparkSys = s_puffSys = s_dustSys = INVALID_PARTICLE_SYSTEM_ID;	// the manager deletes the systems itself
	s_muzzleSmokeSys = s_slugSys = s_casingSys = s_blastDustSys = INVALID_PARTICLE_SYSTEM_ID;
	s_redFlashSys = s_flashSys = s_clodSys = s_columnSys = s_fireballSys = s_burstSmokeSys = INVALID_PARTICLE_SYSTEM_ID;
	s_heavyFireSys = s_heavySmokeSys = INVALID_PARTICLE_SYSTEM_ID;
	s_xFlashSys = s_xFireSys = s_xSmokeSys = s_xFragSys = s_xTrailSys = s_xEmberSys = INVALID_PARTICLE_SYSTEM_ID;	// GeneralsX @feature dhaap 24/12/2026 ModernFireballs
	s_shells.clear();
	s_cookOffs.clear();	// GeneralsX @feature dhaap 27/12/2026 ModernCookOff
	s_ballLights.clear();	// GeneralsX @feature dhaap 28/12/2026
	s_cJetSys = s_cCoreSys = s_cSmokeSys = s_cSparkSys = INVALID_PARTICLE_SYSTEM_ID;
	s_templatesLooked = false;
	s_flameTemplate = s_smokeTemplate = nullptr;
}

void W3DProjectileFX::update(CameraClass *camera)
{
	const Bool want = camera != nullptr && TheGlobalData != nullptr && TheGlobalData->isModernProjectiles()
		&& TheGlobalData->m_useFX && TheGameClient != nullptr && TheParticleSystemManager != nullptr
		&& TheGameLogic != nullptr && TheGameLogic->isInGame() && !TheGlobalData->m_headless;
	if (!want)
	{
		for (Track &t : s_tracks)
			releaseTrack(t, true);
		s_tracks.clear();
		if (s_hooksOn)
		{
			GameClient::s_bulletHitHook = nullptr;
			GameClient::s_projectileGoneHook = nullptr;
			GameClient::s_shellBurstHook = nullptr;
			GameClient::s_heavyBurstHook = nullptr;
			GameClient::s_fireballHook = nullptr;
			GameClient::s_empHook = nullptr;
			GameClient::s_vehicleDiedHook = nullptr;	// GeneralsX @feature dhaap 27/12/2026 ModernCookOff
			s_cookOffs.clear();
			s_hooksOn = false;
			releaseShells(true);
			if (TheParticleSystemManager != nullptr)
			{
				destroySystem(s_sparkSys, true);
				destroySystem(s_puffSys, true);
				destroySystem(s_dustSys, true);
				destroySystem(s_cJetSys, true);	// GeneralsX @feature dhaap 27/12/2026 ModernCookOff
				destroySystem(s_cCoreSys, true);
				destroySystem(s_cSmokeSys, true);
				destroySystem(s_cSparkSys, true);
			}
		}
		return;
	}
	if (!s_hooksOn)
	{
		GameClient::s_bulletHitHook = &onBulletHit;
		GameClient::s_projectileGoneHook = &onProjectileGone;
		GameClient::s_shellBurstHook = &shellBurst;
		GameClient::s_heavyBurstHook = &heavyBurst;
		GameClient::s_fireballHook = &fireball;
		GameClient::s_empHook = &empBurst;	// GeneralsX @feature dhaap 29/12/2026 ModernEffekseer
		GameClient::s_vehicleDiedHook = &onVehicleDied;	// GeneralsX @feature dhaap 27/12/2026 ModernCookOff
		s_hooksOn = true;
		for (Drawable *d = TheGameClient->firstDrawable(); d != nullptr; d = d->getNextDrawable())
			s_litBefore.insert((UnsignedInt)d->getID());	// back from the classic view: what flies now has left its launcher
	}
	s_camPos = camera->Get_Position();
	s_camForward = -camera->Get_Transform().Get_Z_Vector();
	s_impactsThisFrame = s_burstsThisFrame = 0;
	// GeneralsX @feature dhaap 28/12/2026 ModernFireballLights: the fireballs' light (ModernFireLights draws it; nothing without it)
	// At most three at a time, the strongest: every light is a point light on the meshes and the ground around it
	// (measured in the 128 tank battle: six cost 0.3-0.4 ms a frame).
	struct BallReq { Vector3 pos; Real power, reach; };
	BallReq best[3];
	Int numBest = 0;
	for (size_t i = 0; i < s_ballLights.size(); )
	{
		const BallLight &b = s_ballLights[i];
		const Real age = (Real)(TheGameClient->getFrame() - b.born);
		if (age >= b.life)
		{
			s_ballLights[i] = s_ballLights.back();
			s_ballLights.pop_back();
			continue;
		}
		const Real t = age / b.life;
		// the flash has its own light; the burning gas is brightest early and dies away with the soot
		const Real burn = std::min(1.0f, age * 0.5f) * (t < 0.25f ? 1.0f : powf(std::max(0.0f, (0.8f - t) / 0.55f), 1.4f));
		const Real flicker = 0.86f + 0.09f * sinf(age * 1.9f + b.phase) + 0.05f * sinf(age * 4.3f + 2.0f * b.phase);
		static const Real s_ballGain = getenv("GX_BALLLIGHT") ? (Real)atof(getenv("GX_BALLLIGHT")) : 1.0f;	// dev
		const Real power = std::min(1.5f, (0.75f + 0.45f * b.scale) * burn * flicker * s_ballGain);
		if (power > 0.03f)
		{
			BallReq r = { Vector3(b.pos.x, b.pos.y, b.pos.z + 3.0f * b.scale + b.rise * age), power, 1.1f + 0.6f * b.scale };
			for (Int k = 0; k < numBest; ++k)
				if (r.power > best[k].power)
					std::swap(r, best[k]);
			if (numBest < 3)
				best[numBest++] = r;
		}
		++i;
	}
	// a wide strong splat read as a disc painted on the ground (blind pairs); 0.55 of an explosion's, twice the ball
	if (TheGlobalData->isModernFireballLights())
		for (Int k = 0; k < numBest; ++k)
			W3DFireLights::addMotorLight(best[k].pos, best[k].power, false, best[k].reach, 0.55f);
	loadTuning();
	lookTemplates();
	if (s_flameTemplate == nullptr || s_smokeTemplate == nullptr)
		return;
	if (s_sparkTemplate == nullptr)
		s_sparkTemplate = TheParticleSystemManager->findTemplate("SparksMedium");

	const UnsignedInt nowMs = WW3D::Get_Logic_Time_Milliseconds();
	Real dt = (Real)(nowMs - s_lastMs) * 0.001f;
	s_lastMs = nowMs;
	if (dt < 0.0f || dt > 0.25f)
		dt = 0.0f;
	const Vector3 camPos = camera->Get_Position();
	const Real t01 = (Real)(nowMs % 600000u) * 0.001f;
	Real windX, windY;
	breeze(windX, windY);

	for (Track &t : s_tracks)
		t.wanted = false;
	for (Shell &e : s_shells)
		e.seen = false;
	s_centreAge[0] = s_centreAge[1] = s_centreAge[2] = 0;
	s_prodAge = 0;
	// dev: ages count logic frames (a render-frame count ran past the "catch" window when the game drew faster than it ticked)
	static UnsignedInt s_devFrame = 0;
	const UnsignedInt logicFrame = TheGameLogic ? TheGameLogic->getFrame() : 0;
	if (logicFrame != s_devFrame)
	{
		s_devFrame = logicFrame;
		for (DevPoint &dp : s_devPoint)
			if (dp.age > 0)
				++dp.age;
	}
	for (Int dp = 0; dp < 2; ++dp)	// dev: everything that draws near an artillery muzzle / impact
	if (s_log > 1 && s_devPoint[dp].age == 20)
	{
		for (ParticleSystem *sys : TheParticleSystemManager->getAllParticleSystems())
		{
			Particle *fp = sys->getFirstParticle();
			if (fp == nullptr || sys->getTemplate() == nullptr)
				continue;
			const Coord3D *q = fp->getPosition();
			const Real ex = q->x - s_devPoint[dp].pos.x, ey = q->y - s_devPoint[dp].pos.y;
			Vector3 scr(0.0f, 0.0f, 0.0f);
			camera->Project(scr, Vector3(q->x, q->y, q->z));
			if (ex * ex + ey * ey < 120.0f * 120.0f)
				fprintf(stderr, "GX_PROJFX near %s: id %d z %.0f screen (%.2f,%.2f) %s n %u size %.1f alpha %.2f shader %d tex %s\n", dp ? "impact" : "muzzle", (int)sys->getSystemID(), q->z,
					0.5f + 0.5f * scr.X, 0.5f - 0.5f * scr.Y, sys->getTemplate()->getName().str(), sys->getParticleCount(), fp->getSize(), fp->getAlpha(), (int)sys->m_shaderType, sys->m_particleTypeName.str());
		}
	}
	s_centreID[0] = s_centreID[1] = s_centreID[2] = INVALID_DRAWABLE_ID;

	// ---- gather burning missiles, nearest the camera first ----
	struct Cand { Drawable *d; MissileAIUpdate *m; Real dist2; };
	static std::vector<Cand> cands;
	cands.clear();
	for (Drawable *d = TheGameClient->firstDrawable(); d != nullptr; d = d->getNextDrawable())
	{
		if (!d->isKindOf(KINDOF_PROJECTILE))
			continue;
		Object *obj = d->getObject();
		if (obj == nullptr || obj->isEffectivelyDead())
			continue;
		++s_seenProjectiles;
		MissileAIUpdate *m = missileModule(obj);
		if (m != nullptr)
			++s_seenMissiles;
		if (s_log > 1)
		{
			static std::vector<const ThingTemplate *> s_named;
			const ThingTemplate *tt = d->getTemplate();
			if (std::find(s_named.begin(), s_named.end(), tt) == s_named.end())
			{
				s_named.push_back(tt);
				fprintf(stderr, "GX_PROJFX projectile %s missile %d exhaust %d\n", tt->getName().str(), m ? 1 : 0, (m && m->getExhaustID() != INVALID_PARTICLE_SYSTEM_ID) ? 1 : 0);
			}
		}
		if (m == nullptr && isTankShell(d))
		{
			const Coord3D *sp = d->getPosition();
			const Real sx = sp->x - camPos.X, sy = sp->y - camPos.Y, sz = sp->z - camPos.Z;
			if (sx * sx + sy * sy + sz * sz < MAX_CAMERA_DIST * MAX_CAMERA_DIST && !d->getFullyObscuredByShroud())
				shellTick(d, obj);
			continue;
		}
		if (m == nullptr || m->getExhaustID() == INVALID_PARTICLE_SYSTEM_ID)
			continue;	// not a missile, or its motor is not burning (drop phase)
		const Coord3D *p = d->getPosition();
		const Real dx = p->x - camPos.X, dy = p->y - camPos.Y, dz = p->z - camPos.Z;
		const Real d2 = dx * dx + dy * dy + dz * dz;
		if (d2 > MAX_CAMERA_DIST * MAX_CAMERA_DIST)
		{
			s_litBefore.insert((UnsignedInt)d->getID());
			continue;
		}
		++s_seenBurning;
		Cand c = { d, m, d2 };
		cands.push_back(c);
	}
	std::sort(cands.begin(), cands.end(), [](const Cand &a, const Cand &b) { return a.dist2 < b.dist2; });
	if ((Int)cands.size() > MAX_DECORATED)
	{
		for (size_t i = MAX_DECORATED; i < cands.size(); ++i)
			s_litBefore.insert((UnsignedInt)cands[i].d->getID());
		cands.resize(MAX_DECORATED);
	}

	Int emittedSmoke = 0, emittedFlame = 0, lights = 0;
	for (const Cand &c : cands)
	{
		Drawable *d = c.d;
		Object *obj = d->getObject();
		Track *track = nullptr;
		for (Track &t : s_tracks)
			if (t.drawID == d->getID()) { track = &t; break; }
		if (track == nullptr)
		{
			Track nt;
			nt.drawID = d->getID();
			nt.kind = KIND_MISSILE;
			nt.ballistic = d->isKindOf(KINDOF_BALLISTIC_MISSILE);
			const Real major = obj->getGeometryInfo().getMajorRadius();
			nt.ballistic = nt.ballistic || major >= 6.0f;
			nt.halfLength = std::min(10.0f, std::max(1.2f, 0.85f * major));
			nt.scale = nt.ballistic ? 2.2f : std::min(1.6f, std::max(0.8f, 0.45f * major));
			nt.seed = hash01((Real)nt.drawID * 0.37f) * 100.0f;
			nt.bornMs = nowMs;
			nt.litFrame = TheGameLogic->getFrame();
			nt.litPos = *obj->getPosition();
			{
				const char *nm = d->getTemplate()->getName().str();
				nt.homemade = strstr(nm, "RocketBuggy") != nullptr || strstr(nm, "BuggyRocket") != nullptr;
				if (s_homemadeAll)
					nt.homemade = !nt.ballistic;
			}
			if (nt.homemade && d->isInstanceIdentity())
			{
				// every rocket its own flight: amplitude, two wobble rates (fins / spin), phases (client hash, not the logic RNG)
				const Real h1 = hash01(nt.seed + 1.7f), h2 = hash01(nt.seed + 5.3f), h3 = hash01(nt.seed + 9.1f), h4 = hash01(nt.seed + 13.7f);
				nt.wobAmp = (1.4f + 2.6f * h1) * s_wobble;
				nt.wobW1 = 8.0f + 9.0f * h2;
				nt.wobW2 = 17.0f + 12.0f * h3;
				nt.wobP1 = 6.28f * h4;
				nt.wobP2 = 6.28f * hash01(nt.seed + 21.0f);
				nt.wobRatio = 0.35f + 0.5f * hash01(nt.seed + 31.0f);
			}
			else
				nt.homemade = false;
			if (TheGlobalData->isModernMissileLaunch() && s_litBefore.find((UnsignedInt)nt.drawID) == s_litBefore.end())
				easeSetup(nt, d, obj, c.m);
			s_tracks.push_back(nt);
			track = &s_tracks.back();
		}
		Track &t = *track;
		t.wanted = true;
		t.seenMs = nowMs;

		// stock exhaust (contrail streak + lens-flare slave) off while ours runs
		const ParticleSystemID exhaustID = c.m->getExhaustID();
		if (exhaustID != t.stockExhaust)
		{
			if (ParticleSystem *stock = findSys(exhaustID))
			{
				// GeneralsX @bugfix dhaap 25/12/2026 heroic red: our flame and smoke are made below, after this
				if (stock->getTemplate() != nullptr && strncmp(stock->getTemplate()->getName().str(), "Heroic", 6) == 0)
				{
					t.heroic = true;
					t.heroicTrail = stock->m_shaderType == ParticleSystemInfo::ADDITIVE;
				}
				stock->stop();
				t.stockExhaust = exhaustID;
				if (s_log > 1)
					fprintf(stderr, "GX_PROJFX stop exhaust %s (slave %s)\n", stock->getTemplate() ? stock->getTemplate()->getName().str() : "?",
						(stock->getSlave() && stock->getSlave()->getTemplate()) ? stock->getSlave()->getTemplate()->getName().str() : "none");
			}
		}

		Coord3D vel0 = { 0.0f, 0.0f, 0.0f };
		if (PhysicsBehavior *phys = obj->getPhysics())
			vel0 = *phys->getVelocity();
		// home-made rocket wobble: lateral / vertical offset and the matching small yaw / pitch, strongest just after launch, then
		// settling; faded out over the last ~60 units to the target so the drawn rocket meets the (unchanged) logic impact point
		Matrix3D easeInst(true);
		const Bool eased = t.ease && easeStep(t, d, vel0, nowMs, easeInst);
		if (eased && !t.homemade)
		{
			d->setInstanceMatrix(&easeInst);
			t.setInstance = true;
		}
		if (t.homemade)
		{
			const Real age = (Real)(nowMs - t.bornMs) * 0.001f;
			Real env = t.wobAmp * (1.0f - expf(-age / 0.06f)) * (0.35f + 0.65f * expf(-age / 0.7f));
			Coord3D target = *c.m->getTargetPosForFX();
			if (TheGameLogic != nullptr && c.m->getVictimIDForFX() != INVALID_ID)
				if (Object *victim = TheGameLogic->findObjectByID(c.m->getVictimIDForFX()))
					target = *victim->getPosition();
			const Coord3D *lp = obj->getPosition();
			const Real tdx = target.x - lp->x, tdy = target.y - lp->y, tdz = target.z - lp->z;
			const Real remain = sqrtf(tdx * tdx + tdy * tdy + tdz * tdz);
			env *= std::min(1.0f, std::max(0.0f, (remain - 15.0f) / 60.0f));
			const Real a1 = t.wobW1 * age + t.wobP1, a2 = t.wobW2 * age + t.wobP2;
			const Real oy = env * (sinf(a1) + 0.35f * sinf(a2));
			const Real oz = env * t.wobRatio * (cosf(a1 * 0.83f + 1.1f) + 0.3f * sinf(a2 * 1.3f));
			// heading follows the sideways motion of the offset (d offset / d t over the forward speed)
			const Real spd = std::max(4.0f, sqrtf(vel0.x * vel0.x + vel0.y * vel0.y + vel0.z * vel0.z) * 30.0f);
			const Real yaw = std::max(-0.25f, std::min(0.25f, env * (t.wobW1 * cosf(a1) + 0.35f * t.wobW2 * cosf(a2)) / spd));
			const Real pitch = std::max(-0.2f, std::min(0.2f, -env * t.wobRatio * (-0.83f * t.wobW1 * sinf(a1 * 0.83f + 1.1f)) / spd));
			Matrix3D inst(true);
			inst.Rotate_Z(yaw);
			inst.Rotate_Y(pitch);
			inst.Set_Translation(Vector3(0.0f, oy, oz));
			if (eased)
			{
				easeInst.postMul(inst);
				d->setInstanceMatrix(&easeInst);
			}
			else
				d->setInstanceMatrix(&inst);
			t.setInstance = true;
		}

		// the stock spark spray on the missile model (ParticleSysBone None SparksMedium): a stylised additive glow, off while ours runs
		if (t.boneScans < 4)
		{
			++t.boneScans;
			ParticleSystemManager::ParticleSystemList &systems = TheParticleSystemManager->getAllParticleSystems();
			for (ParticleSystemManager::ParticleSystemListIt it = systems.begin(); it != systems.end(); ++it)
			{
				ParticleSystem *sys = *it;
				if (sys != nullptr && sys->getAttachedDrawable() == d->getID() && sys->getShaderType() == ParticleSystemInfo::ADDITIVE
					&& sys->getSystemID() != t.flame && std::find(t.stockBone.begin(), t.stockBone.end(), sys->getSystemID()) == t.stockBone.end())
				{
					sys->stop();
					t.stockBone.push_back(sys->getSystemID());
				}
			}
		}

		// drawn transform: the nozzle sits behind the drawn origin along the model's forward axis
		Matrix3D scratch;
		Matrix3D drawn = *d->getMotionTransform(scratch);
		if (!d->isInstanceIdentity())
			drawn.postMul(*d->getInstanceMatrix());
		const Matrix3D *mtx = &drawn;
		Vector3 fwd = mtx->Get_X_Vector();
		fwd.Normalize();
		const Vector3 org = mtx->Get_Translation();
		if (!t.measured)
		{
			// the tail of the model itself: the collision radius put a Tomahawk's flame inside its body
			t.measured = true;
			OBBoxClass box;
			Bool found = false;
			for (DrawModule **dm = d->getDrawModules(); dm != nullptr && *dm != nullptr && !found; ++dm)
				if (ObjectDrawInterface *di = (*dm)->getObjectDrawInterface())
					found = di->clientOnly_getRenderObjBoundBox(&box);
			if (found)
			{
				Real reach = 0.0f;
				for (Int k = 0; k < 3; ++k)
					reach += box.Extent[k] * fabsf(box.Basis[0][k] * fwd.X + box.Basis[1][k] * fwd.Y + box.Basis[2][k] * fwd.Z);
				const Real tail = reach - Vector3::Dot_Product(box.Center - org, fwd);
				if (tail > 0.5f && tail < 25.0f)
					t.halfLength = tail;
				if (s_log > 1)
					fprintf(stderr, "GX_PROJFX tail %s %.1f (radius %.1f)\n", d->getTemplate()->getName().str(), tail, obj->getGeometryInfo().getMajorRadius());
			}
		}
		Coord3D nozzle;
		nozzle.x = org.X - fwd.X * t.halfLength;
		nozzle.y = org.Y - fwd.Y * t.halfLength;
		nozzle.z = org.Z - fwd.Z * t.halfLength;

		Coord3D vel = { 0.0f, 0.0f, 0.0f };	// units / logic frame
		if (PhysicsBehavior *phys = obj->getPhysics())
			vel = *phys->getVelocity();

		const Bool visible = !d->isDrawableEffectivelyHidden() && !d->getFullyObscuredByShroud()
			&& d->getStealthLook() != STEALTHLOOK_INVISIBLE
			&& !camera->Cull_Sphere(SphereClass(Vector3(nozzle.x, nozzle.y, nozzle.z), 120.0f));

		const Coord3D from = t.hasNozzle ? t.lastNozzle : nozzle;
		const Real sx = nozzle.x - from.x, sy = nozzle.y - from.y, sz = nozzle.z - from.z;
		const Real seg = sqrtf(sx * sx + sy * sy + sz * sz);
		t.lastNozzle = nozzle;
		const Bool jumped = !t.hasNozzle || seg > 80.0f;	// first sight or a snap: no streak of puffs across the gap
		t.hasNozzle = true;
		if (!visible)
		{
			t.smokeCarry = 0.0f;
			continue;
		}

		++s_seenEmitFrames;
		if (s_devProducer != INVALID_ID && obj->getProducerID() == s_devProducer)
		{
			const Int age = (Int)(TheGameLogic->getFrame() - t.litFrame) + 1;
			const UnsignedInt now = TheGameLogic->getFrame();
			if (t.drawID == s_prodID || s_prodSeen + 1 < now)	// follow one missile until it is gone, then the next one
			{
				s_prodAge = age; s_prodID = t.drawID; s_prodLaunch = t.litPos; s_prodSeen = now;
			}
		}
		{
			++t.shownFrames;
			Vector3 ndc;
			if (camera->Project(ndc, Vector3(nozzle.x, nozzle.y, nozzle.z)) == CameraClass::INSIDE_FRUSTUM && fabsf(ndc.X) < 0.35f && fabsf(ndc.Y) < 0.35f)
			{
				const Int k = t.kind == KIND_MISSILE ? 1 : 2;
				if (t.shownFrames > s_centreAge[k]) { s_centreAge[k] = t.shownFrames; s_centreID[k] = t.drawID; }
				if (t.shownFrames > s_centreAge[0]) { s_centreAge[0] = t.shownFrames; s_centreID[0] = t.drawID; }
			}
		}
		if (s_log > 2 && (t.shownFrames < 4 || t.shownFrames % 8 == 0))
		{
			Vector3 n2;
			camera->Project(n2, Vector3(nozzle.x, nozzle.y, nozzle.z));
			fprintf(stderr, "GX_PROJFX fly %s #%d f %d org (%.0f,%.0f,%.0f) fwd (%.2f,%.2f,%.2f) vel (%.1f,%.1f,%.1f) nozzle screen (%.2f,%.2f) seg %.1f scale %.1f\n",
				d->getTemplate()->getName().str(), (Int)t.drawID, (Int)t.shownFrames, org.X, org.Y, org.Z, fwd.X, fwd.Y, fwd.Z, vel.x, vel.y, vel.z,
				0.5f + 0.5f * n2.X, 0.5f - 0.5f * n2.Y, seg, t.scale);
		}
		// ---- smoke trail, by distance ----
		if (findSys(t.smoke) == nullptr)
			if (ParticleSystem *sys = createSmoke(t))
				t.smoke = sys->getSystemID();
		if (ParticleSystem *sys = findSys(t.smoke))
		{
			sys->m_driftVelocity.x = windX;
			sys->m_driftVelocity.y = windY;
			sys->m_driftVelocity.z = 0.02f;
			if (!jumped)
			{
				const Real spacing = std::max(1.2f, 1.6f * t.scale * s_smokeSize) * s_smokeSpacing;
				t.smokeCarry += seg;
				const Int n = std::min(24, (Int)(t.smokeCarry / spacing));
				if (n > 0)
				{
					// puffs evenly over this frame's stretch of the drawn path (from the last nozzle position to the nozzle)
					// behind the flame: smoke at the nozzle itself hides it
					const Real back = s_flameSize * t.scale * (t.ballistic ? 3.0f : 0.8f);
					const Coord3D s0 = { from.x - fwd.X * back, from.y - fwd.Y * back, from.z - fwd.Z * back };
					const Coord3D s1 = { nozzle.x - fwd.X * back, nozzle.y - fwd.Y * back, nozzle.z - fwd.Z * back };
					emittedSmoke += sys->emitModern(s0, s1, n);
					t.smokeCarry -= (Real)n * spacing;
				}
			}
		}

		if (t.heroic && findSys(t.redBody) == nullptr)	// made before the flame: drawn under it
			if (ParticleSystem *sys = createFlame(t, true))
				t.redBody = sys->getSystemID();
		// ---- motor flame core, by time ----
		if (findSys(t.flame) == nullptr)
			if (ParticleSystem *sys = createFlame(t))
				t.flame = sys->getSystemID();
		Real flick = 0.82f + 0.10f * sinf(t01 * 31.0f + t.seed) + 0.08f * sinf(t01 * 53.0f + 2.1f * t.seed);
		if (t.homemade)	// a crude motor sputters
			flick *= 0.75f + 0.5f * hash01(t01 * 97.0f + t.seed);
		t.flameCarry += dt * 75.0f * (t.ballistic ? 3.0f : 1.0f);
		const Int flames = std::min(8, (Int)t.flameCarry);
		t.flameCarry -= (Real)flames;
		for (Int layer = 0; layer < 2; ++layer)
		{
			ParticleSystem *sys = findSys(layer == 0 ? t.redBody : t.flame);
			if (sys == nullptr)
				continue;
			sys->m_driftVelocity = vel;	// the bits ride with the missile (render-rate integration)
			if (t.ease)
			{
				// GeneralsX @feature dhaap 25/12/2026 ModernMissileLaunch: the drawn missile is slower than logic at first and faster in the catch-up, and any velocity
				// lags such an acceleration by a frame (a gap behind the tail): the bits are moved with the nozzle itself
				sys->m_driftVelocity.zero();
				if (!jumped)
					for (Particle *q = sys->getFirstParticle(); q != nullptr; q = q->m_systemNext)
					{
						q->m_pos.x += sx; q->m_pos.y += sy; q->m_pos.z += sz;
					}
			}
			if (flames > 0)
			{
				const Real grow = !t.heroic ? 1.0f : (layer == 0 ? (t.ballistic ? 1.9f : 2.7f) : (t.ballistic ? 1.35f : 1.5f));	// a heroic motor's red flame must read at game distance
				const Real fs = s_flameSize * t.scale * (t.ballistic ? 1.8f : 1.0f);
				sys->m_startSize.setRange(0.7f * fs * flick * grow, 1.0f * fs * flick * grow);
				Coord3D tail = nozzle;
				const Real len = (t.ballistic ? 1.7f : 0.6f) * fs * (t.heroic ? (t.ballistic ? 1.3f : 4.0f) : 1.0f);	// a booster's flame is a long tongue
				tail.x -= fwd.X * len; tail.y -= fwd.Y * len; tail.z -= fwd.Z * len;
				emittedFlame += sys->emitModern(tail, nozzle, t.heroic ? flames * 2 : flames);
			}
		}

		// ---- motor light ----
		W3DFireLights::addMotorLight(Vector3(nozzle.x - fwd.X, nozzle.y - fwd.Y, nozzle.z - fwd.Z),
			s_light * flick * (t.ballistic ? 1.3f : 0.7f) * (t.heroic ? 0.6f : 1.0f), t.heroic);
		++lights;
	}

	releaseShells(false);
	updateCookOffs(dt, windX, windY);	// GeneralsX @feature dhaap 27/12/2026 ModernCookOff

	// ---- let go of missiles that are gone, burned out or no longer decorated ----
	for (size_t i = 0; i < s_tracks.size();)
	{
		Track &t = s_tracks[i];
		if (!t.wanted)
		{
			releaseTrack(t, false);
			t = s_tracks.back();
			s_tracks.pop_back();
			continue;
		}
		++i;
	}

	if (s_log > 0 && nowMs - s_lastLogMs > 2000)
	{
		s_lastLogMs = nowMs;
		UnsignedInt liveSmoke = 0, liveFlame = 0;
		Int sysSmoke = 0, sysFlame = 0;
		for (Track &t : s_tracks)
		{
			if (ParticleSystem *sys = findSys(t.smoke)) { ++sysSmoke; liveSmoke += sys->getParticleCount(); }
			if (ParticleSystem *sys = findSys(t.flame)) { ++sysFlame; liveFlame += sys->getParticleCount(); }
		}
		{
			ParticleSystem *a = findSys(s_sparkSys), *b = findSys(s_puffSys), *c = findSys(s_dustSys);
			fprintf(stderr, "GX_PROJFX bullet impacts %d made %d live spark %u puff %u dust %u last (%.0f,%.0f,%.0f) cam (%.0f,%.0f,%.0f)\n", s_impactLog, s_impactMade,
				a ? a->getParticleCount() : 0u, b ? b->getParticleCount() : 0u, c ? c->getParticleCount() : 0u, s_lastHit.x, s_lastHit.y, s_lastHit.z, s_camPos.X, s_camPos.Y, s_camPos.Z);
			s_impactMade = 0;
			if (b && b->getFirstParticle())
			{
				Particle *pp = b->getFirstParticle();
				const Coord3D *pos = pp->getPosition();
				Vector3 scr;
				const int pr = (int)camera->Project(scr, Vector3(pos->x, pos->y, pos->z));
				fprintf(stderr, "GX_PROJFX puff p0 (%.0f,%.0f,%.0f) size %.1f alpha %.2f screen %d (%.2f,%.2f) n %u\n", pos->x, pos->y, pos->z, pp->getSize(), pp->getAlpha(), pr, 0.5f + 0.5f * scr.X, 0.5f - 0.5f * scr.Y, b->getParticleCount());
			}
		}
		s_impactLog = 0;
		fprintf(stderr, "GX_PROJFX shells %d casings %d shell hits %d\n", s_shellLog, s_casingLog, s_shellHitLog);
		s_shellLog = s_casingLog = s_shellHitLog = 0;
		fprintf(stderr, "GX_PROJFX live smoke %d sys %u particles, flame %d sys %u particles\n", sysSmoke, liveSmoke, sysFlame, liveFlame);
		fprintf(stderr, "GX_PROJFX projectile-frames %d missile-frames %d burning-frames %d emit-frames %d now burning %d tracks %d smoke+%d flame+%d lights %d\n", s_seenProjectiles, s_seenMissiles, s_seenBurning, s_seenEmitFrames, (int)cands.size(), (int)s_tracks.size(), emittedSmoke, emittedFlame, lights);
		s_seenProjectiles = s_seenMissiles = s_seenBurning = s_seenEmitFrames = 0;
	}
	(void)FORGET_MS;
}

int W3DProjectileFX::devCentreAge(int kind)
{
	if (kind == 6)
		return s_prodAge;
	if (kind == 3 || kind == 4 || kind == 5)
		return s_devPoint[kind - 3].age < (kind == 5 ? 2000 : 400) ? s_devPoint[kind - 3].age : 0;
	return (kind >= 0 && kind < 3) ? s_centreAge[kind] : 0;
}

bool W3DProjectileFX::devCentrePoint(int kind, float &x, float &y)
{
	if (kind != 3 && kind != 4 && kind != 5 && kind != 6)
		return false;
	// the ground point seen behind the event, so that a muzzle high above the ground lands at the screen centre
	const Coord3D &p = kind == 6 ? s_prodLaunch : s_devPoint[kind - 3].pos;
	const Real h = p.z - (TheTerrainLogic ? TheTerrainLogic->getGroundHeight(p.x, p.y) : p.z);
	const Real k = s_camForward.Z < -0.1f ? h / -s_camForward.Z : 0.0f;
	x = p.x + s_camForward.X * k;
	y = p.y + s_camForward.Y * k;
	return true;
}

unsigned int W3DProjectileFX::devCentreID(int kind)
{
	if (kind == 6)
		return (unsigned int)s_prodID;
	return (kind >= 0 && kind < 3) ? (unsigned int)s_centreID[kind] : 0u;
}

// GeneralsX @feature dhaap 24/12/2026 ModernFireballs dev
void W3DProjectileFX::devMark(float x, float y, float z)
{
	s_devPoint[2].pos.x = x; s_devPoint[2].pos.y = y; s_devPoint[2].pos.z = z; s_devPoint[2].age = 1;
}

void W3DProjectileFX::devSetProducer(unsigned int objectID)
{
	s_devProducer = (ObjectID)objectID;
	s_prodAge = 0;
	s_prodID = INVALID_DRAWABLE_ID;
}
