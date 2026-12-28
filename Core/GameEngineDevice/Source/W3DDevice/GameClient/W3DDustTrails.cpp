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

// FILE: W3DDustTrails.cpp ////////////////////////////////////////////////////
// GeneralsX @feature dhaap 08/12/2026 ModernDustTrails, see W3DDustTrails.h.

#include "W3DDevice/GameClient/W3DDustTrails.h"
#include <math.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <ctype.h>
#include <string>
#include <vector>
#include <algorithm>
#include <unordered_map>
#include "Common/GameType.h"
#include "Common/GlobalData.h"
#include "Common/GraphicsMaster.h"
#include "Common/Geometry.h"
#include "Common/KindOf.h"
#include "Common/TerrainTypes.h"
#include "GameClient/Drawable.h"
#include "GameClient/GameClient.h"
#include "GameClient/ParticleSys.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/ScriptEngine.h"	// GeneralsX @feature dhaap 11/12/2026 ModernVehicleDust: breeze
#include "GameLogic/Object.h"
#include "GameLogic/TerrainLogic.h"
#include "GameLogic/Module/PhysicsUpdate.h"
#include "W3DDevice/GameClient/BaseHeightMap.h"
#include "W3DDevice/GameClient/WorldHeightMap.h"
#include "WW3D2/camera.h"
#include "WW3D2/ww3d.h"
#include "WWMath/sphere.h"

namespace
{
	struct DustSlot
	{
		DrawableID drawID;
		ParticleSystemID sysID;
		UnsignedInt lastWantedMs;
		UnsignedInt lastWantedFrame;
		Real r, g, b;
	};

	struct DustCandidate
	{
		Drawable *draw;
		Real dist2;
		Real speed;		///< world units per logic frame (xy)
		Real amount;	///< 0..1 from the terrain class
		Real r, g, b;	///< target dust colour
		Real major, minor;
	};

	std::vector<DustSlot> s_slots;
	std::unordered_map<std::string, Real> s_classAmount;	///< terrain texture class name -> dust amount
	std::unordered_map<std::string, Real> s_classAmountVD;	///< GeneralsX @feature dhaap 11/12/2026 ModernVehicleDust: same, realistic set
	std::unordered_map<std::string, Bool> s_classSnow;		///< GeneralsX @feature dhaap 11/12/2026 ModernVehicleDust: class is snow
	const ParticleSystemTemplate *s_template = nullptr;
	Bool s_templateLooked = false;

	// tuning (GX_DUST=rate,size,alpha,maxDist)
	Bool s_tuned = false;
	Real s_spacing = 5.0f;		///< world units travelled per burst at full rate
	Real s_sizeScale = 1.0f;
	Real s_alphaScale = 1.0f;
	Real s_maxDist = 1400.0f;	///< no dust farther than this from the camera
	Int s_log = -1;
	UnsignedInt s_frame = 0;
	UnsignedInt s_lastLog = 0;

	const Real MIN_SPEED = 0.12f;	///< units / logic frame (~3.6 units/s)
	const UnsignedInt KEEP_MS = 2500;	///< an idle emitter is destroyed after this long

	// GeneralsX @feature dhaap 11/12/2026 ModernVehicleDust: realistic wheel / track dust on top of ModernDustTrails. Dust
	// billows low and spreads along the ground, lingers ~4 s and drifts with the map breeze, takes the ground colour (sand,
	// dirt, powder snow; nothing on asphalt / concrete / grass / ice), scales with speed, uses the soft cloud sprite (lit and
	// soft-faded by the existing particle path). Tuning: GX_VDUST=life,spread,drift,alpha,size.
	// GeneralsX @tweak dhaap 18/12/2026 user: driving dust was too much -> alpha 0.4 -> 0.26, life 1.8 -> 1.3, size 1.7 -> 1.4
	Real s_vdLife = 1.3f, s_vdSpread = 2.0f, s_vdDrift = 1.2f, s_vdAlpha = 0.26f, s_vdSize = 1.4f;	// review rounds 1-8 (open desert)
	const char *const VD_SPRITE = "EXCloud01.tga";
	const UnsignedInt VD_MAX_PARTICLES = 900;	///< lingering puffs live ~3x longer than the stock trail

	Bool vehicleDust()
	{
		return TheGlobalData != nullptr && TheGlobalData->isModernVehicleDust();
	}

	void loadTuning()
	{
		if (s_tuned)
			return;
		s_tuned = true;
		if (const char *e = getenv("GX_DUST"))
		{
			float a = s_spacing, b = s_sizeScale, c = s_alphaScale, d = s_maxDist;
			sscanf(e, "%f,%f,%f,%f", &a, &b, &c, &d);
			s_spacing = a > 0.5f ? a : 0.5f; s_sizeScale = b; s_alphaScale = c; s_maxDist = d;
		}
		if (const char *e = getenv("GX_VDUST"))	// GeneralsX @feature dhaap 11/12/2026 ModernVehicleDust
			sscanf(e, "%f,%f,%f,%f,%f", &s_vdLife, &s_vdSpread, &s_vdDrift, &s_vdAlpha, &s_vdSize);
		const char *l = getenv("GX_DUST_LOG");
		s_log = (l && *l == '1') ? 1 : 0;
	}

	Bool containsAny(const std::string &s, const char *const *words)
	{
		for (; *words; ++words)
			if (s.find(*words) != std::string::npos)
				return true;
		return false;
	}

