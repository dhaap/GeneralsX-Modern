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

// FILE: W3DBuildingDamage.cpp ////////////////////////////////////////////////
// GeneralsX @feature dhaap 22/12/2026 ModernBuildingDamage, see W3DBuildingDamage.h.

#include "W3DDevice/GameClient/W3DBuildingDamage.h"
#include "Common/GraphicsMaster.h"	// GeneralsX @feature dhaap 24/12/2026 GraphicsMaster: classic / modern view
#include "W3DDevice/GameClient/W3DWallBreach.h"	// GeneralsX @feature dhaap 24/12/2026 ModernWallBreach
#include "W3DDevice/GameClient/W3DVoxelDestruction.h"	// GeneralsX @feature dhaap 27/12/2026 ModernVoxelDestruction
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <vector>
#include <unordered_map>
#include <algorithm>
#include "Common/GameType.h"
#include "Common/GameUtility.h"
#include "Common/GlobalData.h"
#include "Common/Geometry.h"
#include "Common/KindOf.h"
#include "Common/Player.h"
#include "Common/PlayerList.h"
#include "Common/RandomValue.h"
#include "Common/ThingTemplate.h"
#include "GameClient/Display.h"
#include "GameClient/Drawable.h"
#include "GameClient/GameClient.h"
#include "GameClient/ParticleSys.h"
#include "GameClient/View.h"
#include "GameLogic/Damage.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Object.h"
#include "GameLogic/ScriptEngine.h"
#include "GameLogic/TerrainLogic.h"
#include "GameLogic/Module/BodyModule.h"
#include "WW3D2/camera.h"
#include "WW3D2/rendobj.h"
#include "WW3D2/mesh.h"
#include "WW3D2/meshmdl.h"
#include "WW3D2/coltest.h"
#include <chrono>
#include "WWMath/castres.h"
#include "WW3D2/coltype.h"
#include "W3DDevice/GameClient/Module/W3DModelDraw.h"

int MeshLit_Two_Pass_Kind(MeshModelClass *model);	// dx8renderer.cpp

namespace
{
	/// a chunk in flight: integrated here the way Particle::update does it (vel += g, pos += vel, per logic frame), so the
	/// landing frame is known; at landing it bounces once, then lies still and fades
	struct Chunk
	{
		Real x, y, z, vx, vy, vz;
		Real size, angle, spin;
		UnsignedInt landFrame;
		Int stage;		///< 0 flying, 1 bounced
		Real r, g, b;
	};
	struct Trickle { Coord3D pos; Real nx, ny; Int framesLeft; Real scale; };
	/// a structure hit reported by the weapon code (GameClient::s_structureHitHook), handled on the next rendered frame
	struct PendingHit { ObjectID victim; Coord3D pos; Coord3D from; Bool haveFrom; Real damage; Int type; Real radius; Bool exact; };
	/// persistent impact holes of one structure, in its local space (so they move with it while it collapses)
	struct Marks
	{
		enum { MAX = 8 };
		Int n;
		Vector3 pos[MAX];	///< local centre
		Vector3 nrm[MAX];	///< local outward normal
		Real rad[MAX];
		Real scorch[MAX];
		float world[MAX * 8];	///< handed to the render objects (RenderObjClass::Set_Holes)
		UnsignedInt lastHit;
		// ModernWallBreach: is the hole cut through the wall, and the room behind it
		Bool cut[MAX];
		Real cutRad[MAX];	///< radius the cut was made for (a grown hole is looked at again)
		Vector3 cutPos[MAX];
		W3DWallBreach::Room room[MAX];
		// bullet marks have their own pool (the oldest is replaced), so a machine gun neither fills nor inflates the holes
		enum { MAX_CHIPS = 24 };
		Int chips, nextChip;
		Vector3 chipPos[MAX_CHIPS];
		Real chipRad[MAX_CHIPS];
		float chipWorld[MAX_CHIPS * 4];
		// 24/12/2026 the model changes with the damage state (and day / night): its walls are not where the old ones were, so the
		// marks are put on the new model again. Where the shot struck stays known, so a mark finds its wall again on the way back.
		Bool moving;			///< marks are being put on the new model, a few per frame (replaceMarks)
		Int nextHole, nextChipMove, lost, openings;
		double spent;			///< ms (log)
		UnsignedInt model;		///< models the marks were placed on (0 = none yet)
		Vector3 home[MAX], homeN[MAX], chipHome[MAX_CHIPS], chipHomeN[MAX_CHIPS];
		Real homeRad[MAX];
		Bool gone[MAX], chipGone[MAX_CHIPS];	///< the current model has no wall there
		Bool homeCut[MAX];		///< it was cut through the wall: stays an opening on the next models when any spot near it allows
		// repair: health when the last mark was made (or the lowest since), and the marks there were
		Real lowHealth;
		Int lowHoles, lowChips;
	};
	std::vector<PendingHit> s_pending;
	std::unordered_map<ObjectID, Marks> s_marks;	///< node-based: world[] keeps its address while the render objects point at it
	ParticleSystemID s_baseSys = INVALID_PARTICLE_SYSTEM_ID;
	std::vector<Chunk> s_chunks;
	std::vector<Trickle> s_trickles;
	ParticleSystemID s_chunkSys = INVALID_PARTICLE_SYSTEM_ID;
	ParticleSystemID s_restSys = INVALID_PARTICLE_SYSTEM_ID;
	ParticleSystemID s_dustSys = INVALID_PARTICLE_SYSTEM_ID;
	ParticleSystemID s_gritSys = INVALID_PARTICLE_SYSTEM_ID;
	ParticleSystemID s_kickSys = INVALID_PARTICLE_SYSTEM_ID;
	const ParticleSystemTemplate *s_template = nullptr;
	Bool s_looked = false;
	Bool s_envRead = false;
	Real s_chunkScale = 1.0f, s_dustScale = 1.0f, s_threshold = 1.0f;
	Int s_log = 0;
	UnsignedInt s_lastFrame = 0;
	Coord3D s_eye = { 0.0f, 0.0f, 0.0f };	///< camera position this frame
	Int s_hits = 0;

	const Real GRAVITY = -0.075f;		///< world units per logic frame^2
	const Real MIN_RADIUS = 10.0f;		///< walls, fences and small props are skipped
	const Real MAX_CAMERA_DIST = 900.0f;
	const char *const CHUNK_SPRITE = "GXChunkFB.tga";	// 16 concrete pieces, one per particle (make_debris.py)
	const char *const DUST_BOOK = "GXSmokeFB.tga";
	const char *const SOFT_SPRITE = "EXCloud01.tga";

