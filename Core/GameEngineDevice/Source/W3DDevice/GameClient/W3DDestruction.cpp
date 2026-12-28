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


// FILE: W3DDestruction.cpp ///////////////////////////////////////////////////
// GeneralsX @feature dhaap 11/12/2026 ModernDestruction, see W3DDestruction.h.

#include "W3DDevice/GameClient/W3DDestruction.h"
#include "Common/GraphicsMaster.h"	// GeneralsX @feature dhaap 24/12/2026 GraphicsMaster: classic / modern view
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <vector>
#include <algorithm>
#include <unordered_set>
#include "Common/GameType.h"
#include "Common/GlobalData.h"
#include "Common/Geometry.h"
#include "Common/KindOf.h"
#include "GameClient/Drawable.h"
#include "GameClient/GameClient.h"
#include "GameClient/ParticleSys.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Object.h"
#include "GameLogic/ScriptEngine.h"
#include "GameLogic/PartitionManager.h"	// GeneralsX @bugfix dhaap 24/12/2026 inSight
#include "Common/GameUtility.h"
#include "GameLogic/TerrainLogic.h"
#include "Common/ThingFactory.h"
#include "Common/ThingTemplate.h"
#include "W3DDevice/GameClient/Module/W3DModelDraw.h"

namespace
{
	struct Site
	{
		Coord3D pos;
		Real radius;
		UnsignedInt startFrame;		///< logic frame of the collapse start
		UnsignedInt columnFrames;	///< smoke column life in logic frames
		ParticleSystemID dustID;
		ParticleSystemID smokeID;
		Bool columnDone;
		// GeneralsX @feature dhaap 12/12/2026 ModernDestruction stage 2: staged lean while the building sinks, rubble after
		DrawableID drawID;		///< the collapsing building (player structures only; INVALID when done / civilian)
		Real height;			///< template height above the position (the sink ends at -height)
		Real dirX, dirY;		///< local lean direction
		Real seed;				///< 0..1 per site
		Real logicTX, logicTY, logicTZ;	///< last instance translation written by StructureCollapseUpdate
		Real setTX, setTY, setTZ;		///< the translation this module wrote last
		Bool haveSet;
		Bool rubbleDone;
		Bool wantRubble;		///< player buildings (civilian ones switch to their own rubble model)
		DrawableID markID;		///< first rubble drawable of the site: any structure with a higher ID was placed after the collapse
	};
	struct Gone { Coord3D pos; Real radius; DrawableID id; };
	std::vector<Gone> s_gone;	///< structures that died and were removed (GameClient::s_structureGoneHook)

	void onStructureGone(const Drawable *d)
	{
		const Object *obj = d->getObject();
		Gone g;
		g.pos = *d->getPosition();
		g.radius = obj ? obj->getGeometryInfo().getBoundingCircleRadius() : 0.0f;
		g.id = d->getID();
		if (s_gone.size() < 64)
			s_gone.push_back(g);
	}
	// GeneralsX @feature dhaap 12/12/2026 rubble pieces keep their spot so a building placed over them can clear them
	struct RubblePiece { DrawableID id; Real x, y; };
	std::vector<RubblePiece> s_rubble;	///< client-only rubble drawables (not saved), oldest first
	const ThingTemplate *s_rubbleTemplates[4] = { nullptr, nullptr, nullptr, nullptr };
	Real s_lean = 1.0f, s_rubbleScale = 1.0f;

	std::vector<Site> s_sites;
	std::unordered_set<DrawableID> s_seen;
	Bool s_primed = false;			///< first scan of a map: ruins already there are only remembered
	UnsignedInt s_scanFrame = 0;
	const ParticleSystemTemplate *s_dustTemplate = nullptr;
	const ParticleSystemTemplate *s_smokeTemplate = nullptr;
	Bool s_looked = false;
	Bool s_envRead = false;
	Real s_dustSize = 1.0f, s_dustAlpha = 1.0f, s_colLife = 1.0f, s_colSize = 1.0f, s_colAlpha = 1.0f;
	Int s_log = 0;

	const Real MIN_RADIUS = 12.0f;	///< fences, walls and small props are skipped
	const UnsignedInt DUST_FRAMES = 45;	///< the collapse surge emits for ~1.5 s

	void readEnv()
	{
		if (s_envRead)
			return;
		s_envRead = true;
		if (const char *e = getenv("GX_DESTRUCTION"))
			sscanf(e, "%f,%f,%f,%f,%f,%f,%f", &s_dustSize, &s_dustAlpha, &s_colLife, &s_colSize, &s_colAlpha, &s_lean, &s_rubbleScale);
		const char *l = getenv("GX_DESTRUCTION_LOG");
		s_log = l ? atoi(l) : 0;
	}