	/// how much dust a terrain texture class kicks up (0 = none)
	Real dustAmountForClassVD(const AsciiString &name, Bool &snow);

	Real dustAmountForClass(const AsciiString &name)
	{
		std::string key(name.str() ? name.str() : "");
		auto it = s_classAmount.find(key);
		if (it != s_classAmount.end())
			return it->second;

		Real amount = 0.8f;	// unknown class: assume loose ground
		if (TheTerrainTypes && !name.isEmpty())
		{
			if (TerrainType *t = TheTerrainTypes->findTerrain(name))
			{
				switch (t->getClass())
				{
					case TERRAIN_DESERT_1: case TERRAIN_DESERT_2: case TERRAIN_DESERT_3:
					case TERRAIN_DIRT: case TERRAIN_SAND: case TERRAIN_ACCENT_SAND:
					case TERRAIN_LIVE_DESERT: case TERRAIN_DRY_DESERT: case TERRAIN_TROPICAL_BEACH:
					case TERRAIN_FIELD: case TERRAIN_TRANSITION: case TERRAIN_RUGGED_MOUNTAIN:
						amount = 1.0f; break;
					case TERRAIN_EASTERN_EUROPE_1: case TERRAIN_EASTERN_EUROPE_2: case TERRAIN_EASTERN_EUROPE_3:
					case TERRAIN_CHINA:
						amount = 0.7f; break;
					case TERRAIN_ROCK: case TERRAIN_ACCENT_ROCK: case TERRAIN_CLIFF:
						amount = 0.5f; break;
					case TERRAIN_GRASS: case TERRAIN_ACCENT_GRASS: case TERRAIN_BEACH_PARK:
					case TERRAIN_SWISS_1: case TERRAIN_SWISS_2: case TERRAIN_SWISS_3:
						amount = 0.4f; break;
					case TERRAIN_ASPHALT: case TERRAIN_CONCRETE: case TERRAIN_URBAN: case TERRAIN_RESIDENTIAL:
					case TERRAIN_COBBLESTONE_GRASS: case TERRAIN_WOOD:
					case TERRAIN_SNOW_1: case TERRAIN_SNOW_2: case TERRAIN_SNOW_3:
					case TERRAIN_RUGGED_SNOW: case TERRAIN_FLAT_SNOW:
						amount = 0.0f; break;
					default:
						break;
				}
			}
		}
		// name heuristic (texture class names are free text in custom maps)
		std::string lower(key);
		for (char &ch : lower)
			ch = (char)tolower((unsigned char)ch);
		static const char *const paved[] = { "road", "asphalt", "concrete", "pave", "cobble", "brick", "street",
			"sidewalk", "urban", "plaza", "parking", "runway", "tarmac", "floor", "snow", "ice", "water", nullptr };
		static const char *const loose[] = { "sand", "dirt", "desert", "dust", "gravel", "mud", "dune", nullptr };
		if (containsAny(lower, paved))
			amount = 0.0f;
		else if (containsAny(lower, loose) && amount < 1.0f)
			amount = 1.0f;

		s_classAmount[key] = amount;
		if (s_log > 0)
			fprintf(stderr, "GX_DUST class '%s' amount %.2f\n", key.c_str(), amount);
		return amount;
	}

	// GeneralsX @feature dhaap 11/12/2026 ModernVehicleDust: realistic set. Loose ground (sand, desert, dirt, gravel, field)
	// dusts fully, rock / european soil a little, powder snow kicks up white; asphalt, concrete, urban, grass, ice, mud and
	// water none (wet / bound / vegetated surfaces do not dust).
	Real dustAmountForClassVD(const AsciiString &name, Bool &snow)
	{
		std::string key(name.str() ? name.str() : "");
		auto it = s_classAmountVD.find(key);
		if (it != s_classAmountVD.end())
		{
			snow = s_classSnow[key];
			return it->second;
		}
		Real amount = 0.8f;
		snow = false;
		if (TheTerrainTypes && !name.isEmpty())
		{
			if (TerrainType *t = TheTerrainTypes->findTerrain(name))
			{
				switch (t->getClass())
				{
					case TERRAIN_DESERT_1: case TERRAIN_DESERT_2: case TERRAIN_DESERT_3:
					case TERRAIN_DIRT: case TERRAIN_SAND: case TERRAIN_ACCENT_SAND:
					case TERRAIN_LIVE_DESERT: case TERRAIN_DRY_DESERT: case TERRAIN_TROPICAL_BEACH:
					case TERRAIN_FIELD: case TERRAIN_TRANSITION: case TERRAIN_RUGGED_MOUNTAIN:
						amount = 1.0f; break;
					case TERRAIN_EASTERN_EUROPE_1: case TERRAIN_EASTERN_EUROPE_2: case TERRAIN_EASTERN_EUROPE_3:
					case TERRAIN_CHINA:
						amount = 0.55f; break;
					case TERRAIN_ROCK: case TERRAIN_ACCENT_ROCK: case TERRAIN_CLIFF:
						amount = 0.35f; break;
					case TERRAIN_SNOW_1: case TERRAIN_SNOW_2: case TERRAIN_SNOW_3:
					case TERRAIN_RUGGED_SNOW: case TERRAIN_FLAT_SNOW:
						amount = 0.75f; snow = true; break;
					case TERRAIN_GRASS: case TERRAIN_ACCENT_GRASS: case TERRAIN_BEACH_PARK:
					case TERRAIN_SWISS_1: case TERRAIN_SWISS_2: case TERRAIN_SWISS_3:
					case TERRAIN_ASPHALT: case TERRAIN_CONCRETE: case TERRAIN_URBAN: case TERRAIN_RESIDENTIAL:
					case TERRAIN_COBBLESTONE_GRASS: case TERRAIN_WOOD:
						amount = 0.0f; break;
					default:
						break;
				}
			}
		}
		std::string lower(key);
		for (char &ch : lower)
			ch = (char)tolower((unsigned char)ch);
		static const char *const none[] = { "road", "asphalt", "concrete", "pave", "cobble", "brick", "street", "sidewalk",
			"urban", "plaza", "parking", "runway", "tarmac", "floor", "ice", "water", "grass", "lawn", "mud", "swamp", nullptr };
		static const char *const loose[] = { "sand", "dirt", "desert", "dust", "gravel", "dune", nullptr };
		static const char *const powder[] = { "snow", nullptr };
		if (containsAny(lower, none))
			amount = 0.0f, snow = false;
		else if (containsAny(lower, powder))
			amount = 0.75f, snow = true;
		else if (containsAny(lower, loose) && amount < 1.0f)
			amount = 1.0f;
		s_classAmountVD[key] = amount;
		s_classSnow[key] = snow;
		if (s_log > 0)
			fprintf(stderr, "GX_DUST (vehicle dust) class '%s' amount %.2f%s\n", key.c_str(), amount, snow ? " snow" : "");
		return amount;
	}