	void readEnv()
	{
		if (s_envRead)
			return;
		s_envRead = true;
		if (const char *e = getenv("GX_BLDGDMG"))
			sscanf(e, "%f,%f,%f", &s_chunkScale, &s_dustScale, &s_threshold);
		const char *l = getenv("GX_BLDGDMG_LOG");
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

	ParticleSystem *findSys(ParticleSystemID id)
	{
		return id != INVALID_PARTICLE_SYSTEM_ID ? TheParticleSystemManager->findParticleSystem(id) : nullptr;
	}

	void dropSys(ParticleSystemID &id)
	{
		if (ParticleSystem *sys = findSys(id))
			sys->destroy();
		id = INVALID_PARTICLE_SYSTEM_ID;
	}

	void baseSetup(ParticleSystem *sys)
	{
		sys->m_particleType = ParticleSystemInfo::PARTICLE;
		sys->m_startSizeRate.setRange(0.0f, 0.0f);
		sys->m_sizeRate.setRange(0.0f, 0.0f);
		sys->m_sizeRateDamping.setRange(1.0f, 1.0f);
		sys->m_angleZ.setRange(0.0f, 6.28f);
		sys->m_angularRateZ.setRange(0.0f, 0.0f);
		sys->m_angularDamping.setRange(1.0f, 1.0f);
		sys->m_velDamping.setRange(1.0f, 1.0f);
		sys->m_gravity = 0.0f;
		sys->m_colorScale.setRange(0.0f, 0.0f);
		sys->m_burstDelay.setRange(1000.0f, 1000.0f);
		sys->m_burstCount.setRange(0.0f, 0.0f);
		sys->m_initialDelay.setRange(0.0f, 0.0f);
		sys->m_emissionVolumeType = ParticleSystemInfo::POINT;
		sys->m_isEmissionVolumeHollow = false;
		sys->m_isEmitAboveGroundOnly = false;
		sys->m_isParticleUpTowardsEmitter = false;
		sys->m_windMotion = ParticleSystemInfo::WIND_MOTION_NOT_USED;
		sys->m_driftVelocity.x = sys->m_driftVelocity.y = sys->m_driftVelocity.z = 0.0f;
		sys->m_emissionVelocityType = ParticleSystemInfo::ORTHO;
		sys->m_emissionVelocity.ortho.x.setRange(0.0f, 0.0f);
		sys->m_emissionVelocity.ortho.y.setRange(0.0f, 0.0f);
		sys->m_emissionVelocity.ortho.z.setRange(0.0f, 0.0f);
		for (Int k = 0; k < MAX_KEYFRAMES; ++k)
		{
			sys->m_alphaKey[k].var.setRange(0.0f, 0.0f);
			sys->m_alphaKey[k].frame = 0;
			sys->m_colorKey[k].color.red = sys->m_colorKey[k].color.green = sys->m_colorKey[k].color.blue = 0.0f;
			sys->m_colorKey[k].frame = 0;
		}
		sys->setSaveable(FALSE);
		sys->setShortSoftFade(TRUE);	// chunks and dust sit on walls and the ground: the long soft fade would dissolve them
		sys->setBlastReactive(FALSE);
		sys->setSystemLifetime(0x3fffffff);
		sys->stop();	// emits only through emitModern
	}

	void setColour(ParticleSystem *sys, Real r, Real g, Real b)
	{
		for (Int k = 0; k < 2; ++k)
		{
			sys->m_colorKey[k].color.red = r; sys->m_colorKey[k].color.green = g; sys->m_colorKey[k].color.blue = b;
		}
		sys->m_colorKey[1].frame = 1;
	}

	void setVel(ParticleSystem *sys, Real vx, Real vy, Real vz)
	{
		sys->m_emissionVelocity.ortho.x.setRange(vx, vx);
		sys->m_emissionVelocity.ortho.y.setRange(vy, vy);
		sys->m_emissionVelocity.ortho.z.setRange(vz, vz);
	}

	/// which: 0 flying chunks, 1 resting chunks, 2 hit dust, 3 wall grit, 4 landing kicks
	ParticleSystem *system(ParticleSystemID &id, Int which)
	{
		if (ParticleSystem *sys = findSys(id))
			return sys;
		if (s_template == nullptr)
			return nullptr;
		ParticleSystem *sys = TheParticleSystemManager->createParticleSystem(s_template, FALSE);
		if (sys == nullptr)
			return nullptr;
		GraphicsMaster::markModernOnly((UnsignedInt)sys->getSystemID());
		baseSetup(sys);
		sys->m_shaderType = ParticleSystemInfo::ALPHA;
		if (which == 0 || which == 1)
		{
			sys->m_particleTypeName = CHUNK_SPRITE;
			sys->setFlipbook(2, 16);
			sys->m_gravity = which == 0 ? GRAVITY : 0.0f;
			sys->m_alphaKey[0].var.setRange(1.0f, 1.0f); sys->m_alphaKey[0].frame = 0;
			if (which == 0)
			{
				sys->m_alphaKey[1].var.setRange(1.0f, 1.0f); sys->m_alphaKey[1].frame = 600;
			}
			else
			{
				// rests a while, then sinks out (rubble stays with the building's damaged model)
				sys->m_alphaKey[1].var.setRange(1.0f, 1.0f); sys->m_alphaKey[1].frame = 300;
				sys->m_alphaKey[2].var.setRange(0.0f, 0.0f); sys->m_alphaKey[2].frame = 420;
			}
		}
		else if (which == 2)
		{
			// plaster / concrete dust bursting from the hole: billows fast, then hangs and drifts
			sys->m_particleTypeName = DUST_BOOK;
			sys->setFlipbook(4, 4, 0.05f, 0.7f);
			sys->m_angleZ.setRange(-0.9f, 0.9f);
			sys->m_lifetime.setRange(80.0f, 140.0f);
			sys->m_sizeRate.setRange(0.18f, 0.3f);
			sys->m_sizeRateDamping.setRange(0.96f, 0.975f);
			sys->m_velDamping.setRange(0.9f, 0.93f);
			sys->m_angularRateZ.setRange(-0.01f, 0.01f);
			sys->m_alphaKey[0].var.setRange(0.0f, 0.0f); sys->m_alphaKey[0].frame = 0;
			sys->m_alphaKey[1].var.setRange(0.8f, 0.9f); sys->m_alphaKey[1].frame = 4;
			sys->m_alphaKey[2].var.setRange(0.42f, 0.5f); sys->m_alphaKey[2].frame = 50;
			sys->m_alphaKey[3].var.setRange(0.0f, 0.0f); sys->m_alphaKey[3].frame = 140;
		}
		else if (which == 3)
		{
			// fine grit pouring down the wall below the hole
			sys->m_particleTypeName = SOFT_SPRITE;
			sys->m_gravity = -0.035f;
			sys->m_lifetime.setRange(28.0f, 44.0f);
			sys->m_sizeRate.setRange(0.04f, 0.08f);
			sys->m_velDamping.setRange(0.94f, 0.96f);
			sys->m_alphaKey[0].var.setRange(0.0f, 0.0f); sys->m_alphaKey[0].frame = 0;
			sys->m_alphaKey[1].var.setRange(0.45f, 0.55f); sys->m_alphaKey[1].frame = 3;
			sys->m_alphaKey[2].var.setRange(0.0f, 0.0f); sys->m_alphaKey[2].frame = 44;
		}
		else
		{
			// a small kick of dust where a chunk lands
			sys->m_particleTypeName = DUST_BOOK;
			sys->setFlipbook(4, 4, 0.1f, 0.6f);
			sys->m_angleZ.setRange(-0.9f, 0.9f);
			sys->m_lifetime.setRange(30.0f, 46.0f);
			sys->m_sizeRate.setRange(0.08f, 0.14f);
			sys->m_sizeRateDamping.setRange(0.95f, 0.97f);
			sys->m_velDamping.setRange(0.9f, 0.93f);
			sys->m_alphaKey[0].var.setRange(0.0f, 0.0f); sys->m_alphaKey[0].frame = 0;
			sys->m_alphaKey[1].var.setRange(0.45f, 0.55f); sys->m_alphaKey[1].frame = 3;
			sys->m_alphaKey[2].var.setRange(0.0f, 0.0f); sys->m_alphaKey[2].frame = 46;
		}
		id = sys->getSystemID();
		return sys;
	}

	Bool hiddenByFog(const Object *obj)
	{
		const Player *player = rts::getObservedOrLocalPlayer();
		if (player == nullptr)
			return false;
		const ObjectShroudStatus st = obj->getShroudedStatus(player->getPlayerIndex());
		return st == OBJECTSHROUD_FOGGED || st == OBJECTSHROUD_SHROUDED;
	}

	/// explosive / kinetic damage breaks material off; fire, poison, radiation, hacking etc. do not
	Bool kinetic(DamageType t)
	{
		switch (t)
		{
			case DAMAGE_EXPLOSION: case DAMAGE_CRUSH: case DAMAGE_ARMOR_PIERCING: case DAMAGE_SMALL_ARMS: case DAMAGE_GATTLING:
			case DAMAGE_COMANCHE_VULCAN: case DAMAGE_JET_MISSILES: case DAMAGE_STEALTHJET_MISSILES: case DAMAGE_INFANTRY_MISSILE:
			case DAMAGE_AURORA_BOMB: case DAMAGE_LAND_MINE: case DAMAGE_PARTICLE_BEAM: case DAMAGE_LASER: case DAMAGE_UNRESISTABLE:
			case DAMAGE_SNIPER: case DAMAGE_MOLOTOV_COCKTAIL:
				return true;
			default:
				return false;
		}
	}

	UnsignedInt landingFrames(Real z, Real vz, Real ground)
	{
		// z_n = z + vz n + g n (n + 1) / 2 <= ground
		for (UnsignedInt n = 1; n < 400; ++n)
			if (z + vz * (Real)n + GRAVITY * 0.5f * (Real)(n * (n + 1)) <= ground)
				return n;
		return 400;
	}

	void throwChunk(ParticleSystem *cs, Chunk &k, UnsignedInt frame)
	{
		const Real ground = TheTerrainLogic->getGroundHeight(k.x, k.y);
		const UnsignedInt n = landingFrames(k.z, k.vz, ground);
		// where it comes down (the ground under the landing spot may differ a little: good enough for a crumb)
		k.landFrame = frame + n;
		cs->m_lifetime.setRange((Real)n, (Real)n);
		cs->m_startSize.setRange(k.size, k.size);
		cs->m_angleZ.setRange(k.angle, k.angle);
		cs->m_angularRateZ.setRange(k.spin, k.spin);
		setColour(cs, k.r, k.g, k.b);
		setVel(cs, k.vx, k.vy, k.vz);
		const Coord3D p = { k.x, k.y, k.z };
		cs->emitModern(p, p, 1);
		// state at landing
		k.x += k.vx * (Real)n;
		k.y += k.vy * (Real)n;
		k.vz += GRAVITY * (Real)n;
		k.z = ground;
		k.angle += k.spin * (Real)n;
	}

	/// base rubble: bigger pieces that pile up at the foot of the wall below a hole and stay for a minute
	ParticleSystem *baseSystem()
	{
		ParticleSystem *sys = findSys(s_baseSys);
		if (sys != nullptr || s_template == nullptr)
			return sys;
		sys = TheParticleSystemManager->createParticleSystem(s_template, FALSE);
		if (sys == nullptr)
			return nullptr;
		GraphicsMaster::markModernOnly((UnsignedInt)sys->getSystemID());
		baseSetup(sys);
		sys->m_shaderType = ParticleSystemInfo::ALPHA;
		sys->m_particleTypeName = CHUNK_SPRITE;
		sys->setFlipbook(2, 16);
		sys->m_lifetime.setRange(1700.0f, 1900.0f);
		sys->m_alphaKey[0].var.setRange(1.0f, 1.0f); sys->m_alphaKey[0].frame = 0;
		sys->m_alphaKey[1].var.setRange(1.0f, 1.0f); sys->m_alphaKey[1].frame = 1500;
		sys->m_alphaKey[2].var.setRange(0.0f, 0.0f); sys->m_alphaKey[2].frame = 1900;
		s_baseSys = sys->getSystemID();
		return sys;
	}

	enum WeaponClass { WC_BULLET, WC_SHELL, WC_HEAVY, WC_HUGE };	// WC_HUGE: Scud Storm, nuke, MOAB, fuel-air, big bombs

	/// GeneralsX @feature dhaap 28/12/2026 an explosive warhead (missile, rocket, bomb, shell burst, mine) blows a wide, scorched
	/// crater out of a wall; a kinetic round (armour piercing, beam) punches a deeper, cleaner hole
	Bool explosive(DamageType t)
	{
		return t == DAMAGE_EXPLOSION || t == DAMAGE_JET_MISSILES || t == DAMAGE_STEALTHJET_MISSILES || t == DAMAGE_INFANTRY_MISSILE
			|| t == DAMAGE_AURORA_BOMB || t == DAMAGE_LAND_MINE || t == DAMAGE_UNRESISTABLE || t == DAMAGE_MOLOTOV_COCKTAIL;
	}

	WeaponClass classify(const PendingHit &h)
	{
		const DamageType t = (DamageType)h.type;
		if (t == DAMAGE_SMALL_ARMS || t == DAMAGE_GATTLING || t == DAMAGE_COMANCHE_VULCAN || t == DAMAGE_SNIPER)
			return WC_BULLET;
		if (explosive(t) && (h.radius >= 60.0f || h.damage >= 900.0f))
			return WC_HUGE;
		if (h.radius >= 12.0f || h.damage >= 250.0f || t == DAMAGE_AURORA_BOMB)
			return WC_HEAVY;
		return WC_SHELL;
	}

	/// the top-level render objects of a drawable's model draws
	enum { MAX_RENDER_OBJECTS = 8 };
	Int renderObjects(Drawable *d, RenderObjClass *out[MAX_RENDER_OBJECTS])
	{
		Int n = 0;
		for (DrawModule **dm = d->getDrawModules(); dm && *dm && n < MAX_RENDER_OBJECTS; ++dm)
			if (W3DModelDraw *md = dynamic_cast<W3DModelDraw *>(*dm))
				if (RenderObjClass *ro = md->getRenderObject())
					out[n++] = ro;
		return n;
	}

	/// can this mesh show marks? Holes are drawn by the MeshLit material program: one pass, one texture (dx8renderer)
	Bool showsMarks(RenderObjClass *sub)
	{
		if (sub->Class_ID() != RenderObjClass::CLASSID_MESH)
			return true;	// nested model: not looked into
		MeshModelClass *model = ((MeshClass *)sub)->Peek_Model();
		if (MeshLit_Two_Pass_Kind(model) != 0)
			return true;	// reflective civilian walls, night models (dx8renderer routes them once marked)
		return model != nullptr && model->Get_Pass_Count() == 1 && !model->Get_Flag(MeshGeometryClass::SORT)
			&& (model->Peek_Single_Texture(0, 0) != nullptr || model->Has_Texture_Array(0, 0));
	}

	/// the first drawn surface along p0 -> p1. shows: whether that surface can show a mark
	Bool castOnModel(Drawable *d, const Vector3 &p0, const Vector3 &p1, Vector3 &hit, Vector3 &normal, Bool &shows)
	{
		RenderObjClass *ros[MAX_RENDER_OBJECTS];
		const Int n = renderObjects(d, ros);
		Real best = 2.0f;
		for (Int i = 0; i < n; ++i)
		{
			const Int subs = ros[i]->Get_Num_Sub_Objects();
			for (Int k = 0; k < std::max(1, subs); ++k)
			{
				// a model of one mesh has no sub-objects: the render object is the mesh itself
				RenderObjClass *sub = subs > 0 ? ros[i]->Get_Sub_Object(k) : ros[i];
				if (sub == nullptr)
					continue;
				if (sub->Is_Hidden() || sub->Is_Animation_Hidden())	// not drawn in this state
				{
					if (subs > 0)
						sub->Release_Ref();
					continue;
				}
				CastResultStruct res;
				res.ComputeContactPoint = true;
				LineSegClass seg(p0, p1);
				RayCollisionTestClass test(seg, &res, COLL_TYPE_ALL, true, false);	// not on glass, light cones, decals
				if (sub->Cast_Ray(test) && res.Fraction < best)
				{
					best = res.Fraction;
					hit = res.ContactPoint;
					normal = res.Normal;
					shows = showsMarks(sub);
				}
				if (subs > 0)
					sub->Release_Ref();
			}
		}
		if (best > 1.5f)
			return false;
		const Real len = normal.Length();
		if (len < 1.0e-4f)
			return false;
		normal /= len;
		// the face the shot came through faces the shooter
		const Vector3 dir = p1 - p0;
		if (Vector3::Dot_Product(normal, dir) > 0.0f)
			normal = -normal;
		return true;
	}

	/// 24/12/2026 ModernWallBreach: how many of 9 spots around a hole (centre + rim) lie on the same wall
	Int wallAround(Drawable *d, const Vector3 &c, const Vector3 &n, Real rad)
	{
		Vector3 a, b, hit, hn;
		Vector3::Cross_Product(fabs(n.Z) < 0.9f ? Vector3(0.0f, 0.0f, 1.0f) : Vector3(1.0f, 0.0f, 0.0f), n, &a);
		a.Normalize();
		Vector3::Cross_Product(n, a, &b);
		const Real slack = 1.2f + 0.3f * rad;
		Int ok = 0;
		for (Int k = 0; k < 9 && ok == k; ++k)
		{
			const Real an = k * 0.7854f, r = k == 8 ? 0.0f : 1.1f * rad;
			const Vector3 p = c + a * (cosf(an) * r) + b * (sinf(an) * r);
			Bool shows = false;
			if (castOnModel(d, p + n * slack, p - n * slack, hit, hn, shows) && shows && Vector3::Dot_Product(hn, n) > 0.5f)
				++ok;
		}
		return ok;
	}

	/// where the shot marks the building. The reported point is only a rough aim (an instant hit reports the building's origin on
	/// the ground, which open yards, ramps and base pads swallow), so rays parallel to the shot are tried over the silhouette
	/// until one strikes a wall that is above the ground and can show a mark. Client only: the weapon's aim is not touched.
	/// 24/12/2026: the spot is random over the side that faces the shooter (every shot reports the same point, so marks would stack);
	/// of a few random spots the one farthest from the marks already there wins. GameClientRandomValue: the client's own generator.
	Bool findSurface(const Object *obj, Drawable *d, const PendingHit &h, const Vector3 &dir, Real gr, Bool bullet, Real cutR, Vector3 &hit, Vector3 &nrm)
	{
		enum { RANDOM_TRIES = 12, WANTED = 3 };
		static const Real TRY[][2] = {	// sideways (share of the radius), height (share of the building's height)
			{ 0.0f, 0.4f }, { 0.25f, 0.35f }, { -0.25f, 0.35f }, { 0.0f, 0.2f }, { 0.45f, 0.3f }, { -0.45f, 0.3f }, { 0.0f, 0.6f },
			{ 0.6f, 0.2f }, { -0.6f, 0.2f }, { 0.15f, 0.12f }, { -0.15f, 0.12f }, { 0.35f, 0.6f }, { -0.35f, 0.6f }, { 0.75f, 0.15f },
			{ -0.75f, 0.15f }, { 0.0f, 0.8f } };
		const Coord3D *c = d->getPosition();
		const Real hgt = std::max(8.0f, obj->getGeometryInfo().getMaxHeightAbovePosition());
		Vector3 side(-dir.Y, dir.X, 0.0f);
		if (side.Length() < 0.05f)
			side.Set(1.0f, 0.0f, 0.0f);	// straight from above
		side.Normalize();
		const Real reach = gr * 2.0f + 20.0f;
		// GeneralsX @feature dhaap 28/12/2026 The damage appears where the hit landed. Projectiles, missiles, bombs and blasts
		// report where they went off; the surface nearest to that point is found on three lines through it: along the shot,
		// from above (top attack, bombs, roof hits) and towards the building's middle (a blast beside the wall). Only weapons
		// that report nothing but the victim's own position (instant hits) still get a spot of the facing side picked for them.
		const Bool placed = h.exact || fabsf(h.pos.x - c->x) + fabsf(h.pos.y - c->y) + fabsf(h.pos.z - c->z) > 1.0f;
		if (placed)
		{
			const Vector3 aim(h.pos.x, h.pos.y, h.pos.z), up(0.0f, 0.0f, 1.0f);
			Vector3 mid(c->x - aim.X, c->y - aim.Y, c->z + 0.4f * hgt - aim.Z);
			const Real midLen = mid.Length();
			if (midLen > 0.5f)
				mid *= 1.0f / midLen;
			const Real back = 12.0f;
			const Vector3 from[3] = { aim - dir * (h.exact ? reach : back), aim + up * back, aim - mid * back };
			const Vector3 to[3] = { aim + dir * reach, aim - up * reach, aim + mid * reach };
			Real best = 1.0e9f;
			// A missile or shell aimed at the building flies on to its aim point inside it and reports that point: what shows
			// is where its flight line went in through the wall. So for a point within the building's outline the first
			// surface on the line from the shooter counts; the nearest-surface search is for blasts beside the building and
			// for what comes from above.
			const Bool within = (aim.X - c->x) * (aim.X - c->x) + (aim.Y - c->y) * (aim.Y - c->y) < gr * gr;
			if (s_log)
				fprintf(stderr, "[BLDGDMG] place: centre (%.0f %.0f %.0f) r %.0f h %.0f, dir (%.2f %.2f %.2f), within %d, shooter %d\n", c->x, c->y, c->z, gr, hgt, dir.X, dir.Y, dir.Z, (int)within, (int)h.haveFrom);
			if (!h.exact && within)
			{
				Vector3 p, n;
				Bool shows = false;
				// what comes down from above (cruise missiles, ballistic missiles, bombs) goes off on the roof: a point
				// with a roof right under it is a roof hit
				if (castOnModel(d, aim + up * 3.0f, aim - up * std::max(7.0f, 0.35f * hgt), p, n, shows) && n.Z > 0.3f && p.Z > TheTerrainLogic->getGroundHeight(p.X, p.Y) + 4.0f)
				{
					best = 0.0f;
					hit = p;
					nrm = n;
				}
				else if (castOnModel(d, aim - dir * reach, aim + dir * 4.0f, p, n, shows))
				{
					// Ground weapons aim at the foot of a building, and the missile is drawn flying into the wall above it:
					// a line that meets the wall in its lowest few units is lifted to where such a shot strikes, the lower
					// part of the wall above the foot (the place along the wall stays the true one).
					const Real ground = TheTerrainLogic->getGroundHeight(p.X, p.Y);
					Bool ok = p.Z > ground + 4.0f;
					if (!ok)
					{
						const Vector3 level(dir.X, dir.Y, 0.0f);
						for (Int k = 0; k < 3 && !ok && level.Length() > 0.3f; ++k)
						{
							Vector3 lifted(p.X, p.Y, ground + std::max(4.0f, hgt * GameClientRandomValueReal(0.14f, 0.5f)));
							Vector3 flat = level;
							flat.Normalize();
							ok = castOnModel(d, lifted - flat * 20.0f, lifted + flat * 10.0f, p, n, shows) && p.Z > ground + 2.0f;
						}
					}
					if (ok)
					{
						best = 0.0f;
						hit = p;
						nrm = n;
					}
				}
			}
			for (Int k = 0; k < (h.exact ? 1 : 3) && best > 0.0f; ++k)
			{
				if (k == 2 && midLen <= 0.5f)
					continue;
				Vector3 p, n;
				Bool shows = false;
				if (!castOnModel(d, from[k], to[k], p, n, shows))
					continue;
				Real dist = (p - aim).Length();
				if (p.Z < TheTerrainLogic->getGroundHeight(p.X, p.Y) + 1.2f)
					dist += 8.0f;	// the foot of a wall or a pad only if nothing else is near
				if (dist < best)
				{
					best = dist;
					hit = p;
					nrm = n;
				}
			}
			// A projectile goes off on the building's collision shape, which is often a box around huts, yards and towers:
			// the point may hang over a yard or above a low roof. Then the nearest standing wall or roof around it is
			// looked for, level and slanting down, all the way round.
			if (!h.exact && best > 5.0f)
				for (Int k = 0; k < 16; ++k)
				{
					const Real a = 0.3927f * (Real)(k * 2 + (k >= 8 ? 1 : 0));
					const Vector3 ray(cosf(a), sinf(a), k >= 8 ? -0.7f : 0.0f);
					Vector3 p, n;
					Bool shows = false;
					if (!castOnModel(d, aim, aim + ray * 30.0f, p, n, shows))
						continue;
					Real dist = (p - aim).Length();
					if (p.Z < TheTerrainLogic->getGroundHeight(p.X, p.Y) + 1.2f)
						dist += 8.0f;
					if (dist < best)
					{
						best = dist;
						hit = p;
						nrm = n;
					}
				}
			if (h.exact ? best < 1.0e8f : best < std::max(30.0f, h.radius * 0.8f + 8.0f))
			{
				// Where the wall is already gone the next hit lands on what still stands around the breach (weapons keep
				// striking the same spot of a building): the nearest standing surface around the point, searched outwards.
				if (!h.exact && !bullet && W3DVoxelDestruction::isCarved(obj, hit - nrm * 0.4f))
				{
					Vector3 across;
					Vector3::Cross_Product(nrm, up, &across);
					if (across.Length() < 0.1f)
						across.Set(1.0f, 0.0f, 0.0f);
					across.Normalize();
					Vector3 along;
					Vector3::Cross_Product(across, nrm, &along);
					for (Int k = 1; k <= 14; ++k)
					{
						const Real a = 2.4f * (Real)k + 0.7f * (Real)(((Int)(h.pos.x + h.pos.y)) & 7), r = 1.5f + 1.1f * (Real)k;
						const Vector3 o = hit + across * (cosf(a) * r) + along * (sinf(a) * r);
						Vector3 p, n;
						Bool shows = false;
						if (!castOnModel(d, o + nrm * back, o - nrm * back, p, n, shows))
							continue;
						if (p.Z < TheTerrainLogic->getGroundHeight(p.X, p.Y) + 1.2f || W3DVoxelDestruction::isCarved(obj, p - n * 0.4f))
							continue;
						hit = p;
						nrm = n;
						break;
					}
				}
				return true;
			}
		}
		Bool found = false;
		const auto known = s_marks.find(h.victim);
		const Marks *marks = known != s_marks.end() ? &known->second : nullptr;
		Int good = 0;
		Bool anyWhole = false;
		Real bestClear = -1.0e30f;
		for (Int i = 0; i < RANDOM_TRIES + (Int)ARRAY_SIZE(TRY); ++i)
		{
			if (i == RANDOM_TRIES && good > 0)
				break;	// the fixed spots are only for models the random ones missed
			Real u, v;
			if (i < RANDOM_TRIES) { u = GameClientRandomValueReal(-0.95f, 0.95f); v = GameClientRandomValueReal(0.08f, 0.9f); }
			else { u = TRY[i - RANDOM_TRIES][0]; v = TRY[i - RANDOM_TRIES][1]; }
			const Vector3 aim(c->x + side.X * u * gr, c->y + side.Y * u * gr, c->z + hgt * v);
			Vector3 p, n;
			Bool shows = false;
			if (!castOnModel(d, aim - dir * reach, aim + dir * reach, p, n, shows))
				continue;
			if (p.Z < TheTerrainLogic->getGroundHeight(p.X, p.Y) + 1.5f)
				continue;	// foot of the wall or a base pad
			if (!shows)
			{
				if (!found)
				{
					hit = p;
					nrm = n;
					found = true;
				}
				continue;
			}
			// how far from the nearest mark (from a hole's rim; bullets also keep off each other a little)
			Real clear = 1.0e6f;
			if (marks != nullptr)
			{
				Vector3 wp;
				for (Int k = 0; k < marks->n; ++k)
				{
					Matrix3D::Transform_Vector(*d->getTransformMatrix(), marks->pos[k], &wp);
					clear = std::min(clear, (wp - p).Length() - marks->rad[k]);
				}
				for (Int k = 0; bullet && k < marks->chips; ++k)
				{
					Matrix3D::Transform_Vector(*d->getTransformMatrix(), marks->chipPos[k], &wp);
					clear = std::min(clear, (wp - p).Length());
				}
			}
			// a hole that can be cut through beats one that hangs over an edge
			const Bool whole = cutR <= 0.0f || wallAround(d, p, n, cutR) == 9;
			if (whole)
				clear += 2000.0f;
			anyWhole = anyWhole || whole;
			if (good == 0 || clear > bestClear)
			{
				hit = p;
				nrm = n;
				bestClear = clear;
			}
			found = true;
			if (++good >= (bullet ? 1 : (Int)WANTED) && anyWhole && !(bullet && bestClear < 2000.5f && good < WANTED))
				break;
		}
		return found;
	}

	/// remember a bullet mark in the structure's local space
	void addChip(ObjectID id, const Drawable *d, const Vector3 &worldPos, const Vector3 &worldN, Real radius, UnsignedInt frame)
	{
		Matrix3D inv;
		d->getTransformMatrix()->Get_Orthogonal_Inverse(inv);
		Marks &m = s_marks[id];
		m.lastHit = frame;
		const Int i = m.nextChip;
		Matrix3D::Transform_Vector(inv, worldPos, &m.chipPos[i]);
		m.chipRad[i] = radius;
		m.chipHome[i] = m.chipPos[i];
		Matrix3D::Rotate_Vector(inv, worldN, &m.chipHomeN[i]);
		m.chipGone[i] = false;
		m.lowHoles = m.lowChips = 0;	// repair counts from here
		m.nextChip = (i + 1) % Marks::MAX_CHIPS;
		m.chips = std::min((Int)Marks::MAX_CHIPS, m.chips + 1);
	}

	/// remember a hole in the structure's local space; overlapping holes merge into one bigger hole
	void addMark(ObjectID id, const Drawable *d, const Vector3 &worldPos, const Vector3 &worldN, Real radius, Real scorch, UnsignedInt frame)
	{
		Matrix3D inv;
		d->getTransformMatrix()->Get_Orthogonal_Inverse(inv);
		Vector3 lp, ln;
		Matrix3D::Transform_Vector(inv, worldPos, &lp);
		Matrix3D::Rotate_Vector(inv, worldN, &ln);
		Marks &m = s_marks[id];	// value-initialised: no holes yet
		m.lastHit = frame;
		m.lowHoles = m.lowChips = 0;	// repair counts from here
		auto settle = [&m](Int i) { m.home[i] = m.pos[i]; m.homeN[i] = m.nrm[i]; m.homeRad[i] = m.rad[i]; m.gone[i] = m.homeCut[i] = false; };
		const Real maxR = 10.0f;
		Int nearest = -1;
		Real nearestD = 1.0e30f;
		for (Int i = 0; i < m.n; ++i)
		{
			const Real dd = (m.pos[i] - lp).Length();
			const Real dn = Vector3::Dot_Product(m.nrm[i], ln);
			if (dn < 0.5f || m.gone[i])
				continue;	// another wall
			if (dd < nearestD) { nearestD = dd; nearest = i; }
		}
		const Bool overlap = nearest >= 0 && nearestD < 0.8f * (m.rad[nearest] + radius);
		if (!overlap && m.n == Marks::MAX)
		{
			// full: a bigger new hole takes the smallest one's place; a smaller one widens the nearest hole on its wall
			Int small = 0;
			for (Int i = 1; i < m.n; ++i)
				if (m.rad[i] < m.rad[small]) small = i;
			if (m.rad[small] < radius)
			{
				m.pos[small] = lp; m.nrm[small] = ln; m.rad[small] = radius; m.scorch[small] = scorch;
				settle(small);
				return;
			}
		}
		if (overlap || (m.n == Marks::MAX && nearest >= 0))
		{
			const Int i = nearest;
			const Real w0 = m.rad[i] * m.rad[i], w1 = radius * radius;
			// a hit near a big hole widens it on that side; a ring of hits grows into one blown-out section
			m.pos[i] = (m.pos[i] * w0 + lp * w1) / (w0 + w1);
			Vector3 nn = m.nrm[i] * w0 + ln * w1;
			nn.Normalize();
			m.nrm[i] = nn;
			const Real grown = overlap ? sqrtf(w0 + w1 * 0.6f) : sqrtf(w0 + w1 * 0.25f);
			m.rad[i] = std::min(maxR, std::max(std::max(m.rad[i], radius), grown));
			m.scorch[i] = std::max(m.scorch[i], scorch);
			settle(i);
			return;
		}
		if (m.n == Marks::MAX)
		{
			// eight holes on eight different walls: the newest replaces the smallest
			Int small = 0;
			for (Int i = 1; i < m.n; ++i)
				if (m.rad[i] < m.rad[small]) small = i;
			if (m.rad[small] > radius)
				return;
			m.pos[small] = lp; m.nrm[small] = ln; m.rad[small] = radius; m.scorch[small] = scorch;
			settle(small);
			return;
		}
		m.pos[m.n] = lp; m.nrm[m.n] = ln; m.rad[m.n] = radius; m.scorch[m.n] = scorch;
		settle(m.n);
		++m.n;
	}

	/// 24/12/2026 ModernWallBreach: can the hole be cut through? The wall must go on all around it (else the edge would hang in the
	/// air at a corner or over a window ledge); then the room behind is made to fit the free depth. Other holes stay surface damage.
	void prepareCut(const Drawable *cd, Marks &m, Int i)
	{
		Drawable *d = const_cast<Drawable *>(cd);
		const Bool had = m.cut[i] && (m.cutPos[i] - m.pos[i]).Length() < m.cutRad[i] + m.rad[i];	// else another hole took the slot
		const Real oldRad = m.cutRad[i];
		const Vector3 oldPos = m.cutPos[i];
		m.cutRad[i] = m.rad[i];
		m.cutPos[i] = m.pos[i];
		m.cut[i] = false;
		if (!had)
			m.room[i].clear();
		const Matrix3D &tm = *d->getTransformMatrix();
		Vector3 c, n, hit, hn;
		Matrix3D::Transform_Vector(tm, m.pos[i], &c);
		Matrix3D::Rotate_Vector(tm, m.nrm[i], &n);
		Int ok = wallAround(d, c, n, m.rad[i]);
		// a blast bigger than its wall breaks out as much as the wall holds
		for (Int k = 0; k < 2 && ok < 9 && !had && m.rad[i] > 4.5f; ++k)
		{
			m.rad[i] *= 0.72f;
			m.cutRad[i] = m.rad[i];
			ok = wallAround(d, c, n, m.rad[i]);
		}
		if (ok < 9)
		{
			if (!had)
				return;
			// a cut hole never heals: it keeps its size when there is no wall left to grow into
			m.rad[i] = oldRad; m.pos[i] = oldPos;
			m.cutRad[i] = oldRad; m.cutPos[i] = oldPos;
			m.cut[i] = true;
			return;
		}
		m.homeCut[i] = true;
		m.room[i].clear();
		// free depth behind the wall: to the last surface that leaves a usable room (inner layers of the wall are passed over);
		// nothing at all behind it (one-sided hulls): a shallow room, never the grass behind the building
		Real depth = 0.0f, start = W3DWallBreach::thickness(m.rad[i]) + 0.8f;
		for (Int k = 0; k < 5 && depth < 4.0f; ++k)
		{
			Bool shows = false;
			if (!castOnModel(d, c - n * start, c - n * 90.0f, hit, hn, shows))
				break;
			const Real at = (hit - c).Length();
			depth = std::min(14.0f, at - 0.6f);
			start = at + 0.3f;
		}
		if (depth < 4.0f)
			depth = 6.0f;
		m.cut[i] = true;
		Vector3 gp = m.pos[i];
		W3DWallBreach::build(m.room[i], gp, m.nrm[i], m.rad[i], depth);
		if (s_log)
			fprintf(stderr, "[BREACH] cut r %.1f depth %.1f verts %d wall %d/9\n", m.rad[i], depth, (int)m.room[i].size(), (int)ok);
	}

	/// what one hit does at its point: hole, chunks thrown off the hit normal, dust billowing out of the hole, grit down the wall
	void hitResponse(const PendingHit &h, UnsignedInt frame)
	{
		Object *obj = TheGameLogic->findObjectByID(h.victim);
		Drawable *d = obj ? obj->getDrawable() : nullptr;
		if (d == nullptr || d->isDrawableEffectivelyHidden() || hiddenByFog(obj))
			return;
		const Real gr = obj->getGeometryInfo().getBoundingCircleRadius();
		if (gr < MIN_RADIUS)
			return;
		const Real cx = h.pos.x - s_eye.x, cy = h.pos.y - s_eye.y;
		if (cx * cx + cy * cy > MAX_CAMERA_DIST * MAX_CAMERA_DIST)
			return;
		const WeaponClass wc = classify(h);
		// the shot's direction: from the shooter (aimed a little high), else level from the camera's side (a ground shooter)
		const Vector3 target(h.pos.x, h.pos.y, h.pos.z);
		Vector3 from;
		if (h.exact)
			from.Set(s_eye.x, s_eye.y, s_eye.z);	// GeneralsX @feature dhaap 28/12/2026 dev: a placed hit comes down the line of sight, so it strikes what the camera sees at its spot
		else if (h.haveFrom)
			from.Set(h.from.x, h.from.y, h.from.z + 3.0f);
		else
		{
			Vector3 side(s_eye.x - target.X, s_eye.y - target.Y, 0.0f);
			if (side.Length() < 0.1f) side.Set(0.0f, -1.0f, 0.0f);
			side.Normalize();
			from = target + side * 60.0f;
		}
		Vector3 dir = target - from;
		// a blast that went off beside the building marks the side facing the blast
		{
			const Coord3D *c = d->getPosition();
			const Vector3 toCentre(c->x - target.X, c->y - target.Y, 0.0f);
			if (!h.exact && h.radius > 0.0f && toCentre.Length() > 0.6f * gr)
				dir = toCentre;
		}
		if (dir.Length() < 1.0f)
			dir.Set(target.X - s_eye.x, target.Y - s_eye.y, target.Z - s_eye.z);
		dir.Normalize();
		// hole size by weapon: bullets chip, shells and rockets punch a hole, heavy blasts tear out a section
		Real holeR, scorch, s;
		Int chunks, dust;
		switch (wc)
		{
			case WC_BULLET: holeR = GameClientRandomValueReal(0.6f, 0.85f); scorch = 0.15f; chunks = 2; dust = 1; s = 0.35f; break;
			case WC_HUGE: holeR = 10.0f; scorch = 1.0f; chunks = 60; dust = 20; s = 2.0f; break;
			case WC_HEAVY: holeR = std::min(10.0f, std::max(7.0f, h.radius * 0.45f)); scorch = 1.0f; chunks = 60; dust = 14; s = 1.6f; break;
			default: holeR = std::min(3.8f, std::max(2.6f, 2.2f + h.damage / 80.0f)); scorch = 0.8f; chunks = 30; dust = 7; s = 1.0f; break;
		}
		Vector3 hit, nrm;
		// GeneralsX @feature dhaap 27/12/2026 ModernVoxelDestruction: a carved volume needs no whole wall around it (corners and edges break too)
		const Bool voxels = wc != WC_BULLET && W3DVoxelDestruction::enabled();
		const Bool onModel = findSurface(obj, d, h, dir, gr, wc == WC_BULLET, wc != WC_BULLET && !voxels && GraphicsMaster::userModern(TheGlobalData->m_modernWallBreach) ? holeR : 0.0f, hit, nrm);
		if (!onModel)
		{
			if (s_log)
				fprintf(stderr, "[BLDGDMG] miss %s at (%.0f, %.0f, %.0f)\n", obj->getTemplate()->getName().str(), h.pos.x, h.pos.y, h.pos.z);
			return;
		}
		// GeneralsX @feature dhaap 27/12/2026 ModernVoxelDestruction: shells and blasts carve the building's voxel grid (W3DVoxelDestruction) instead of adding one of the
		// eight holes; a building without a grid keeps the old holes. Bullets chip the surface as before.
		std::vector<W3DVoxelDestruction::Piece> knocked, fallen;
		Bool carved = false;
		if (voxels)
		{
			Real carveR = wc == WC_HUGE ? std::min(20.0f, std::max(14.0f, h.radius * 0.22f))
				: (wc == WC_HEAVY ? std::min(14.0f, std::max(9.0f, h.radius * 0.6f)) : holeR * 1.1f);
			// GeneralsX @feature dhaap 28/12/2026 a blast that went off away from the wall takes less out of it, down to a scorch
			// at the edge of its reach; the wall next to the burst gets the full crater
			const Real away = (hit - target).Length();
			// (measured from the building's outline: a hit on its collision shape is a hit, however far the nearest wall is)
			const Coord3D *oc = d->getPosition();
			const Real outside = sqrtf((h.pos.x - oc->x) * (h.pos.x - oc->x) + (h.pos.y - oc->y) * (h.pos.y - oc->y)) - gr;
			if (h.radius > 1.0f && outside > 0.0f)
				carveR *= std::max(0.12f, 1.0f - outside / std::max(6.0f, h.radius));
			const Real blast = explosive((DamageType)h.type) ? 1.0f : 0.0f;
			if (blast > 0.5f)
				dust = dust * 3 / 2;	// an explosion throws up more dust than a solid shot
			carved = W3DVoxelDestruction::carve(obj, d, hit, nrm, dir, carveR, scorch, blast, &knocked, &fallen);
			if (s_log)
				fprintf(stderr, "[BLDGDMG] carve %s type %d class %d: reported (%.0f %.0f %.0f), surface (%.0f %.0f %.0f), %.1f apart, r %.1f, blast %.0f\n",
					obj->getTemplate()->getName().str(), h.type, (int)wc, target.X, target.Y, target.Z, hit.X, hit.Y, hit.Z, away, carveR, blast);
		}
		if (wc == WC_BULLET)
			addChip(h.victim, d, hit, nrm, holeR, frame);
		else if (!carved)
			addMark(h.victim, d, hit, nrm, holeR, scorch, frame);
		chunks = (Int)(chunks * s_chunkScale);
		dust = (Int)(dust * s_dustScale);
		// out of the hole, clear of the wall so the sprites are not cut by it
		const Coord3D p = { hit.X + nrm.X * (0.6f + 0.4f * holeR), hit.Y + nrm.Y * (0.6f + 0.4f * holeR), hit.Z + nrm.Z * (0.6f + 0.4f * holeR) };
		const Bool roof = nrm.Z > 0.7f;
		const Real hl = sqrtf(nrm.X * nrm.X + nrm.Y * nrm.Y);
		const Real nx = hl > 0.01f ? nrm.X / hl : 0.0f, ny = hl > 0.01f ? nrm.Y / hl : 0.0f;
		const Real base = GameClientRandomValueReal(0.52f, 0.62f);	// concrete
		// GeneralsX @feature dhaap 27/12/2026 ModernVoxelDestruction: a carved building throws solid debris of its own (W3DVoxelDestruction), no sprites
		if (ParticleSystem *cs = carved ? nullptr : system(s_chunkSys, 0))
		{
			const Int n = std::min((Int)W3DBuildingDamage::MAX_CHUNKS - (Int)s_chunks.size(), chunks);
			for (Int i = 0; i < n; ++i)
			{
				Chunk k;
				// a cone around the hit normal
				Real ox, oy, oz;
				{
					const Real a = GameClientRandomValueReal(0.0f, 6.2832f), spread = GameClientRandomValueReal(0.0f, 0.85f);
					// two axes across the normal
					Vector3 t1 = fabs(nrm.Z) < 0.9f ? Vector3(-nrm.Y, nrm.X, 0.0f) : Vector3(1.0f, 0.0f, 0.0f);
					t1.Normalize();
					Vector3 t2;
					Vector3::Cross_Product(nrm, t1, &t2);
					Vector3 v = nrm + (t1 * cosf(a) + t2 * sinf(a)) * spread;
					v.Normalize();
					ox = v.X; oy = v.Y; oz = v.Z;
				}
				const Real v = GameClientRandomValueReal(0.3f, 1.1f) * (0.6f + 0.4f * s);	// most pieces drop near the wall
				k.x = p.x + GameClientRandomValueReal(-0.4f, 0.4f) * holeR; k.y = p.y + GameClientRandomValueReal(-0.4f, 0.4f) * holeR;
				k.z = p.z + GameClientRandomValueReal(-0.4f, 0.4f) * holeR;
				k.vx = ox * v; k.vy = oy * v;
				k.vz = oz * v + GameClientRandomValueReal(0.1f, 0.6f);
				const Real r = GameClientRandomValueReal(0.0f, 1.0f);
				k.size = (r < 0.6f ? GameClientRandomValueReal(0.6f, 1.3f) : (r < 0.9f ? GameClientRandomValueReal(1.4f, 2.4f) : GameClientRandomValueReal(2.5f, 3.6f))) * (wc == WC_BULLET ? 0.5f : (wc >= WC_HEAVY ? 1.3f : 1.0f));
				k.angle = GameClientRandomValueReal(0.0f, 6.28f);
				k.spin = GameClientRandomValueReal(-0.3f, 0.3f);
				k.stage = 0;
				const Real shade = GameClientRandomValueReal(0.85f, 1.12f);	// the sprites carry the concrete's tone
				k.r = shade; k.g = shade; k.b = shade;
				throwChunk(cs, k, frame);
				s_chunks.push_back(k);
			}
		}
		// GeneralsX @feature dhaap 27/12/2026 ModernVoxelDestruction: what lost its support comes down (solid debris of W3DVoxelDestruction), with dust where it broke off
		if (!fallen.empty())
			if (ParticleSystem *ks = system(s_kickSys, 4))
				for (const W3DVoxelDestruction::Piece &pc : fallen)
				{
					setColour(ks, base * 1.2f, base * 1.14f, base * 1.05f);
					ks->m_startSize.setRange(2.5f * pc.size, 4.5f * pc.size);
					setVel(ks, nrm.X * 0.1f + GameClientRandomValueReal(-0.05f, 0.05f), nrm.Y * 0.1f + GameClientRandomValueReal(-0.05f, 0.05f), -0.03f);
					const Coord3D q = { pc.pos.X, pc.pos.Y, pc.pos.Z };
					ks->emitModern(q, q, 1);
				}
		Real wx, wy, wk;
		breeze(wx, wy, wk);
		if (ParticleSystem *ds = system(s_dustSys, 2))
		{
			ds->m_driftVelocity.x = wx * 0.08f * wk; ds->m_driftVelocity.y = wy * 0.08f * wk; ds->m_driftVelocity.z = 0.015f;
			setColour(ds, base * 1.2f, base * 1.13f, base * 1.02f);
			for (Int i = 0; i < dust; ++i)
			{
				const Real v = GameClientRandomValueReal(0.25f, 1.2f) * (0.5f + 0.5f * s);
				ds->m_startSize.setRange(4.0f * s + holeR, 8.0f * s + 1.5f * holeR);
				setVel(ds, nrm.X * v + GameClientRandomValueReal(-0.3f, 0.3f), nrm.Y * v + GameClientRandomValueReal(-0.3f, 0.3f), nrm.Z * v + GameClientRandomValueReal(-0.05f, 0.2f));
				ds->emitModern(p, p, 1);
			}
		}
		if (!roof && wc != WC_BULLET)
		{
			Trickle t;
			t.pos = p; t.nx = nx; t.ny = ny; t.scale = s;
			t.framesLeft = wc >= WC_HEAVY ? 70 : 45;
			if (s_trickles.size() < 24)
				s_trickles.push_back(t);
			// pieces that dropped straight down pile up at the foot of the wall below the hole
			if (ParticleSystem *bs = carved ? nullptr : baseSystem())
			{
				const Int pile = wc >= WC_HEAVY ? 80 : 40;
				for (Int i = 0; i < pile; ++i)
				{
					// a heap against the wall: dense and big at the foot, thinning out
					const Real out = GameClientRandomValueReal(0.0f, 1.0f);
					const Real lx = p.x + nx * (0.3f + 3.0f * out * out) + GameClientRandomValueReal(-0.8f, 0.8f) * holeR;
					const Real ly = p.y + ny * (0.3f + 3.0f * out * out) + GameClientRandomValueReal(-0.8f, 0.8f) * holeR;
					const Real sz = (GameClientRandomValueReal(0.0f, 1.0f) < 0.4f ? GameClientRandomValueReal(0.6f, 1.2f) : GameClientRandomValueReal(1.6f, 3.6f))	// fine skirt + lumps
						* (1.2f - 0.5f * out) * (wc >= WC_HEAVY ? 1.4f : 1.0f);
					const Real shade = GameClientRandomValueReal(0.6f, 0.85f);	// dusty, in the wall's shade
					setColour(bs, shade, shade * 0.97f, shade * 0.92f);
					bs->m_startSize.setRange(sz, sz);
					bs->m_angleZ.setRange(0.0f, 6.28f);
					setVel(bs, 0.0f, 0.0f, 0.0f);
					const Coord3D q = { lx, ly, TheTerrainLogic->getGroundHeight(lx, ly) + 0.35f * sz };	// partly sunk in: a heap, not sprites on top
					bs->emitModern(q, q, 1);
				}
			}
		}
		++s_hits;
		if (s_log)
		{
			ICoord2D sp = { -1, -1 };
			if (TheTacticalView)
				TheTacticalView->worldToScreen(&p, &sp);
			fprintf(stderr, "[BLDGDMG] hit %s class %d dmg %.0f r %.1f at (%.0f, %.0f, %.0f) n (%.2f %.2f %.2f) screen %d %d of %d %d holes %d chips %d chunks %d\n",
				obj->getTemplate()->getName().str(), (int)wc, h.damage, holeR, p.x, p.y, p.z, nrm.X, nrm.Y, nrm.Z, sp.x, sp.y,
				TheDisplay ? TheDisplay->getWidth() : 0, TheDisplay ? TheDisplay->getHeight() : 0, s_marks[h.victim].n, s_marks[h.victim].chips, (int)s_chunks.size());
		}
	}

	void onStructureHit(const Coord3D *pos, const Object *victim, const Object *source, Real damage, Int damageType, Real radius)
	{
		if (pos == nullptr || victim == nullptr || s_pending.size() >= 64)
			return;
		if (s_log && !kinetic((DamageType)damageType))
			fprintf(stderr, "[BLDGDMG] ignored damage type %d on %s\n", (int)damageType, victim->getTemplate()->getName().str());
		if (!kinetic((DamageType)damageType))
			return;
		PendingHit h;
		h.victim = victim->getID();
		h.pos = *pos;
		h.haveFrom = source != nullptr && source != victim;
		if (h.haveFrom)
			h.from = *source->getPosition();
		h.damage = damage;
		h.type = damageType;
		h.radius = radius;
		h.exact = W3DBuildingDamage::s_devExactHit;
		// bullets of one burst: one chip per frame and building is enough
		if (h.type == DAMAGE_SMALL_ARMS || h.type == DAMAGE_GATTLING || h.type == DAMAGE_COMANCHE_VULCAN)
			for (const PendingHit &o : s_pending)
				if (o.victim == h.victim && (o.type == h.type))
					return;
		s_pending.push_back(h);
	}

	/// which models a structure shows now (their names: the render objects come and go with animations)
	UnsignedInt modelKey(RenderObjClass *const *ros, Int n)
	{
		UnsignedInt h = 2166136261u;
		for (Int i = 0; i < n; ++i)
		{
			for (const char *c = ros[i]->Get_Name(); c && *c; ++c)
				h = (h ^ (UnsignedInt)(unsigned char)*c) * 16777619u;
			h = (h ^ 0x2fu) * 16777619u;
		}
		return h | 1u;
	}

	/// the wall of the current model that takes over a mark made at local lp on a wall facing ln: straight behind or in front of the
	/// old spot, else the nearest spot around it. The nearest wall wins, not the first one along the ray.
	Bool wallNear(Drawable *d, const Vector3 &lp, const Vector3 &ln, Real rad, Vector3 &outP, Vector3 &outN)
	{
		const Matrix3D &tm = *d->getTransformMatrix();
		Vector3 c, n, a, b;
		Matrix3D::Transform_Vector(tm, lp, &c);
		Matrix3D::Rotate_Vector(tm, ln, &n);
		Vector3::Cross_Product(fabs(n.Z) < 0.9f ? Vector3(0.0f, 0.0f, 1.0f) : Vector3(1.0f, 0.0f, 0.0f), n, &a);
		a.Normalize();
		Vector3::Cross_Product(n, a, &b);
		const Real step = std::min(3.5f, std::max(2.0f, rad)), reach = 14.0f;	// at most 14 units along the wall
		for (Int ring = 0; ring < 5; ++ring)
		{
			Real best = 1.0e30f;
			const Int spots = ring == 0 ? 1 : 8;
			for (Int k = 0; k < spots; ++k)
			{
				const Real an = (Real)k * 0.7854f + (Real)ring * 0.39f, off = (Real)ring * step;
				const Vector3 q = c + a * (cosf(an) * off) + b * (sinf(an) * off);
				Real from = reach;
				for (Int layer = 0; layer < 4 && from > -reach; ++layer)
				{
					Vector3 p, hn;
					Bool shows = false;
					if (!castOnModel(d, q + n * from, q - n * reach, p, hn, shows))
						break;
					const Real at = Vector3::Dot_Product(p - q, n);
					if (shows && Vector3::Dot_Product(hn, n) > 0.5f && fabs(at) < best
						&& p.Z > TheTerrainLogic->getGroundHeight(p.X, p.Y) + 1.0f)
					{
						best = fabs(at);
						Matrix3D inv;
						tm.Get_Orthogonal_Inverse(inv);
						Matrix3D::Transform_Vector(inv, p, &outP);
						Matrix3D::Rotate_Vector(inv, hn, &outN);
					}
					from = at - 0.3f;
				}
			}
			if (best < 1.0e29f)
				return true;
		}
		return false;
	}

	/// an opening moves a little (or shrinks) to where the ragged damaged wall can still hold it
	void keepOpening(Drawable *d, Marks &m, Int i)
	{
		const Matrix3D &tm = *d->getTransformMatrix();
		Matrix3D inv;
		tm.Get_Orthogonal_Inverse(inv);
		Vector3 c, n, a, b;
		Matrix3D::Transform_Vector(tm, m.pos[i], &c);
		Matrix3D::Rotate_Vector(tm, m.nrm[i], &n);
		Vector3::Cross_Product(fabs(n.Z) < 0.9f ? Vector3(0.0f, 0.0f, 1.0f) : Vector3(1.0f, 0.0f, 0.0f), n, &a);
		a.Normalize();
		Vector3::Cross_Product(n, a, &b);
		static const Real SCALE[3] = { 1.0f, 0.8f, 0.62f };
		for (Real scale : SCALE)
		{
			const Real rad = m.homeRad[i] * scale;
			if (rad < 1.9f)
				break;
			for (Int k = 0; k < 17; ++k)
			{
				const Real off = k == 0 ? 0.0f : (k < 9 ? 0.6f : 1.3f) * m.homeRad[i], an = (Real)k * 0.7854f;
				const Vector3 q = c + a * (cosf(an) * off) + b * (sinf(an) * off);
				Vector3 p, hn;
				Bool shows = false;
				if (!castOnModel(d, q + n * 3.0f, q - n * 3.0f, p, hn, shows) || !shows || Vector3::Dot_Product(hn, n) < 0.5f)
					continue;
				if (p.Z < TheTerrainLogic->getGroundHeight(p.X, p.Y) + 1.0f || wallAround(d, p, hn, rad) < 9)
					continue;
				Matrix3D::Transform_Vector(inv, p, &m.pos[i]);
				Matrix3D::Rotate_Vector(inv, hn, &m.nrm[i]);
				m.rad[i] = rad;
				return;
			}
		}
	}

	/// the structure changed its model: put its marks on the new one, as far as this frame's time allows (a ray cast on a big
	/// model is slow; all marks at once took up to 19 ms). A mark without a wall is kept but not drawn.
	void replaceMarks(Drawable *d, Marks &m, double &budgetMs)
	{
		// a ruin has no walls left to carry them
		const ModelConditionFlags &state = d->getModelConditionFlags();
		const Bool ruin = state.test(MODELCONDITION_RUBBLE) || state.test(MODELCONDITION_POST_COLLAPSE);
		const auto t0 = std::chrono::steady_clock::now();
		double used = 0.0;
		while (used < budgetMs && (m.nextHole < m.n || m.nextChipMove < m.chips))
		{
			if (m.nextHole < m.n)
			{
				const Int i = m.nextHole++;
				m.rad[i] = m.homeRad[i];
				m.gone[i] = ruin || !wallNear(d, m.home[i], m.homeN[i], m.rad[i], m.pos[i], m.nrm[i]);
				if (m.homeCut[i] && !m.gone[i] && GraphicsMaster::userModern(TheGlobalData->m_modernWallBreach))
				{
					keepOpening(d, m, i);
					++m.openings;
				}
				m.cut[i] = false;		// cut again for the new wall and what is behind it
				m.cutRad[i] = -1.0f;
				m.lost += m.gone[i] ? 1 : 0;
			}
			else
			{
				const Int i = m.nextChipMove++;
				Vector3 n;
				m.chipGone[i] = ruin || !wallNear(d, m.chipHome[i], m.chipHomeN[i], m.chipRad[i], m.chipPos[i], n);
			}
			used = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
		}
		budgetMs -= used;
		m.spent += used;
		if (m.nextHole < m.n || m.nextChipMove < m.chips)
			return;
		m.moving = false;
		Int lostChips = 0;
		for (Int i = 0; i < m.chips; ++i)
			lostChips += m.chipGone[i] ? 1 : 0;
		if (s_log)
			fprintf(stderr, "[BLDGDMG] %s new model: %d holes (%d without a wall), %d chips (%d without), %d openings, %.1f ms\n",
				d->getTemplate()->getName().str(), m.n, m.lost, m.chips, lostChips, m.openings, m.spent);
		for (Int i = 0; s_log > 1 && i < m.n; ++i)
		{
			Vector3 was, now, n, hit, hn;
			Matrix3D::Transform_Vector(*d->getTransformMatrix(), m.home[i], &was);
			Matrix3D::Transform_Vector(*d->getTransformMatrix(), m.pos[i], &now);
			Matrix3D::Rotate_Vector(*d->getTransformMatrix(), m.nrm[i], &n);
			Bool shows = false;
			const Vector3 eye(s_eye.x, s_eye.y, s_eye.z);
			const Bool open = castOnModel(d, eye, now + n * 0.3f, hit, hn, shows) == FALSE;
			fprintf(stderr, "[BLDGDMG]  hole %d gone %d moved %.1f (%.0f %.0f %.0f) n %.2f %.2f %.2f facing camera %d open %d\n", i, (int)m.gone[i],
				(now - was).Length(), now.X, now.Y, now.Z, n.X, n.Y, n.Z, (int)(Vector3::Dot_Product(eye - now, n) > 0.0f), (int)open);
		}
	}

	void removeHole(Marks &m, Int at)
	{
		for (Int i = at; i + 1 < m.n; ++i)
		{
			m.pos[i] = m.pos[i + 1]; m.nrm[i] = m.nrm[i + 1]; m.rad[i] = m.rad[i + 1]; m.scorch[i] = m.scorch[i + 1];
			m.cut[i] = m.cut[i + 1]; m.cutRad[i] = m.cutRad[i + 1]; m.cutPos[i] = m.cutPos[i + 1];
			m.room[i].swap(m.room[i + 1]);
			m.home[i] = m.home[i + 1]; m.homeN[i] = m.homeN[i + 1]; m.homeRad[i] = m.homeRad[i + 1]; m.gone[i] = m.gone[i + 1]; m.homeCut[i] = m.homeCut[i + 1];
		}
		if (m.nextHole > at)
			--m.nextHole;
		--m.n;
		m.room[m.n].clear();
		m.cut[m.n] = false;
	}

	/// repair closes the marks one by one, the oldest first; a building at full health has none left
	void repairMarks(const Object *obj, Marks &m)
	{
		const BodyModuleInterface *body = obj->getBodyModule();
		if (body == nullptr)
			return;
		const Real health = body->getHealth(), full = body->getMaxHealth();
		if ((m.lowHoles == 0 && m.lowChips == 0) || health < m.lowHealth)
		{
			m.lowHealth = health;
			m.lowHoles = m.n;
			m.lowChips = m.chips;
			return;
		}
		if (health <= m.lowHealth || full - m.lowHealth < 1.0f)
			return;
		const Real left = std::max(0.0f, (full - health) / (full - m.lowHealth));
		const Int holes = (Int)ceilf((Real)m.lowHoles * left - 0.001f), chips = (Int)ceilf((Real)m.lowChips * left - 0.001f);
		while (m.n > holes)
			removeHole(m, 0);
		while (m.chips > chips)
		{
			// the ring buffer is full once chips == MAX_CHIPS: put the oldest first, then drop it
			if (m.chips == Marks::MAX_CHIPS && m.nextChip != 0)
			{
				const Int k = m.nextChip;
				std::rotate(m.chipPos, m.chipPos + k, m.chipPos + Marks::MAX_CHIPS);
				std::rotate(m.chipRad, m.chipRad + k, m.chipRad + Marks::MAX_CHIPS);
				std::rotate(m.chipHome, m.chipHome + k, m.chipHome + Marks::MAX_CHIPS);
				std::rotate(m.chipHomeN, m.chipHomeN + k, m.chipHomeN + Marks::MAX_CHIPS);
				std::rotate(m.chipGone, m.chipGone + k, m.chipGone + Marks::MAX_CHIPS);
			}
			for (Int i = 0; i + 1 < m.chips; ++i)
			{
				m.chipPos[i] = m.chipPos[i + 1]; m.chipRad[i] = m.chipRad[i + 1];
				m.chipHome[i] = m.chipHome[i + 1]; m.chipHomeN[i] = m.chipHomeN[i + 1]; m.chipGone[i] = m.chipGone[i + 1];
			}
			if (m.nextChipMove > 0)
				--m.nextChipMove;
			--m.chips;
			m.nextChip = m.chips;
		}
	}

	/// hand each structure's holes, in world space this frame, to its render objects
	void publishMarks(Bool clearAll, Bool hideAll = FALSE)
	{
		W3DWallBreach::beginFrame();
		double budgetMs = 1.5;	// putting marks on changed models, all structures together
		for (auto it = s_marks.begin(); it != s_marks.end();)
		{
			Object *obj = TheGameLogic ? TheGameLogic->findObjectByID(it->first) : nullptr;
			Drawable *d = obj ? obj->getDrawable() : nullptr;
			if (d == nullptr)
			{
				it = s_marks.erase(it);	// its render objects went with it
				continue;
			}
			RenderObjClass *ros[MAX_RENDER_OBJECTS];
			const Int nro = renderObjects(d, ros);
			if (clearAll || hideAll)
			{
				for (Int i = 0; i < nro; ++i)
					ros[i]->Set_Holes(nullptr, 0, nullptr, 0);
				++it;
				continue;
			}
			Marks &m = it->second;
			const Matrix3D &tm = *d->getTransformMatrix();
			repairMarks(obj, m);
			const UnsignedInt model = nro > 0 ? modelKey(ros, nro) : m.model;
			if (model != m.model)
			{
				if (m.model != 0)
				{
					m.moving = true;
					m.nextHole = m.nextChipMove = m.lost = m.openings = 0;
					m.spent = 0.0;
				}
				m.model = model;
			}
			if (m.moving && budgetMs > 0.0)
				replaceMarks(d, m, budgetMs);
			const Bool breach = TheGlobalData->isModernWallBreach();	// GeneralsX @feature dhaap 24/12/2026
			const Bool seen = breach && !d->isDrawableEffectivelyHidden() && !hiddenByFog(obj);
			for (Int i = 0; i < m.n; ++i)
			{
				Vector3 wp, wn;
				Matrix3D::Transform_Vector(tm, m.pos[i], &wp);
				Matrix3D::Rotate_Vector(tm, m.nrm[i], &wn);
				float *f = m.world + i * 8;
				if (m.gone[i])
				{
					f[0] = f[1] = f[2] = -1.0e5f;	// no wall for it on this model
					f[3] = 1.0f; f[4] = f[5] = f[7] = 0.0f; f[6] = 1.0f;
					continue;
				}
				f[0] = wp.X; f[1] = wp.Y; f[2] = wp.Z; f[3] = m.rad[i];
				f[4] = wn.X; f[5] = wn.Y; f[6] = wn.Z; f[7] = m.scorch[i];
				if (breach)
				{
					if (m.cutRad[i] != m.rad[i] || (m.cutPos[i] - m.pos[i]).Length2() > 0.0001f)
						prepareCut(d, m, i);
					if (m.cut[i])
					{
						f[7] += 2.0f;	// MeshLitMatCommon HOLE_CUT
						if (seen)
							W3DWallBreach::submit(&m.room[i], tm, wp, wn, m.rad[i]);
					}
				}
			}
			for (Int i = 0; i < m.chips; ++i)
			{
				Vector3 wp;
				Matrix3D::Transform_Vector(tm, m.chipPos[i], &wp);
				float *f = m.chipWorld + i * 4;
				f[0] = wp.X; f[1] = wp.Y; f[2] = wp.Z; f[3] = m.chipRad[i];
				if (m.chipGone[i])
					f[0] = f[1] = f[2] = -1.0e5f;	// no wall for it on this model
			}
			for (Int i = 0; i < nro; ++i)
				ros[i]->Set_Holes(m.world, m.n, m.chipWorld, m.chips);
			++it;
		}
		if (clearAll)
			s_marks.clear();
	}

	void stepChunks(UnsignedInt frame)
	{
		ParticleSystem *cs = nullptr;
		for (size_t i = 0; i < s_chunks.size();)
		{
			Chunk &k = s_chunks[i];
			if (frame < k.landFrame)
			{
				++i;
				continue;
			}
			if (cs == nullptr)
				cs = system(s_chunkSys, 0);
			const Real speed = sqrtf(k.vx * k.vx + k.vy * k.vy + k.vz * k.vz);
			if (k.stage == 0 && speed > 0.25f && cs)
			{
				// big pieces kick up a little dust where they hit
				if (k.size > 1.3f)
					if (ParticleSystem *ks = system(s_kickSys, 4))
					{
						setColour(ks, k.r * 1.2f, k.g * 1.15f, k.b * 1.08f);
						ks->m_startSize.setRange(1.6f * k.size, 2.6f * k.size);
						setVel(ks, k.vx * 0.2f, k.vy * 0.2f, 0.05f);
						const Coord3D p = { k.x, k.y, k.z + 0.4f };
						ks->emitModern(p, p, 1);
					}
				// one bounce: lose most of the speed, tumble on
				k.vx *= GameClientRandomValueReal(0.25f, 0.45f);
				k.vy *= GameClientRandomValueReal(0.25f, 0.45f);
				k.vz = -k.vz * GameClientRandomValueReal(0.18f, 0.3f);
				k.z += 0.05f;
				k.spin *= 0.6f;
				k.stage = 1;
				throwChunk(cs, k, frame);
				++i;
				continue;
			}
			// settle: lie still on the ground, fade later
			if (ParticleSystem *rs = system(s_restSys, 1))
			{
				rs->m_lifetime.setRange(380.0f, 440.0f);
				rs->m_startSize.setRange(k.size, k.size);
				rs->m_angleZ.setRange(k.angle, k.angle);
				setColour(rs, k.r * 0.92f, k.g * 0.92f, k.b * 0.92f);
				setVel(rs, 0.0f, 0.0f, 0.0f);
				// a camera-facing sprite on the ground is half buried and the soft fade eats the rest: lift it clear
				const Coord3D p = { k.x, k.y, k.z + 0.6f * k.size };
				rs->emitModern(p, p, 1);
			}
			s_chunks[i] = s_chunks.back();
			s_chunks.pop_back();
		}
	}

	void stepTrickles()
	{
		ParticleSystem *gs = nullptr;
		for (size_t i = 0; i < s_trickles.size();)
		{
			Trickle &t = s_trickles[i];
			if (--t.framesLeft < 0)
			{
				s_trickles[i] = s_trickles.back();
				s_trickles.pop_back();
				continue;
			}
			if (gs == nullptr)
				gs = system(s_gritSys, 3);
			if (gs && (t.framesLeft & 1) == 0)
			{
				const Real shade = 0.58f;
				setColour(gs, shade * 1.05f, shade, shade * 0.92f);
				gs->m_startSize.setRange(1.2f * t.scale, 2.6f * t.scale);
				setVel(gs, t.nx * GameClientRandomValueReal(0.05f, 0.25f), t.ny * GameClientRandomValueReal(0.05f, 0.25f), -0.05f);
				const Coord3D p = { t.pos.x + t.nx * 0.8f + GameClientRandomValueReal(-1.2f, 1.2f), t.pos.y + t.ny * 0.8f + GameClientRandomValueReal(-1.2f, 1.2f), t.pos.z - 1.0f };
				gs->emitModern(p, p, 1);
			}
			++i;
		}
	}
}

Bool W3DBuildingDamage::s_devExactHit = false;

void W3DBuildingDamage::reset()
{
	// the particle manager drops its systems and the game client its drawables with the map
	s_chunkSys = s_restSys = s_dustSys = s_gritSys = s_kickSys = s_baseSys = INVALID_PARTICLE_SYSTEM_ID;
	s_pending.clear();
	W3DWallBreach::beginFrame();	// its rooms live in s_marks
	W3DVoxelDestruction::reset();	// GeneralsX @feature dhaap 27/12/2026 ModernVoxelDestruction
	s_marks.clear();
	s_chunks.clear();
	s_trickles.clear();
	s_looked = false;
	s_template = nullptr;
}

void W3DBuildingDamage::update(CameraClass *camera)
{
	// GeneralsX @feature dhaap 24/12/2026 GraphicsMaster: hits are recorded and marks kept under the classic view (not drawn)
	if (TheGlobalData == nullptr || !GraphicsMaster::userModern(TheGlobalData->m_modernBuildingDamage) || TheGlobalData->m_headless || TheGameClient == nullptr
		|| TheGameLogic == nullptr || TheParticleSystemManager == nullptr || TheTerrainLogic == nullptr || camera == nullptr)
	{
		GameClient::s_structureHitHook = nullptr;
		W3DVoxelDestruction::clear();	// GeneralsX @feature dhaap 27/12/2026 ModernVoxelDestruction
		if (!s_marks.empty() || !s_chunks.empty() || !s_pending.empty())
		{
			publishMarks(TRUE);
			dropSys(s_chunkSys); dropSys(s_restSys); dropSys(s_dustSys); dropSys(s_gritSys); dropSys(s_kickSys); dropSys(s_baseSys);
			s_pending.clear();
			s_chunks.clear();
			s_trickles.clear();
		}
		return;
	}
	readEnv();
	GameClient::s_structureHitHook = &onStructureHit;
	if (!s_looked)
	{
		s_looked = true;
		s_template = TheParticleSystemManager->findTemplate("TechnicalDust");
		if (s_template == nullptr)
			s_template = TheParticleSystemManager->findTemplate("RocketBuggyDust");
	}
	{
		const Vector3 e = camera->Get_Position();
		s_eye.x = e.X; s_eye.y = e.Y; s_eye.z = e.Z;
	}
	const UnsignedInt frame = TheGameLogic->getFrame();
	if (frame != s_lastFrame)
	{
		s_lastFrame = frame;
		Int done = 0;
		for (const PendingHit &h : s_pending)
			if (done++ < 12)
				hitResponse(h, frame);
		s_pending.clear();
		stepChunks(frame);
		// GeneralsX @feature dhaap 27/12/2026 ModernVoxelDestruction: a puff of dust where a big piece of debris comes down
		{
			W3DVoxelDestruction::Piece hits[24];
			const Int n = W3DVoxelDestruction::takeImpacts(hits, 24);
			ParticleSystem *ks = n > 0 ? system(s_kickSys, 4) : nullptr;
			for (Int i = 0; ks != nullptr && i < n; ++i)
			{
				setColour(ks, 0.7f, 0.66f, 0.6f);
				ks->m_startSize.setRange(1.6f * hits[i].size, 2.8f * hits[i].size);
				setVel(ks, GameClientRandomValueReal(-0.04f, 0.04f), GameClientRandomValueReal(-0.04f, 0.04f), 0.05f);
				const Coord3D p = { hits[i].pos.X, hits[i].pos.Y, hits[i].pos.Z + 0.4f };
				ks->emitModern(p, p, 1);
			}
		}
		stepTrickles();
	}
	publishMarks(FALSE, GraphicsMaster::isClassic());
	// GeneralsX @feature dhaap 27/12/2026 ModernVoxelDestruction: switched off in the options while buildings are carved: they are whole again
	if (!W3DVoxelDestruction::enabled())
		W3DVoxelDestruction::clear();
	W3DVoxelDestruction::update(GraphicsMaster::isClassic());
}