	void breeze(Real &x, Real &y, Real &k)
	{
		x = 0.6f; y = 0.8f; k = 1.0f;
		if (TheScriptEngine == nullptr)
			return;
		const BreezeInfo &info = TheScriptEngine->getBreezeInfo();
		const Real len = sqrtf(info.m_directionVec.x * info.m_directionVec.x + info.m_directionVec.y * info.m_directionVec.y);
		if (len > 0.001f) { x = info.m_directionVec.x / len; y = info.m_directionVec.y / len; }
		const Real def = 0.07f * PI / 4.0f;
		k = std::min(1.8f, std::max(0.5f, sqrtf(std::max(0.0f, info.m_intensity / def))));
	}

	// GeneralsX @bugfix dhaap 24/12/2026 a collapse under the fog of war showed its dust, smoke and rubble (bright, and it gave
	// the loss away while the ghost of the building still stood there): they wait until the player sees the place
	Bool inSight(const Coord3D &pos)
	{
		return ThePartitionManager == nullptr
			|| ThePartitionManager->getShroudStatusForPlayer(rts::getObservedOrLocalPlayerIndex_Safe(), &pos) == CELLSHROUD_CLEAR;
	}

	/// a living structure stands on the site (built there while nobody was looking)
	Bool builtOver(const Site &s)
	{
		for (Drawable *b = TheGameClient->firstDrawable(); b != nullptr; b = b->getNextDrawable())
		{
			const Object *obj = b->isKindOf(KINDOF_STRUCTURE) && !b->isKindOf(KINDOF_REBUILD_HOLE) ? b->getObject() : nullptr;
			if (obj == nullptr || obj->isEffectivelyDead())
				continue;
			const Real dx = s.pos.x - b->getPosition()->x, dy = s.pos.y - b->getPosition()->y;
			const Real reach = obj->getGeometryInfo().getBoundingCircleRadius() + 0.5f * s.radius;
			if (dx * dx + dy * dy < reach * reach)
				return TRUE;
		}
		return FALSE;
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

	/// low dust billowing outward from the footprint along the ground (one surge, ~1.5 s of bursts)
	ParticleSystem *makeDust(const Site &s)
	{
		if (s_dustTemplate == nullptr)
			return nullptr;
		ParticleSystem *sys = TheParticleSystemManager->createParticleSystem(s_dustTemplate, FALSE);
		if (sys == nullptr)
			return nullptr;
		GraphicsMaster::markModernOnly((UnsignedInt)sys->getSystemID());
		const Real r = s.radius;
		const Real k = std::min(2.4f, std::max(0.9f, r / 35.0f));
		Real wx, wy, wk;
		breeze(wx, wy, wk);
		sys->m_particleTypeName = "EXCloud01.tga";
		sys->m_lifetime.setRange(150.0f, 240.0f);
		sys->m_startSize.setRange(8.0f * k * s_dustSize, 22.0f * k * s_dustSize);	// irregular billows
		sys->m_startSizeRate.setRange(0.0f, 0.0f);
		sys->m_sizeRate.setRange(0.5f * k * s_dustSize, 0.9f * k * s_dustSize);
		sys->m_sizeRateDamping.setRange(0.975f, 0.985f);
		sys->m_angleZ.setRange(0.0f, 6.28f);
		sys->m_angularRateZ.setRange(-0.006f, 0.006f);
		sys->m_angularDamping.setRange(0.99f, 0.99f);
		sys->m_velDamping.setRange(0.935f, 0.95f);
		sys->m_gravity = 0.0f;
		sys->m_driftVelocity.x = wx * 0.12f * wk; sys->m_driftVelocity.y = wy * 0.12f * wk; sys->m_driftVelocity.z = 0.06f;
		sys->m_colorScale.setRange(0.0f, 0.0f);
		sys->m_burstDelay.setRange(3.0f, 3.0f);
		const Real count = std::min(50.0f, std::max(14.0f, r * 0.7f));
		sys->m_burstCount.setRange(count * 0.7f, count);
		sys->m_emissionVelocityType = ParticleSystemInfo::OUTWARD;
		sys->m_emissionVelocity.outward.speed.setRange(2.2f * k, 4.6f * k);	// ~ twice the footprint before they stall
		sys->m_emissionVelocity.outward.otherSpeed.setRange(0.1f, 0.45f);	// some lift off the ground
		sys->m_emissionVolumeType = ParticleSystemInfo::CYLINDER;
		sys->m_emissionVolume.cylinder.radius = 0.55f * r;
		sys->m_emissionVolume.cylinder.length = 2.0f;
		sys->m_isEmissionVolumeHollow = false;
		sys->m_isEmitAboveGroundOnly = false;
		sys->m_windMotion = ParticleSystemInfo::WIND_MOTION_NOT_USED;
		clearKeys(sys);
		const Real a = 0.95f * s_dustAlpha;
		sys->m_alphaKey[0].var.setRange(0.0f, 0.0f); sys->m_alphaKey[0].frame = 0;
		sys->m_alphaKey[1].var.setRange(0.8f * a, a); sys->m_alphaKey[1].frame = 8;
		sys->m_alphaKey[2].var.setRange(0.45f * a, 0.6f * a); sys->m_alphaKey[2].frame = 70;
		sys->m_alphaKey[3].var.setRange(0.0f, 0.0f); sys->m_alphaKey[3].frame = 240;
		// concrete / plaster dust over the ground colour: warm grey, lighter as it settles
		sys->m_colorKey[0].color.red = 0.63f; sys->m_colorKey[0].color.green = 0.59f; sys->m_colorKey[0].color.blue = 0.53f;
		sys->m_colorKey[0].frame = 0;
		sys->m_colorKey[1].color.red = 0.71f; sys->m_colorKey[1].color.green = 0.68f; sys->m_colorKey[1].color.blue = 0.62f;
		sys->m_colorKey[1].frame = 120;
		sys->setSaveable(FALSE);
		Coord3D p = s.pos;
		p.z += 1.5f;
		sys->setPosition(&p);
		sys->start();	// the dust template is endless (SystemLifetime 0): update() stops it after DUST_FRAMES
		return sys;
	}

	/// dark soot rising from the ruins, leaning with the breeze
	ParticleSystem *makeSmoke(const Site &s)
	{
		if (s_smokeTemplate == nullptr)
			return nullptr;
		ParticleSystem *sys = TheParticleSystemManager->createParticleSystem(s_smokeTemplate, FALSE);
		if (sys == nullptr)
			return nullptr;
		GraphicsMaster::markModernOnly((UnsignedInt)sys->getSystemID());
		const Real k = std::min(2.0f, std::max(1.0f, s.radius / 35.0f)) * s_colSize;
		Real wx, wy, wk;
		breeze(wx, wy, wk);
		sys->m_lifetime.setRange(260.0f, 340.0f);
		sys->m_startSize.setRange(6.0f * k, 10.0f * k);
		sys->m_startSizeRate.setRange(0.0f, 0.0f);
		sys->m_sizeRate.setRange(1.0f * k, 1.6f * k);
		sys->m_sizeRateDamping.setRange(0.93f, 0.95f);	// puffs ~15-30 k wide, not a ground-hugging disc
		sys->m_velDamping.setRange(0.996f, 0.998f);	// keep rising (0.985 stalled the rise at ~40 units)
		sys->m_gravity = 0.0f;
		// the column leans downwind: a steady drift (~6-11 units/s at the stock breeze) on top of the rise
		sys->m_driftVelocity.x = wx * 0.4f * wk; sys->m_driftVelocity.y = wy * 0.4f * wk; sys->m_driftVelocity.z = 0.22f;
		sys->m_burstDelay.setRange(1.0f, 2.0f);
		sys->m_burstCount.setRange(1.0f, 1.0f);
		sys->m_emissionVolumeType = ParticleSystemInfo::CYLINDER;
		sys->m_emissionVolume.cylinder.radius = 0.2f * s.radius;
		sys->m_emissionVolume.cylinder.length = 0.0f;
		sys->m_isEmissionVolumeHollow = false;
		clearKeys(sys);
		const Real a = 0.34f * s_colAlpha;	// GeneralsX @bugfix dhaap 12/12/2026 was 0.46 (user: too distracting)
		sys->m_alphaKey[0].var.setRange(0.0f, 0.0f); sys->m_alphaKey[0].frame = 0;
		sys->m_alphaKey[1].var.setRange(0.75f * a, a); sys->m_alphaKey[1].frame = 12;
		sys->m_alphaKey[2].var.setRange(0.25f * a, 0.4f * a); sys->m_alphaKey[2].frame = 200;	// fades with height
		sys->m_alphaKey[3].var.setRange(0.0f, 0.0f); sys->m_alphaKey[3].frame = 340;
		// near-black soot at the base, greying as it thins out higher up
		sys->m_colorKey[0].color.red = 0.2f; sys->m_colorKey[0].color.green = 0.19f; sys->m_colorKey[0].color.blue = 0.18f;	// charcoal, not oil-black
		sys->m_colorKey[0].frame = 0;
		sys->m_colorKey[1].color.red = 0.31f; sys->m_colorKey[1].color.green = 0.3f; sys->m_colorKey[1].color.blue = 0.29f;
		sys->m_colorKey[1].frame = 90;
		sys->m_colorKey[2].color.red = 0.44f; sys->m_colorKey[2].color.green = 0.43f; sys->m_colorKey[2].color.blue = 0.42f;
		sys->m_colorKey[2].frame = 260;
		sys->setSaveable(FALSE);
		Coord3D p = s.pos;
		p.z += 4.0f;
		sys->setPosition(&p);
		sys->setSystemLifetime(s.columnFrames + 60);	// the template runs 500 frames; update() stops it earlier / thins it
		sys->start();
		return sys;
	}

	void stopSystem(ParticleSystemID &id)
	{
		if (id == INVALID_PARTICLE_SYSTEM_ID)
			return;
		if (ParticleSystem *sys = TheParticleSystemManager ? TheParticleSystemManager->findParticleSystem(id) : nullptr)
			sys->destroy();	// stops emitting; the manager removes it once its particles faded (stop() left the endless dust systems behind)
		id = INVALID_PARTICLE_SYSTEM_ID;
	}

	Real hash01(UnsignedInt x)
	{
		x ^= x >> 16; x *= 0x7feb352dU; x ^= x >> 15; x *= 0x846ca68bU; x ^= x >> 16;
		return (Real)(x & 0xffffff) / (Real)0x1000000;
	}

	Real smooth01(Real a, Real b, Real x)
	{
		const Real t = std::min(1.0f, std::max(0.0f, (x - a) / (b - a)));
		return t * t * (3.0f - 2.0f * t);
	}

	void destroyRubble()
	{
		if (TheGameClient != nullptr)
			for (const RubblePiece &r : s_rubble)
				if (Drawable *d = TheGameClient->findDrawableByID(r.id))
					TheGameClient->destroyDrawable(d);
		s_rubble.clear();
	}

	/// staged collapse: instead of a straight sink the building gives way in two breaks, leaning about its base edge
	/// (4 deg once ~10 % has sunk, 12 deg past ~45 %). Instance transform only (client); the logic keeps writing the sink
	/// translation and keeps our rotation (StructureCollapseUpdate copies the matrix and sets the translation).
	void applyLean(Site &s, Drawable *d)
	{
		Matrix3D m = *d->getInstanceMatrix();
		const Vector3 t = m.Get_Translation();
		if (!(s.haveSet && fabs(t.X - s.setTX) < 1.0e-4f && fabs(t.Y - s.setTY) < 1.0e-4f && fabs(t.Z - s.setTZ) < 1.0e-4f))
		{
			s.logicTX = t.X; s.logicTY = t.Y; s.logicTZ = t.Z;	// a new logic frame wrote the sink
		}
		const Real p = std::min(1.0f, std::max(0.0f, -s.logicTZ / std::max(1.0f, s.height)));
		const Real deg = s_lean * (4.0f * smooth01(0.06f, 0.16f, p) + 8.0f * smooth01(0.40f, 0.55f, p)) * (0.8f + 0.4f * s.seed);
		const Real a = deg * PI / 180.0f;
		// rotation about the horizontal axis perpendicular to the lean direction, pivot on the base edge
		const Vector3 axis(-s.dirY, s.dirX, 0.0f);
		Matrix3D rot(axis, a);
		const Vector3 e(s.dirX * 0.8f * s.radius, s.dirY * 0.8f * s.radius, 0.0f);
		Vector3 re;
		Matrix3D::Rotate_Vector(rot, e, &re);
		Matrix3D out = rot;
		out.Set_Translation(Vector3(s.logicTX + e.X - re.X, s.logicTY + e.Y - re.Y, s.logicTZ + e.Z - re.Z));
		d->setInstanceMatrix(&out);
		const Vector3 nt = out.Get_Translation();
		s.setTX = nt.X; s.setTY = nt.Y; s.setTZ = nt.Z;
		s.haveSet = TRUE;
		if (s_log > 1)
			fprintf(stderr, "[DESTRUCTION] lean %u sunk %.2f angle %.1f\n", (unsigned)s.drawID, p, deg);
	}

	/// persistent rubble where a player building died: a scorch decal and a few low rubble heaps (client drawables, not saved)
	void placeRubble(Site &s)
	{
		if (TheThingFactory == nullptr || TheGameClient == nullptr || TheTerrainLogic == nullptr)
			return;
		static const char *const names[4] = { "BurntRubble01", "MoundRubble", "RubbleMound", "BurntRubble02" };
		for (Int i = 0; i < 4; ++i)
			if (s_rubbleTemplates[i] == nullptr)
				s_rubbleTemplates[i] = TheThingFactory->findTemplate(names[i]);
		GraphicsMaster::StockScorchRadius modernOnly(0.0f);	// GeneralsX @bugfix dhaap 28/12/2026 the original game leaves no mark here
		TheGameClient->addScorch(&s.pos, s.radius * 1.4f, (Scorches)(SCORCH_1 + (Int)(s.seed * 3.99f)));
		const Int count = std::min(10, std::max(4, (Int)(s.radius / 9.0f)));	// many smaller heaps read as broken material, few big ones as props
		const UnsignedInt base = (UnsignedInt)(s.seed * 1.0e6f);
		for (Int i = 0; i < count; ++i)
		{
			const ThingTemplate *tt = s_rubbleTemplates[(i + base) % 3];	// burnt debris + two low mounds (BurntRubble02 read as crates)
			if (tt == nullptr)
				tt = s_rubbleTemplates[0];
			if (tt == nullptr)
				return;
			Drawable *d = TheThingFactory->newDrawable(tt, DRAWABLE_STATUS_NO_SAVE);
			if (d == nullptr)
				continue;
			const Real ang = 2.0f * PI * ((Real)i / (Real)count + 0.3f * hash01(base + 17 * i));
			const Real rr = (i == 0 ? 0.05f : 0.1f + 0.75f * sqrtf(hash01(base + 31 * i))) * s.radius;	// over the whole footprint
			Coord3D p;
			p.x = s.pos.x + cosf(ang) * rr;
			p.y = s.pos.y + sinf(ang) * rr;
			p.z = TheTerrainLogic->getGroundHeight(p.x, p.y) - 1.5f;	// partly buried
			d->setPosition(&p);
			d->setOrientation(2.0f * PI * hash01(base + 53 * i));
			d->setInstanceScale(s_rubbleScale * std::min(1.8f, std::max(0.6f, s.radius / 45.0f)) * (0.6f + 0.5f * hash01(base + 71 * i)));
			RubblePiece rp; rp.id = d->getID(); rp.x = p.x; rp.y = p.y;
			s_rubble.push_back(rp);
			if (s.markID == INVALID_DRAWABLE_ID)
				s.markID = rp.id;
		}
		while ((Int)s_rubble.size() > W3DDestruction::MAX_RUBBLE)
		{
			if (Drawable *d = TheGameClient->findDrawableByID(s_rubble.front().id))
				TheGameClient->destroyDrawable(d);
			s_rubble.erase(s_rubble.begin());
		}
	}
}

bool W3DDestruction::isRubble(unsigned int drawableID)
{
	for (const RubblePiece &r : s_rubble)
		if ((unsigned int)r.id == drawableID)
			return true;
	return false;
}

void W3DDestruction::reset()
{
	for (Site &s : s_sites)
	{
		s.dustID = INVALID_PARTICLE_SYSTEM_ID;	// the particle manager resets its systems with the map
		s.smokeID = INVALID_PARTICLE_SYSTEM_ID;
	}
	s_sites.clear();
	s_seen.clear();
	s_rubble.clear();	// the game client destroys every drawable with the map
	s_gone.clear();
	s_primed = false;
	s_looked = false;
	s_dustTemplate = s_smokeTemplate = nullptr;
}

void W3DDestruction::update()
{
	// GeneralsX @feature dhaap 24/12/2026 GraphicsMaster: sites, columns and rubble live on under the classic view (hidden)
	if (TheGlobalData == nullptr || !GraphicsMaster::userModern(TheGlobalData->m_modernDestruction) || TheGameClient == nullptr || TheGameLogic == nullptr
		|| TheParticleSystemManager == nullptr)
	{
		if (!s_sites.empty())
		{
			for (Site &s : s_sites) { stopSystem(s.dustID); stopSystem(s.smokeID); }
			s_sites.clear();
		}
		destroyRubble();
		GameClient::s_structureGoneHook = nullptr;
		s_gone.clear();
		s_primed = false;	// switched on mid-match: ruins already there stay quiet
		s_seen.clear();
		return;
	}
	readEnv();
	GameClient::s_structureGoneHook = &onStructureGone;
	{
		// rubble heaps are client drawables: hidden while the classic view is up
		// (only our own hiding is undone: in the modern view alone nothing here runs)
		static Bool s_hidRubble = FALSE;
		const Bool classic = GraphicsMaster::isClassic();
		if (classic || s_hidRubble)
		for (const RubblePiece &r : s_rubble)
			if (Drawable *d = TheGameClient->findDrawableByID(r.id))
				d->setDrawableHidden(classic);
		s_hidRubble = classic;
	}
	if (!s_looked)
	{
		s_looked = true;
		s_dustTemplate = TheParticleSystemManager->findTemplate("TechnicalDust");
		if (s_dustTemplate == nullptr)
			s_dustTemplate = TheParticleSystemManager->findTemplate("RocketBuggyDust");
		s_smokeTemplate = TheParticleSystemManager->findTemplate("SootySmokeColumn");
		if (s_log)
			fprintf(stderr, "[DESTRUCTION] templates dust %d smoke %d\n", s_dustTemplate ? 1 : 0, s_smokeTemplate ? 1 : 0);
	}
	const UnsignedInt frame = TheGameLogic->getFrame();

	// 1. new dying / collapsing structures (once per logic frame: some die and vanish within a few frames)
	if (frame != s_scanFrame)
	{
		s_scanFrame = frame;
		for (Drawable *d = TheGameClient->firstDrawable(); d != nullptr; d = d->getNextDrawable())
		{
			if (!d->isKindOf(KINDOF_STRUCTURE))
				continue;
			const ModelConditionFlags &flags = d->getModelConditionFlags();
			const Object *dobj = d->getObject();
			// player structures are dead while they collapse (StructureCollapseUpdate); civilian buildings turn to RUBBLE
			if (!(dobj && dobj->isEffectivelyDead()) && !flags.test(MODELCONDITION_RUBBLE) && !flags.test(MODELCONDITION_POST_COLLAPSE))
				continue;
			if (!s_seen.insert(d->getID()).second)
				continue;
			if (s_log)
				fprintf(stderr, "[DESTRUCTION] candidate %u primed %d\n", (unsigned)d->getID(), s_primed ? 1 : 0);
			if (!s_primed)
				continue;	// already in ruins when the map started
			const Object *obj = d->getObject();
			const Real radius = obj ? obj->getGeometryInfo().getBoundingCircleRadius() : 0.0f;
			if (radius < MIN_RADIUS || d->isDrawableEffectivelyHidden())
			{
				if (s_log)
					fprintf(stderr, "[DESTRUCTION] skipped %u radius %.1f hidden %d\n", (unsigned)d->getID(), radius, d->isDrawableEffectivelyHidden() ? 1 : 0);
				continue;
			}
			if ((Int)s_sites.size() >= MAX_SITES)
			{
				stopSystem(s_sites.front().dustID);
				stopSystem(s_sites.front().smokeID);
				s_sites.erase(s_sites.begin());
			}
			Site s;
			s.pos = *d->getPosition();
			s.radius = std::min(radius, 120.0f);
			s.startFrame = frame;
			// 60-180 s by size
			const Real secs = std::min(75.0f, std::max(30.0f, s.radius * 1.0f)) * s_colLife;	// GeneralsX @bugfix dhaap 12/12/2026 was 60-180 s (user: too distracting)
			s.columnFrames = (UnsignedInt)(secs * LOGICFRAMES_PER_SECOND);
			s.dustID = INVALID_PARTICLE_SYSTEM_ID;
			s.smokeID = INVALID_PARTICLE_SYSTEM_ID;
			s.columnDone = FALSE;
			s.markID = INVALID_DRAWABLE_ID;
			// buildings with StructureCollapseUpdate (civilian) sink while dead (RUBBLE set), then switch to POST_COLLAPSE
			const Bool collapsing = dobj && dobj->isEffectivelyDead() && !flags.test(MODELCONDITION_POST_COLLAPSE);
			s.drawID = collapsing ? d->getID() : INVALID_DRAWABLE_ID;
			s.height = obj ? std::max(10.0f, obj->getTemplate()->getTemplateGeometryInfo().getMaxHeightAbovePosition()) : 40.0f;
			s.seed = hash01((UnsignedInt)d->getID() * 2654435761U + 7U);
			{
				const Real la = 2.0f * PI * hash01((UnsignedInt)d->getID() + 1234567U);
				s.dirX = cosf(la); s.dirY = sinf(la);
			}
			s.logicTX = s.logicTY = s.logicTZ = 0.0f;
			s.setTX = s.setTY = s.setTZ = 0.0f;
			s.haveSet = FALSE;
			s.rubbleDone = !collapsing;
			s.wantRubble = FALSE;
			if (s_log && collapsing)
			{
				Int bones = -1, subs = -1;
				for (DrawModule **dm = d->getDrawModules(); dm && *dm; ++dm)
					if (W3DModelDraw *md = dynamic_cast<W3DModelDraw *>(*dm))
						if (RenderObjClass *ro = md->getRenderObject()) { bones = ro->Get_Num_Bones(); subs = ro->Get_Num_Sub_Objects(); }
				fprintf(stderr, "[DESTRUCTION] collapse %u height %.0f bones %d subobjects %d\n", (unsigned)d->getID(), s.height, bones, subs);
			}
			if (ParticleSystem *dust = inSight(s.pos) ? makeDust(s) : nullptr)
				s.dustID = dust->getSystemID();
			s_sites.push_back(s);
			if (s_log)
				fprintf(stderr, "[DESTRUCTION] site at (%.0f, %.0f) radius %.0f column %.0f s\n", s.pos.x, s.pos.y, s.radius, secs);
		}
		s_primed = true;
		if (s_log > 1 && frame % 120 == 0)
		{
			Int n = 0;
			for (Drawable *d = TheGameClient->firstDrawable(); d != nullptr; d = d->getNextDrawable())
				n += d->isKindOf(KINDOF_STRUCTURE) ? 1 : 0;
			fprintf(stderr, "[DESTRUCTION] scan frame %u structures %d seen %d\n", frame, n, (int)s_seen.size());
		}
	}

	// 1a. structures removed right as they died (DestroyDie: most player buildings): dust, column and rubble
	for (const Gone &g : s_gone)
	{
		if (!s_primed || !s_seen.insert(g.id).second)
			continue;
		if (g.radius < MIN_RADIUS)
			continue;
		if ((Int)s_sites.size() >= MAX_SITES)
		{
			stopSystem(s_sites.front().dustID);
			stopSystem(s_sites.front().smokeID);
			s_sites.erase(s_sites.begin());
		}
		Site s;
		s.pos = g.pos;
		s.radius = std::min(g.radius, 120.0f);
		s.startFrame = frame;
		const Real secs = std::min(75.0f, std::max(30.0f, s.radius * 1.0f)) * s_colLife;	// GeneralsX @bugfix dhaap 12/12/2026 was 60-180 s (user: too distracting)
		s.columnFrames = (UnsignedInt)(secs * LOGICFRAMES_PER_SECOND);
		s.dustID = INVALID_PARTICLE_SYSTEM_ID;
		s.smokeID = INVALID_PARTICLE_SYSTEM_ID;
		s.columnDone = FALSE;
		s.markID = INVALID_DRAWABLE_ID;
		s.drawID = INVALID_DRAWABLE_ID;
		s.height = 40.0f;
		s.seed = hash01((UnsignedInt)g.id * 2654435761U + 7U);
		s.dirX = 1.0f; s.dirY = 0.0f;
		s.logicTX = s.logicTY = s.logicTZ = 0.0f;
		s.setTX = s.setTY = s.setTZ = 0.0f;
		s.haveSet = FALSE;
		s.rubbleDone = FALSE;
		s.wantRubble = TRUE;
		if (ParticleSystem *dust = inSight(s.pos) ? makeDust(s) : nullptr)
			s.dustID = dust->getSystemID();
		s_sites.push_back(s);
		if (s_log)
			fprintf(stderr, "[DESTRUCTION] removed structure %u at (%.0f, %.0f) radius %.0f: site + rubble\n", (unsigned)g.id, s.pos.x, s.pos.y, s.radius);
	}
	s_gone.clear();

	// 1b. staged lean while a player building sinks; rubble once it is down (collapse done or the drawable gone)
	for (Site &s : s_sites)
	{
		if (s.rubbleDone)
			continue;
		Drawable *d = s.drawID != INVALID_DRAWABLE_ID ? TheGameClient->findDrawableByID(s.drawID) : nullptr;
		// only StructureCollapseUpdate buildings (high-rises) sink; others switch straight to their rubble model: stop
		// watching them once nothing has sunk for 10 s
		if (d != nullptr && s.logicTZ > -0.01f && frame - s.startFrame > 300)
			d = nullptr;
		if (d != nullptr && !d->getModelConditionFlags().test(MODELCONDITION_POST_COLLAPSE))
		{
			applyLean(s, d);
			continue;
		}
		if (d == nullptr && s.wantRubble && frame - s.startFrame < 12)
			continue;	// appear under the dust surge, not on top of the fireball
		if (d == nullptr && s.wantRubble && !inSight(s.pos))
			continue;	// GeneralsX @bugfix dhaap 24/12/2026
		if (d != nullptr)
		{
			Matrix3D m(true);	// collapse done: drop the lean, keep the logic's translation
			m.Set_Translation(d->getInstanceMatrix()->Get_Translation());
			d->setInstanceMatrix(&m);
		}
		s.rubbleDone = TRUE;
		s.drawID = INVALID_DRAWABLE_ID;
		if (!s.wantRubble)
			continue;
		if (frame - s.startFrame > 30 && builtOver(s))	// placed late: the spot may be taken
		{
			s.columnDone = TRUE;
			continue;
		}
		placeRubble(s);
		if (s_log)
			fprintf(stderr, "[DESTRUCTION] rubble at (%.0f, %.0f) radius %.0f\n", s.pos.x, s.pos.y, s.radius);
	}

	// GeneralsX @feature dhaap 12/12/2026 building over a ruin clears it: a structure placed after the collapse
	// (drawable ID above the site's first rubble piece; GLA rebuild holes excluded) takes away the rubble heaps under its
	// footprint and stops the site's smoke column. Checked twice a second; the scorch decal stays (the base pad covers it).
	if (!s_rubble.empty() && (frame % 15) == 0)
	{
		DrawableID oldest = s_rubble.front().id;
		for (Drawable *b = TheGameClient->firstDrawable(); b != nullptr; b = b->getNextDrawable())
		{
			if (b->getID() <= oldest || !b->isKindOf(KINDOF_STRUCTURE) || b->isKindOf(KINDOF_REBUILD_HOLE))
				continue;
			const Object *obj = b->getObject();
			if (obj == nullptr || obj->isEffectivelyDead())
				continue;
			const Coord3D *bp = b->getPosition();
			const Real br = obj->getGeometryInfo().getBoundingCircleRadius();
			Int cleared = 0;
			for (size_t i = 0; i < s_rubble.size();)
			{
				const RubblePiece &r = s_rubble[i];
				const Real dx = r.x - bp->x, dy = r.y - bp->y;
				if (b->getID() > r.id && dx * dx + dy * dy < (br + 6.0f) * (br + 6.0f))
				{
					if (Drawable *d = TheGameClient->findDrawableByID(r.id))
						TheGameClient->destroyDrawable(d);
					s_rubble.erase(s_rubble.begin() + i);
					++cleared;
				}
				else
					++i;
			}
			for (Site &s : s_sites)
			{
				if (s.markID == INVALID_DRAWABLE_ID || b->getID() <= s.markID || s.columnDone)
					continue;
				const Real dx = s.pos.x - bp->x, dy = s.pos.y - bp->y;
				const Real reach = br + 0.5f * s.radius;
				if (dx * dx + dy * dy < reach * reach)
				{
					stopSystem(s.smokeID);
					s.columnDone = TRUE;
					++cleared;
				}
			}
			if (cleared && s_log)
				fprintf(stderr, "[DESTRUCTION] %s built over a ruin: cleared %d\n", b->getTemplate()->getName().str(), cleared);
			if (s_rubble.empty())
				break;
		}
	}

	// 2. dust surges end after DUST_FRAMES
	for (Site &s : s_sites)
		if (s.dustID != INVALID_PARTICLE_SYSTEM_ID && frame - s.startFrame >= DUST_FRAMES)
			stopSystem(s.dustID);

	// 3. smoke columns: the newest MAX_COLUMNS run; they start once the dust has burst, thin out in the last third
	Int running = 0;
	for (Int i = (Int)s_sites.size() - 1; i >= 0; --i)
	{
		Site &s = s_sites[i];
		if (s.columnDone)
			continue;
		const UnsignedInt age = frame - s.startFrame;
		if (age >= s.columnFrames || running >= MAX_COLUMNS)
		{
			stopSystem(s.smokeID);
			s.columnDone = TRUE;
			continue;
		}
		++running;
		if (age < 20)
			continue;
		ParticleSystem *sys = s.smokeID != INVALID_PARTICLE_SYSTEM_ID ? TheParticleSystemManager->findParticleSystem(s.smokeID) : nullptr;
		if (sys == nullptr)
		{
			if (!inSight(s.pos))
				continue;	// GeneralsX @bugfix dhaap 24/12/2026
			sys = makeSmoke(s);
			if (sys != nullptr && age > 25 && !sys->prewarm(age - 20, FALSE))	// first seen later: the column is already standing
				sys = nullptr;
			if (sys == nullptr)
			{
				s.columnDone = TRUE;
				continue;
			}
			s.smokeID = sys->getSystemID();
		}
		const Real u = (Real)age / (Real)s.columnFrames;
		// thick at first, thinner over the last two thirds (fewer, smaller puffs)
		const Real thin = u < 0.33f ? 0.0f : (u - 0.33f) / 0.67f;
		sys->setBurstDelayMultiplier(1.0f + 2.5f * thin);
		sys->setSizeMultiplier(1.0f - 0.35f * thin);
	}
	// forget finished sites (columns done, dust long gone)
	s_sites.erase(std::remove_if(s_sites.begin(), s_sites.end(), [frame](const Site &s)
		{ return s.columnDone && s.rubbleDone && frame - s.startFrame > s.columnFrames + 400; }), s_sites.end());
}