	/// dust amount and colour under a world position; false = no dust here
	Bool sampleGround(Real x, Real y, Real &amount, Real &r, Real &g, Real &b)
	{
		if (TheTerrainLogic && TheTerrainLogic->isUnderwater(x, y))
			return false;
		WorldHeightMap *map = TheTerrainRenderObject ? TheTerrainRenderObject->getMap() : nullptr;
		if (map == nullptr)
			return false;
		Bool snow = false;
		const Bool vd = vehicleDust();	// GeneralsX @feature dhaap 11/12/2026 ModernVehicleDust
		amount = vd ? dustAmountForClassVD(map->getTerrainNameAt(x, y), snow) : dustAmountForClass(map->getTerrainNameAt(x, y));
		if (amount <= 0.0f)
			return false;

		RGBColor c;
		map->getTerrainColorAt(x, y, &c);
		if (vd && snow)
		{
			// powder snow: bright, faintly blue-white whatever the painted tile tint
			const Real lum = 0.3f * c.red + 0.59f * c.green + 0.11f * c.blue;
			r = 0.80f + 0.10f * lum; g = 0.83f + 0.10f * lum; b = 0.88f + 0.08f * lum;
			return true;
		}
		const Real lum = 0.3f * c.red + 0.59f * c.green + 0.11f * c.blue;
		const Real mx = std::max(c.red, std::max(c.green, c.blue));
		const Real mn = std::min(c.red, std::min(c.green, c.blue));
		const Real sat = mx > 0.001f ? (mx - mn) / mx : 0.0f;
		// albedo heuristic: dark neutral grey reads as tarmac / concrete
		if (sat < 0.07f && lum < 0.42f)
			amount *= 0.3f;
		// dust is the fine, pale part of the ground: desaturate a little and lift
		r = c.red + (lum - c.red) * 0.35f;
		g = c.green + (lum - c.green) * 0.35f;
		b = c.blue + (lum - c.blue) * 0.35f;
		// green / grassy tiles: kick up soil, not green haze (ModernVehicleDust: green ground does not dust at all)
		if (vd && c.green > c.red * 1.04f && c.green > c.blue * 1.08f)
			return false;
		if (c.green > c.red * 1.02f && c.green > c.blue)
		{
			r += (0.56f - r) * 0.65f; g += (0.50f - g) * 0.65f; b += (0.38f - b) * 0.65f;
			amount *= 0.8f;
		}
		r = r * 1.1f + 0.08f; g = g * 1.1f + 0.08f; b = b * 1.1f + 0.08f;
		if (vd)
		{
			// GeneralsX @feature dhaap 11/12/2026 ModernVehicleDust: airborne fines are paler than the ground they come from
			r += (0.95f - r) * 0.6f; g += (0.90f - g) * 0.6f; b += (0.78f - b) * 0.6f;
		}
		r = std::min(std::max(r, 0.18f), 0.92f);
		g = std::min(std::max(g, 0.16f), 0.90f);
		b = std::min(std::max(b, 0.12f), 0.86f);
		return true;
	}

	/// rewrite the per-instance parameters of a fresh system (copied from the template at construction)
	void configureSystem(ParticleSystem *sys, Real major, Real minor)
	{
		sys->m_lifetime.setRange(46.0f, 70.0f);
		sys->m_startSize.setRange(3.2f, 4.8f);
		sys->m_startSizeRate.setRange(0.0f, 0.0f);
		sys->m_sizeRate.setRange(0.42f, 0.70f);
		sys->m_sizeRateDamping.setRange(0.965f, 0.98f);
		sys->m_angleZ.setRange(0.0f, 6.28f);
		sys->m_angularRateZ.setRange(-0.012f, 0.012f);
		sys->m_angularDamping.setRange(0.99f, 0.99f);
		sys->m_velDamping.setRange(0.92f, 0.95f);
		sys->m_gravity = 0.0f;
		sys->m_driftVelocity.x = 0.0f; sys->m_driftVelocity.y = 0.0f; sys->m_driftVelocity.z = 0.10f;
		sys->m_colorScale.setRange(0.0f, 0.0f);
		sys->m_burstDelay.setRange(10.0f, 10.0f);
		sys->m_burstCount.setRange(1.0f, 2.6f);
		sys->m_emissionVelocityType = ParticleSystemInfo::OUTWARD;
		sys->m_emissionVelocity.outward.speed.setRange(0.04f, 0.30f);
		sys->m_emissionVelocity.outward.otherSpeed.setRange(0.0f, 0.12f);
		sys->m_emissionVolumeType = ParticleSystemInfo::LINE;
		const Real back = -0.85f * major;
		const Real half = 0.85f * minor;
		sys->m_emissionVolume.line.start.x = back; sys->m_emissionVolume.line.start.y = -half; sys->m_emissionVolume.line.start.z = 0.8f;
		sys->m_emissionVolume.line.end.x = back; sys->m_emissionVolume.line.end.y = half; sys->m_emissionVolume.line.end.z = 0.8f;
		sys->m_isEmissionVolumeHollow = false;
		sys->m_isEmitAboveGroundOnly = false;
		sys->m_windMotion = ParticleSystemInfo::WIND_MOTION_NOT_USED;
		for (Int k = 0; k < MAX_KEYFRAMES; ++k)
		{
			sys->m_alphaKey[k].var.setRange(0.0f, 0.0f);
			sys->m_alphaKey[k].frame = 0;
			sys->m_colorKey[k].color.red = sys->m_colorKey[k].color.green = sys->m_colorKey[k].color.blue = 0.0f;
			sys->m_colorKey[k].frame = 0;
		}
		sys->setSaveable(FALSE);
		if (vehicleDust())
		{
			// GeneralsX @feature dhaap 11/12/2026 ModernVehicleDust: low, wide, lingering billows. Puffs start small just above
			// the ground behind the wheels / tracks, are thrown sideways and back (not up), grow a lot while they slow down
			// and settle, then hang for seconds and drift with the breeze (drift set per frame in update).
			sys->m_particleTypeName = VD_SPRITE;	// soft round cloud instead of the flat dust puff
			sys->m_lifetime.setRange(95.0f * s_vdLife, 140.0f * s_vdLife);
			sys->m_startSize.setRange(2.0f, 4.6f);	// per-puff variation reads as volume
			sys->m_sizeRate.setRange(0.55f * s_vdSpread, 0.85f * s_vdSpread);
			sys->m_sizeRateDamping.setRange(0.972f, 0.982f);
			sys->m_angularRateZ.setRange(-0.006f, 0.006f);
			sys->m_velDamping.setRange(0.90f, 0.93f);
			sys->m_driftVelocity.z = 0.025f;
			sys->m_emissionVelocity.outward.speed.setRange(0.10f * s_vdSpread, 0.45f * s_vdSpread);
			sys->m_emissionVelocity.outward.otherSpeed.setRange(0.0f, 0.10f);
			sys->m_emissionVolume.line.start.z = 0.35f;
			sys->m_emissionVolume.line.end.z = 0.35f;
			sys->m_emissionVolume.line.start.y = -1.1f * minor;
			sys->m_emissionVolume.line.end.y = 1.1f * minor;
			// GeneralsX @feature dhaap 28/12/2026 ModernSmokeLighting (blind review: faint flat smudges that float beside the vehicle):
			// the animated gas sprite, lit from the sun through its light vectors, born at the wheels
			if (ParticleSystem::smokeTurnsFreely())
			{
				sys->setFlipbook(4, 4, 0.12f, 0.9f, "GXSmokeFB.tga");
				sys->setSizeMultiplier(ParticleSystem::FLIPBOOK_SMOKE_SIZE);
				sys->m_emissionVolume.line.start.x = sys->m_emissionVolume.line.end.x = -0.6f * major;
			}
		}
	}

	void setLook(ParticleSystem *sys, const DustSlot &slot, Real amount)
	{
		if (vehicleDust())
		{
			// GeneralsX @feature dhaap 11/12/2026 ModernVehicleDust: quick fade in, a long thin hang, slow fade out; colour drifts
			// slightly lighter as the coarse part settles out
			const Real a = std::min(1.0f, amount) * s_alphaScale * s_vdAlpha;
			sys->m_alphaKey[0].var.setRange(0.0f, 0.0f); sys->m_alphaKey[0].frame = 0;
			sys->m_alphaKey[1].var.setRange(0.34f * a, 0.44f * a); sys->m_alphaKey[1].frame = 6;
			if (ParticleSystem::smokeTurnsFreely())
			{
				// GeneralsX @feature dhaap 28/12/2026 thick where it is thrown up, at once; the long thin hang stays as it was
				sys->m_alphaKey[1].var.setRange(0.62f * a, 0.80f * a); sys->m_alphaKey[1].frame = 3;
			}
			// the keys stretch with the lifetime multiplier (the puffs fade out when they die, not at a fixed frame)
			sys->m_alphaKey[2].var.setRange(0.16f * a, 0.28f * a); sys->m_alphaKey[2].frame = (UnsignedInt)(40.0f * s_vdLife);
			sys->m_alphaKey[3].var.setRange(0.06f * a, 0.12f * a); sys->m_alphaKey[3].frame = (UnsignedInt)(95.0f * s_vdLife);
			sys->m_alphaKey[4].var.setRange(0.0f, 0.0f); sys->m_alphaKey[4].frame = (UnsignedInt)(140.0f * s_vdLife);
			sys->m_colorKey[0].color.red = slot.r; sys->m_colorKey[0].color.green = slot.g; sys->m_colorKey[0].color.blue = slot.b;
			sys->m_colorKey[0].frame = 0;
			sys->m_colorKey[1].color.red = std::min(1.0f, slot.r * 1.05f + 0.03f);
			sys->m_colorKey[1].color.green = std::min(1.0f, slot.g * 1.05f + 0.03f);
			sys->m_colorKey[1].color.blue = std::min(1.0f, slot.b * 1.05f + 0.03f);
			sys->m_colorKey[1].frame = (UnsignedInt)(80.0f * s_vdLife);
			return;
		}
		// soft fade in, long thin tail; the amount (terrain class) scales opacity
		const Real a = std::min(1.0f, amount) * s_alphaScale;
		sys->m_alphaKey[0].var.setRange(0.0f, 0.0f); sys->m_alphaKey[0].frame = 0;
		sys->m_alphaKey[1].var.setRange(0.44f * a, 0.56f * a); sys->m_alphaKey[1].frame = 5;
		sys->m_alphaKey[2].var.setRange(0.27f * a, 0.35f * a); sys->m_alphaKey[2].frame = 26;
		sys->m_alphaKey[3].var.setRange(0.0f, 0.0f); sys->m_alphaKey[3].frame = 70;
		sys->m_colorKey[0].color.red = slot.r; sys->m_colorKey[0].color.green = slot.g; sys->m_colorKey[0].color.blue = slot.b;
		sys->m_colorKey[0].frame = 0;
		sys->m_colorKey[1].color.red = std::min(1.0f, slot.r * 1.06f + 0.02f);
		sys->m_colorKey[1].color.green = std::min(1.0f, slot.g * 1.06f + 0.02f);
		sys->m_colorKey[1].color.blue = std::min(1.0f, slot.b * 1.06f + 0.02f);
		sys->m_colorKey[1].frame = 40;
	}

	void releaseAll()
	{
		if (TheParticleSystemManager)
		{
			for (const DustSlot &s : s_slots)
				if (ParticleSystem *sys = TheParticleSystemManager->findParticleSystem(s.sysID))
					sys->destroy();	// stops emitting, the puffs fade out on their own
		}
		s_slots.clear();
	}
}

void W3DDustTrails::reset()
{
	s_slots.clear();
	s_templateLooked = false;
	s_template = nullptr;
}

void W3DDustTrails::update(CameraClass *camera)
{
	const Bool want = camera != nullptr && TheGlobalData != nullptr && TheGlobalData->isModernDustTrails()
		&& TheGlobalData->m_useFX && TheGameClient != nullptr && TheParticleSystemManager != nullptr
		&& TheGameLogic != nullptr && TheGameLogic->isInGame() && !TheGlobalData->m_headless;
	if (!want)
	{
		if (!s_slots.empty())
			releaseAll();
		return;
	}
	loadTuning();
	if (!s_templateLooked)
	{
		s_templateLooked = true;
		s_template = TheParticleSystemManager->findTemplate("TechnicalDust");
		if (s_template == nullptr)
			s_template = TheParticleSystemManager->findTemplate("RocketBuggyDust");
		if (s_log > 0)
			fprintf(stderr, "GX_DUST template %s\n", s_template ? "found" : "missing");
	}
	if (s_template == nullptr)
		return;

	const UnsignedInt nowMs = WW3D::Get_Sync_Time();
	const UnsignedInt frame = ++s_frame;
	// GeneralsX @feature dhaap 11/12/2026 ModernVehicleDust: bigger budget (puffs linger), breeze drift for every emitter
	const Bool vd = vehicleDust();
	const UnsignedInt maxParticles = vd ? VD_MAX_PARTICLES : (UnsignedInt)MAX_PARTICLES;
	Real windX = 0.0f, windY = 0.0f;
	if (vd)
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
		windX = dirX * 0.16f * k * s_vdDrift;	// units / logic frame (~5 units/s at the stock breeze)
		windY = dirY * 0.16f * k * s_vdDrift;
	}
	const Vector3 camPos = camera->Get_Position();
	const Real maxDist2 = s_maxDist * s_maxDist;

	// 1. moving ground vehicles on loose ground, visible, near the camera
	static std::vector<DustCandidate> cands;
	cands.clear();
	static Int s_rejSlow = 0, s_rejGround = 0, s_rejCull = 0, s_vehicles = 0;	// GX_DUST_LOG diagnostics
	for (Drawable *d = TheGameClient->firstDrawable(); d != nullptr; d = d->getNextDrawable())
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
		const Real speed = sqrtf(vel->x * vel->x + vel->y * vel->y);
		++s_vehicles;
		if (speed < MIN_SPEED)
		{
			++s_rejSlow;
			continue;
		}
		const Coord3D *pos = d->getPosition();
		const Real dx = pos->x - camPos.X, dy = pos->y - camPos.Y, dz = pos->z - camPos.Z;
		const Real dist2 = dx * dx + dy * dy + dz * dz;
		if (dist2 > maxDist2)
			continue;
		const GeometryInfo &geom = obj->getGeometryInfo();
		const Real major = std::max(4.0f, geom.getMajorRadius());
		const Real minor = std::max(3.0f, geom.getMinorRadius());
		if (camera->Cull_Sphere(SphereClass(Vector3(pos->x, pos->y, pos->z), major * 4.0f + 30.0f)))
		{
			++s_rejCull;
			continue;
		}
		DustCandidate c;
		if (!sampleGround(pos->x, pos->y, c.amount, c.r, c.g, c.b))
		{
			++s_rejGround;
			continue;
		}
		c.draw = d; c.dist2 = dist2; c.speed = speed; c.major = major; c.minor = minor;
		cands.push_back(c);
	}
	std::sort(cands.begin(), cands.end(), [](const DustCandidate &a, const DustCandidate &b) { return a.dist2 < b.dist2; });
	if (cands.size() > (size_t)MAX_EMITTERS)
		cands.resize(MAX_EMITTERS);

	// 2. drop slots whose system is gone (drawable died -> system destroyed itself, map reset)
	for (size_t i = 0; i < s_slots.size();)
	{
		if (TheParticleSystemManager->findParticleSystem(s_slots[i].sysID) == nullptr)
		{
			s_slots[i] = s_slots.back();
			s_slots.pop_back();
		}
		else
			++i;
	}

	// 3. drive the wanted emitters nearest first, within the live particle budget
	// particles of emitters that are fading out (not wanted now) count first, then the wanted ones nearest first
	UnsignedInt live = 0, acc = 0;
	for (const DustSlot &s : s_slots)
	{
		ParticleSystem *sys = TheParticleSystemManager->findParticleSystem(s.sysID);
		if (sys == nullptr)
			continue;
		live += sys->getParticleCount();
		Bool wanted = false;
		for (const DustCandidate &c : cands)
			if (c.draw->getID() == s.drawID) { wanted = true; break; }
		if (!wanted)
			acc += sys->getParticleCount();
	}
	Int running = 0;
	for (const DustCandidate &c : cands)
	{
		DustSlot *slot = nullptr;
		for (DustSlot &s : s_slots)
			if (s.drawID == c.draw->getID()) { slot = &s; break; }
		ParticleSystem *sys = slot ? TheParticleSystemManager->findParticleSystem(slot->sysID) : nullptr;
		if (sys == nullptr)
		{
			if (acc >= maxParticles)
				continue;
			sys = TheParticleSystemManager->createParticleSystem(s_template, FALSE);
			if (sys == nullptr)
				continue;
			GraphicsMaster::markModernOnly((UnsignedInt)sys->getSystemID());	// GeneralsX @bugfix dhaap 28/12/2026 hidden while the classic view is on
			configureSystem(sys, c.major, c.minor);
			sys->attachToDrawable(c.draw);
			DustSlot ns;
			ns.drawID = c.draw->getID(); ns.sysID = sys->getSystemID(); ns.lastWantedMs = nowMs; ns.lastWantedFrame = frame;
			ns.r = c.r; ns.g = c.g; ns.b = c.b;
			s_slots.push_back(ns);
			slot = &s_slots.back();
		}
		slot->lastWantedMs = nowMs;
		slot->lastWantedFrame = frame;
		// colour follows the ground smoothly (tile borders)
		slot->r += (c.r - slot->r) * 0.1f; slot->g += (c.g - slot->g) * 0.1f; slot->b += (c.b - slot->b) * 0.1f;

		// rate: one burst every s_spacing units travelled (1..11 logic frames); size grows with speed and vehicle size
		const Real frames = std::min(11.0f, std::max(1.0f, s_spacing * (vd ? 0.6f : 1.0f) / c.speed));	// GeneralsX @feature dhaap 11/12/2026 ModernVehicleDust: denser emission
		sys->setBurstDelayMultiplier((frames - 1.0f) * 0.1f + 0.001f);
		const Real speedF = std::min(1.0f, c.speed / 1.6f);
		const Real sizeF = std::min(1.6f, std::max(0.6f, c.major / 12.0f));
		if (vd)
		{
			// GeneralsX @feature dhaap 11/12/2026 ModernVehicleDust: dust grows with speed much more than the stock trail (a
			// crawling tank barely dusts, a fast buggy throws a wide plume), and drifts with the breeze
			const Real sf = speedF * speedF;
			sys->setSizeMultiplier((0.45f + 0.75f * sf) * sizeF * (0.7f + 0.3f * c.amount) * s_sizeScale * s_vdSize);
			setLook(sys, *slot, c.amount * (0.35f + 0.65f * speedF));
			sys->m_driftVelocity.x = windX;
			sys->m_driftVelocity.y = windY;
		}
		else
		{
		sys->setSizeMultiplier((0.55f + 0.45f * speedF) * sizeF * (0.7f + 0.3f * c.amount) * s_sizeScale);
		setLook(sys, *slot, c.amount * (0.6f + 0.4f * speedF));
		}

		acc += sys->getParticleCount();
		if (acc < maxParticles)
		{
			sys->start();
			++running;
		}
		else
			sys->stop();	// over budget: the farther ones pause first
	}

	// 4. emitters not wanted this frame stop; idle ones are destroyed after a while (puffs fade out on their own)
	for (size_t i = 0; i < s_slots.size();)
	{
		DustSlot &s = s_slots[i];
		if (s.lastWantedFrame != frame)
		{
			ParticleSystem *sys = TheParticleSystemManager->findParticleSystem(s.sysID);
			if (sys)
				sys->stop();
			if (sys == nullptr || nowMs - s.lastWantedMs > KEEP_MS)
			{
				if (sys)
					sys->destroy();
				s = s_slots.back();
				s_slots.pop_back();
				continue;
			}
		}
		++i;
	}

	if (s_log > 0 && nowMs - s_lastLog > 2000)
	{
		s_lastLog = nowMs;
		fprintf(stderr, "GX_DUST candidates %d running %d slots %d live %u (since last: vehicle-frames %d slow %d culled %d ground %d)\n",
			(int)cands.size(), running, (int)s_slots.size(), live, s_vehicles, s_rejSlow, s_rejCull, s_rejGround);
		s_vehicles = s_rejSlow = s_rejCull = s_rejGround = 0;
	}
}

// GeneralsX @feature dhaap 12/12/2026 ModernDustRing ---------------------------------------------------------------------
// The ground surge of a big blast: a ring of low, terrain-coloured dust billows thrown outward along the ground from the
// blast point, slowing as it spreads, growing and thinning, then hanging and fading (real large detonations on loose soil
// raise this skirt; it hugs the ground instead of rising with the fireball). One burst per blast from a hollow cylinder
// (radial OUTWARD velocity), lit / soft like every alpha particle. Only blasts whose push reach is at least s_ringMin
// (carpet bombs 196, artillery / big bombs higher; every missile / tank shell is 129) get one; snow, water and green ground
// none. Tuning: GX_DUSTRING=minReach,count,speed,alpha,size,life.
namespace
{
	// tuned in review (8 rounds): many small low puffs, fast short surge; GX_DUSTRING=min,count,speed,alpha,size,life,debug
	Real s_ringMin = 180.0f, s_ringCount = 2.0f, s_ringSpeed = 0.6f, s_ringAlpha = 1.2f, s_ringSize = 0.6f, s_ringLife = 0.6f, s_ringDebug = 0.0f;
	Bool s_ringTuned = false;
	struct RecentRing { Real x, y; UnsignedInt frame; };
	RecentRing s_recentRings[16] = {};
	Int s_recentRingNext = 0;
}

// GeneralsX @feature dhaap 25/12/2026 ModernNuke: no ring from this blast (counts as one already started here)
void W3DDustTrails::claimRing(const Coord3D &pos)
{
	RecentRing &rr = s_recentRings[s_recentRingNext];
	s_recentRingNext = (s_recentRingNext + 1) % 16;
	rr.x = pos.x; rr.y = pos.y; rr.frame = TheGameClient ? TheGameClient->getFrame() : 0;
}

void W3DDustTrails::addBlastRing(const Coord3D &pos, Real reach)
{
	if (TheGlobalData == nullptr || !TheGlobalData->isModernDustRing() || !TheGlobalData->m_useFX || TheGlobalData->m_headless
		|| TheParticleSystemManager == nullptr || TheGameClient == nullptr || TheTerrainLogic == nullptr)
		return;
	if (!s_ringTuned)
	{
		s_ringTuned = true;
		if (const char *e = getenv("GX_DUSTRING"))
			sscanf(e, "%f,%f,%f,%f,%f,%f,%f", &s_ringMin, &s_ringCount, &s_ringSpeed, &s_ringAlpha, &s_ringSize, &s_ringLife, &s_ringDebug);
	}
	if (reach < s_ringMin)
		return;
	// one ring per blast: the shockwave FX and the light pulse of one explosion land on the same spot within a few frames
	const UnsignedInt frame = TheGameClient->getFrame();
	// GeneralsX @bugfix dhaap 12/12/2026 (user report: rings kept firing at the same craters) repeated hits on one spot (a barrage,
	// units shelling a building) start a new ring only once the last ring there has mostly faded (~3 s, within half its reach)
	const Real nearSq = 0.25f * reach * reach;
	for (const RecentRing &r : s_recentRings)
	{
		const Real d2 = (r.x - pos.x) * (r.x - pos.x) + (r.y - pos.y) * (r.y - pos.y);
		if ((frame - r.frame <= 4 && d2 < 900.0f) || (frame - r.frame <= 90 && d2 < nearSq))
			return;
	}
	const Real ground = TheTerrainLogic->getGroundHeight(pos.x, pos.y);
	if (pos.z - ground > 0.35f * reach)	// air burst: the blast does not reach the ground hard enough
		return;
	Real amount, r, g, b;
	if (!sampleGround(pos.x, pos.y, amount, r, g, b))
		return;
	if (s_ringDebug > 0.0f) { r = 1.0f; g = 0.0f; b = 0.0f; amount = 1.0f; }	// dev: find the ring in shots
	if (!s_templateLooked || s_template == nullptr)
	{
		s_template = TheParticleSystemManager->findTemplate("TechnicalDust");
		if (s_template == nullptr)
			s_template = TheParticleSystemManager->findTemplate("RocketBuggyDust");
		s_templateLooked = s_template != nullptr;
	}
	if (s_template == nullptr)
		return;
	ParticleSystem *sys = TheParticleSystemManager->createParticleSystem(s_template, FALSE);
	if (sys == nullptr)
		return;
	GraphicsMaster::markModernOnly((UnsignedInt)sys->getSystemID());	// GeneralsX @bugfix dhaap 28/12/2026 hidden while the classic view is on
	RecentRing &rr = s_recentRings[s_recentRingNext];
	s_recentRingNext = (s_recentRingNext + 1) % 16;
	rr.x = pos.x; rr.y = pos.y; rr.frame = frame;

	const Real scale = std::min(2.0f, reach / 200.0f);	// 1 at a carpet bomb
	configureSystem(sys, 1.0f, 1.0f);	// the common dust setup, then the ring specifics
	sys->m_particleTypeName = VD_SPRITE;
	sys->setBlastReactive(FALSE);	// the blast front would lift its own base surge off the ground
	const Real life = s_ringLife * (0.8f + 0.2f * scale);
	sys->m_lifetime.setRange(120.0f * life, 190.0f * life);
	sys->m_startSize.setRange(10.0f * scale * s_ringSize, 16.0f * scale * s_ringSize);
	sys->m_sizeRate.setRange(0.7f * scale * s_ringSize, 1.1f * scale * s_ringSize);
	sys->m_sizeRateDamping.setRange(0.975f, 0.985f);
	sys->m_velDamping.setRange(0.925f, 0.945f);	// travel ~ speed / (1 - damping) ~ 14-18 x the start speed
	sys->m_driftVelocity.x = 0.0f; sys->m_driftVelocity.y = 0.0f; sys->m_driftVelocity.z = 0.015f;
	sys->m_gravity = 0.0f;
	sys->m_emissionVolumeType = ParticleSystemInfo::CYLINDER;
	sys->m_emissionVolume.cylinder.radius = 0.10f * reach;
	sys->m_emissionVolume.cylinder.length = 0.0f;
	sys->m_isEmissionVolumeHollow = false;	// a filled sheet, denser near the centre (hollow read as a smoke donut)
	sys->m_emissionVelocityType = ParticleSystemInfo::OUTWARD;
	// the ring front ends at ~0.7-0.9 of the push reach
	const Real v = 0.05f * reach * s_ringSpeed;
	sys->m_emissionVelocity.outward.speed.setRange(0.6f * v, 1.0f * v);
	sys->m_emissionVelocity.outward.otherSpeed.setRange(0.04f, 0.2f);
	const Real count = std::min(200.0f, 90.0f * scale * s_ringCount);
	sys->m_burstCount.setRange(count, count);
	sys->m_burstDelay.setRange(1000.0f, 1000.0f);
	sys->m_initialDelay.setRange(0.0f, 0.0f);
	// GeneralsX @bugfix dhaap 28/12/2026 (user report: smoke rings out of nowhere in the classic view) the dust template is endless, so with
	// setSystemLifetime(2) every ring burst again each 1001 frames (33 s) for the rest of the match, in both views
	sys->endAfter(2);
	const Real a = std::min(1.0f, amount) * s_ringAlpha;
	for (Int k = 0; k < MAX_KEYFRAMES; ++k)
	{
		sys->m_alphaKey[k].var.setRange(0.0f, 0.0f);
		sys->m_alphaKey[k].frame = 0;
	}
	sys->m_alphaKey[0].frame = 0;
	sys->m_alphaKey[1].var.setRange(0.55f * a, 0.65f * a); sys->m_alphaKey[1].frame = 5;
	sys->m_alphaKey[2].var.setRange(0.30f * a, 0.38f * a); sys->m_alphaKey[2].frame = (UnsignedInt)(50.0f * life);
	sys->m_alphaKey[3].var.setRange(0.08f * a, 0.12f * a); sys->m_alphaKey[3].frame = (UnsignedInt)(120.0f * life);
	sys->m_alphaKey[4].frame = (UnsignedInt)(190.0f * life);
	// a dense dust cloud shades itself: start darker than the lit ground, then pale as it thins
	sys->m_colorKey[0].color.red = r * 0.92f; sys->m_colorKey[0].color.green = g * 0.92f; sys->m_colorKey[0].color.blue = b * 0.92f;
	sys->m_colorKey[0].frame = 0;
	sys->m_colorKey[1].color.red = std::min(1.0f, r * 1.05f + 0.03f);
	sys->m_colorKey[1].color.green = std::min(1.0f, g * 1.05f + 0.03f);
	sys->m_colorKey[1].color.blue = std::min(1.0f, b * 1.05f + 0.03f);
	sys->m_colorKey[1].frame = (UnsignedInt)(100.0f * life);
	Coord3D p = pos;
	p.z = ground + 1.0f;
	sys->setPosition(&p);
	sys->start();
	if (s_log > 0 || getenv("GX_DUSTRING_LOG"))
		fprintf(stderr, "[DUST_RING] at (%.0f, %.0f) reach %.0f count %.0f speed %.1f colour %.2f %.2f %.2f amount %.2f\n", pos.x, pos.y, reach, count, v, r, g, b, amount);
}

// GeneralsX @feature dhaap 17/12/2026 ModernProjectiles: bullet impact dust uses the vehicle dust colour lookup
Bool W3DDustTrails::groundDust(Real x, Real y, Real &amount, Real &r, Real &g, Real &b)
{
	return sampleGround(x, y, amount, r, g, b);
}
