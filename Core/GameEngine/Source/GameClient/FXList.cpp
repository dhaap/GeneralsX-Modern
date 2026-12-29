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

////////////////////////////////////////////////////////////////////////////////
//																																						//
//  (c) 2001-2003 Electronic Arts Inc.																				//
//																																						//
////////////////////////////////////////////////////////////////////////////////

// FILE: FXList.cpp ///////////////////////////////////////////////////////////////////////////////
// Author: Steven Johnson, December 2001
// Desc:   FXList descriptions
///////////////////////////////////////////////////////////////////////////////////////////////////

// INCLUDES ///////////////////////////////////////////////////////////////////////////////////////
#include "PreRTS.h"	// This must go first in EVERY cpp file in the GameEngine

#include "GameClient/FXList.h"

#include "Common/DrawModule.h"
#include "Common/GameAudio.h"
#include "Common/GameUtility.h"
#include "Common/GlobalData.h"	// GeneralsX @feature dhaap 17/12/2026 ModernProjectiles
#include "Common/GraphicsMaster.h"
#include <algorithm>
#include "Common/INI.h"
#include "Common/Player.h"
#include "Common/PlayerList.h"
#include "Common/RandomValue.h"
#include "Common/ThingTemplate.h"
#include "Common/ThingFactory.h"

#include "GameLogic/Object.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/TerrainLogic.h"
#include "GameClient/Display.h"
#include "GameClient/GameClient.h"
#include "GameClient/Drawable.h"
#include "GameClient/ParticleSys.h"
#include "GameClient/Smudge.h"	// GeneralsX @feature dhaap 27/11/2026 ScreenDistortion nugget
#include "GameLogic/PartitionManager.h"

///////////////////////////////////////////////////////////////////////////////////////////////////
// PUBLIC DATA ////////////////////////////////////////////////////////////////////////////////////
///////////////////////////////////////////////////////////////////////////////////////////////////


FXListStore *TheFXListStore = nullptr;					///< the FXList store definition

//-------------------------------------------------------------------------------------------------
static void adjustVector(Coord3D *vec, const Matrix3D* mtx)
{
	if (mtx)
	{
		Vector3 vectmp;
		vectmp.X = vec->x;
		vectmp.Y = vec->y;
		vectmp.Z = vec->z;
		vectmp = mtx->Rotate_Vector(vectmp);
		vec->x = vectmp.X;
		vec->y = vectmp.Y;
		vec->z = vectmp.Z;
	}
}

///////////////////////////////////////////////////////////////////////////////////////////////////
// PRIVATE CLASSES ///////////////////////////////////////////////////////////////////////////////////
///////////////////////////////////////////////////////////////////////////////////////////////////

//-------------------------------------------------------------------------------------------------
void FXNugget::doFXObj(const Object* primary, const Object* secondary) const
{
	const Coord3D* p = primary ? primary->getPosition() : nullptr;
	const Matrix3D* mtx = primary ? primary->getTransformMatrix() : nullptr;
	const Real speed = 0.0f;	// yes, that's right -- NOT the object's speed.
	const Coord3D* s = secondary ? secondary->getPosition() : nullptr;
	doFXPos(p, mtx, speed, s);
}

//-------------------------------------------------------------------------------------------------
// GeneralsX @feature dhaap 28/12/2026 dev: GX_FXLIST_LOG=1 prints every light, shake and scorch an FX list makes
static Bool logsFX()
{
	static const Bool s_on = getenv("GX_FXLIST_LOG") != nullptr;
	return s_on;
}

//-------------------------------------------------------------------------------------------------
class SoundFXNugget : public FXNugget
{
	MEMORY_POOL_GLUE_WITH_USERLOOKUP_CREATE(SoundFXNugget, "SoundFXNugget")

public:

	virtual Bool runsInBothViews() const override { return TRUE; }

	virtual void doFXPos(const Coord3D *primary, const Matrix3D* /*primaryMtx*/, const Real /*primarySpeed*/, const Coord3D * /*secondary*/, const Real /*overrideRadius*/ ) const override
	{
		AudioEventRTS sound(m_soundName);

		if (primary)
		{
			sound.setPosition(primary);
		}

		TheAudio->addAudioEvent(&sound);
	}

	virtual void doFXObj(const Object* primary, const Object* secondary = nullptr) const override
	{
		AudioEventRTS sound(m_soundName);
		if (primary)
		{
			sound.setPlayerIndex(primary->getControllingPlayer()->getPlayerIndex());
			sound.setPosition(primary->getPosition());
		}

		TheAudio->addAudioEvent(&sound);
	}


	static void parse(INI *ini, void *instance, void* /*store*/, const void* /*userData*/)
	{
		static const FieldParse myFieldParse[] =
		{
			{ "Name",									INI::parseAsciiString,	nullptr, offsetof( SoundFXNugget, m_soundName ) },
			{ nullptr, nullptr, nullptr, 0 }
		};

		SoundFXNugget* nugget = newInstance(SoundFXNugget);
		ini->initFromINI(nugget, myFieldParse);
		((FXList*)instance)->addFXNugget(nugget);
	}

private:
	AsciiString		m_soundName;
};
EMPTY_DTOR(SoundFXNugget)

//-------------------------------------------------------------------------------------------------
static Real calcDist(const Coord3D& src, const Coord3D& dst)
{
  Real dx = dst.x - src.x;
  Real dy = dst.y - src.y;
  Real dz = dst.z - src.z;
  return sqrt(dx*dx + dy*dy + dz*dz);
}

//-------------------------------------------------------------------------------------------------
class TracerFXNugget : public FXNugget
{
	MEMORY_POOL_GLUE_WITH_USERLOOKUP_CREATE(TracerFXNugget, "TracerFXNugget")
public:

	TracerFXNugget()
	{
		m_tracerName.set("GenericTracer");
    m_boneName.clear();
    m_speed = 0.0f; // means "use passed-in speed"
    m_decayAt = 1.0f;
		m_length = 10.0f;
		m_width = 1.0f;
		m_color.red = m_color.green = m_color.blue = 1.0f;
		m_probability = 1.0f;
	}

	virtual void doFXPos(const Coord3D *primary, const Matrix3D* primaryMtx, const Real primarySpeed, const Coord3D *secondary, const Real /*overrideRadius*/ ) const override
	{
		// GeneralsX @feature dhaap 17/12/2026 ModernProjectiles: real belts carry a tracer every 3rd-5th round, not every other one
		// (the same single client random draw, so the client RNG sequence is unchanged)
		const Bool red = m_color.red > 0.5f && m_color.green < 0.25f && m_color.blue < 0.25f;	// GeneralsX @bugfix dhaap 25/12/2026 heroic red: as many as stock
		const Real probability = TheGlobalData->isModernProjectiles() && !red ? std::min(m_probability, 0.45f) : m_probability;
		if (probability <= GameClientRandomValueReal(0, 1))
			return;

		if (primary && secondary)
		{
			Drawable *tracer = TheThingFactory->newDrawable(TheThingFactory->findTemplate(m_tracerName));
			if(!tracer)
				return;

			//Kris -- Redid this section Sept 18, 2002
			//Calculate tracer orientations to face from primary to secondary position. This
			//should be the direction that the projectile is being fired towards. It doesn't make
			//sense that the old stuff made use of the muzzle fx bone orientation (because it's a
			//subobject). It had other problems because of elevation variations the tracers would
			//stay on the ground.
			//tracer->setTransformMatrix(primaryMtx);
			Matrix3D tracerMtx;
			Vector3 pos( primary->x, primary->y, primary->z );
			Vector3 dir( secondary->x - primary->x, secondary->y - primary->y, secondary->z - primary->z );
			dir.Normalize(); //This is fantastically crucial for calling buildTransformMatrix!!!!!
			tracerMtx.buildTransformMatrix( pos, dir );
			tracer->setTransformMatrix( &tracerMtx );
			tracer->setPosition(primary);

			Real speed = m_speed;
			if (speed == 0.0f)
			{
				speed = primarySpeed;
			}

			TracerDrawInterface* tdi = nullptr;
			for (DrawModule** d = tracer->getDrawModules(); *d; ++d)
			{
				if ((tdi = (*d)->getTracerDrawInterface()) != nullptr)
				{
					tdi->setTracerParms(speed, m_length, m_width, m_color, 1.0f);
				}
			}

			// estimate how long it will take us to get to the destination
			Real dist = calcDist(*primary, *secondary) - m_length;
			Real frames = (dist >= 0.0f && speed >= 0.0f) ? (dist / speed) : 1;
			Int framesAdjusted = REAL_TO_INT_CEIL(frames * m_decayAt);
			tracer->setExpirationDate(TheGameLogic->getFrame() + framesAdjusted);
		}
		else
		{
			DEBUG_CRASH(("You must have a primary and secondary source for this effect"));
		}
	}

	static void parse(INI *ini, void *instance, void* /*store*/, const void* /*userData*/)
	{
		static const FieldParse myFieldParse[] =
		{
			{ "TracerName",			INI::parseAsciiString,			nullptr, offsetof( TracerFXNugget, m_tracerName ) },
			{ "BoneName",				INI::parseAsciiString,			nullptr, offsetof( TracerFXNugget, m_boneName ) },
      { "Speed",          INI::parseVelocityReal,     nullptr, offsetof( TracerFXNugget, m_speed ) },
      { "DecayAt",        INI::parseReal,             nullptr, offsetof( TracerFXNugget, m_decayAt ) },
      { "Length",					INI::parseReal,             nullptr, offsetof( TracerFXNugget, m_length ) },
      { "Width",					INI::parseReal,             nullptr, offsetof( TracerFXNugget, m_width ) },
      { "Color",					INI::parseRGBColor,					nullptr, offsetof( TracerFXNugget, m_color ) },
      { "Probability",		INI::parseReal,             nullptr, offsetof( TracerFXNugget, m_probability ) },
			{ nullptr, nullptr, nullptr, 0 }
		};

		TracerFXNugget* nugget = newInstance( TracerFXNugget );
		ini->initFromINI(nugget, myFieldParse);
		((FXList*)instance)->addFXNugget(nugget);
	}

private:
	AsciiString			m_tracerName;
  AsciiString     m_boneName;
  Real            m_speed;
  Real            m_decayAt;
	Real						m_length;
	Real						m_width;
	RGBColor				m_color;
	Real						m_probability;
};
EMPTY_DTOR(TracerFXNugget)

//-------------------------------------------------------------------------------------------------
class RayEffectFXNugget : public FXNugget
{
	MEMORY_POOL_GLUE_WITH_USERLOOKUP_CREATE(RayEffectFXNugget, "RayEffectFXNugget")
public:

	RayEffectFXNugget()
	{
		m_templateName.clear();
		m_primaryOffset.x = m_primaryOffset.y = m_primaryOffset.z = 0;
		m_secondaryOffset.x = m_secondaryOffset.y = m_secondaryOffset.z = 0;
	}

	virtual void doFXPos(const Coord3D *primary, const Matrix3D* /*primaryMtx*/, const Real /*primarySpeed*/, const Coord3D * secondary, const Real /*overrideRadius*/ ) const override
	{
		const ThingTemplate* tmpl = TheThingFactory->findTemplate(m_templateName);
		DEBUG_ASSERTCRASH(tmpl, ("RayEffect %s not found",m_templateName.str()));
		if (primary && secondary && tmpl)
		{
			Coord3D sourcePos = *primary;
			sourcePos.x += m_primaryOffset.x;
			sourcePos.y += m_primaryOffset.y;
			sourcePos.z += m_primaryOffset.z;

			Coord3D targetPos = *secondary;
			targetPos.x += m_secondaryOffset.x;
			targetPos.y += m_secondaryOffset.y;
			targetPos.z += m_secondaryOffset.z;

			TheGameClient->createRayEffectByTemplate(&sourcePos, &targetPos, tmpl);
		}
		else
		{
			DEBUG_CRASH(("You must have a primary AND secondary source for this effect"));
		}
	}

	static void parse(INI *ini, void *instance, void* /*store*/, const void* /*userData*/)
	{
		static const FieldParse myFieldParse[] =
		{
			{ "Name",									INI::parseAsciiString,			nullptr, offsetof( RayEffectFXNugget, m_templateName ) },
			{ "PrimaryOffset",				INI::parseCoord3D,					nullptr, offsetof( RayEffectFXNugget, m_primaryOffset ) },
			{ "SecondaryOffset",			INI::parseCoord3D,					nullptr, offsetof( RayEffectFXNugget, m_secondaryOffset ) },
			{ nullptr, nullptr, nullptr, 0 }
		};

		RayEffectFXNugget* nugget = newInstance( RayEffectFXNugget );
		ini->initFromINI(nugget, myFieldParse);
		((FXList*)instance)->addFXNugget(nugget);
	}

private:
	AsciiString			m_templateName;
	Coord3D					m_primaryOffset;
	Coord3D					m_secondaryOffset;
};
EMPTY_DTOR(RayEffectFXNugget)

//-------------------------------------------------------------------------------------------------
// GeneralsX @feature dhaap 30/11/2026 ModernExplosionPunch: a LightPulse big enough to be a blast also starts a short
// shockwave ring sized from the light radius, unless its FXList starts its own ScreenDistortion at the same spot
// (W3DSmudgeManager::addScreenDistortion keeps one ring per blast). Client visuals only.
// GeneralsX @bugfix dhaap 30/11/2026 Only large blasts get the automatic ring. FXListGeneralsX gives every ordinary
// impact and vehicle death (tank shells, rocket/missile hits, infantry rockets) a radius 85 LightPulse, so the old 60
// threshold drew a doughnut around every small hit. Radius >= 100 keeps howitzers, bombs, SCUD/Tomahawk-class
// detonations and structure deaths; the ring is weaker for the smaller of those (strength grows with the radius).
static Bool s_nukeDone = FALSE;	// GeneralsX @feature dhaap 25/12/2026 ModernNuke: the list being run is drawn by W3DNukeFX
static Bool s_fuelAirDone = FALSE;	// GeneralsX @feature dhaap 27/12/2026 ModernFireballs: the list being run is a fuel-air bomb drawn by W3DNukeFX (its own particles and lights)

static void addLightPulseShockwave(const Coord3D *pos, Real lightRadius)
{
	const Real MIN_LIGHT_RADIUS = 100.0f;
	if (!pos || lightRadius < MIN_LIGHT_RADIUS)
		return;
	if (!TheGlobalData || !TheGlobalData->m_shockwaveDistortion || !TheGlobalData->isModernExplosionPunch() || TheGlobalData->m_headless)
		return;
	if (!TheSmudgeManager || !TheSmudgeManager->getHardwareSupport())
		return;

	ScreenDistortionInfo info;
	info.m_radius = lightRadius * 0.85f;
	info.m_pullTimeMs = 0;	// no inward pull: it lensed the flash core into a hard-edged disc
	info.m_waveTimeMs = 550;
	info.m_pullStrength = 0.0f;
	// 0.035 at radius 100 up to 0.055 from radius 220 (was a flat 0.07)
	Real size = (lightRadius - MIN_LIGHT_RADIUS) / 120.0f;
	if (size > 1.0f)
		size = 1.0f;
	info.m_waveStrength = 0.035f + 0.02f * size;
	info.m_waveWidth = 0.16f;
	info.m_automatic = true;
	TheSmudgeManager->addScreenDistortion(Vector3(pos->x, pos->y, pos->z), info);
}

class LightPulseFXNugget : public FXNugget
{
	MEMORY_POOL_GLUE_WITH_USERLOOKUP_CREATE(LightPulseFXNugget, "LightPulseFXNugget")
public:

	LightPulseFXNugget() : m_radius(0), m_increaseFrames(0), m_decreaseFrames(0), m_boundingCirclePct(0)
	{
		m_color.red = m_color.green = m_color.blue = 0;
	}

	virtual void doFXObj(const Object* primary, const Object* /*secondary*/) const override
	{
		// GeneralsX @feature fbraz3 08/10/2026 Explosion dynamic light toggle via INI/Options
		if (TheGlobalData && !TheGlobalData->isExplosionDynamicLights())
			return;

		if (primary && s_fuelAirDone)
			return;	// GeneralsX @feature dhaap 27/12/2026 see doFXPos
		if (primary)
		{
			Real radius = m_radius;

			if (m_boundingCirclePct > 0)
				radius = (primary->getGeometryInfo().getBoundingCircleRadius() * m_boundingCirclePct);

			if (logsFX())
				fprintf(stderr, "[FXLIST] light %.2f %.2f %.2f radius %.0f frames %u %u\n", m_color.red, m_color.green, m_color.blue, radius, m_increaseFrames, m_decreaseFrames);
			TheDisplay->createLightPulse(primary->getPosition(), &m_color, 1, radius, m_increaseFrames, m_decreaseFrames);
			addLightPulseShockwave(primary->getPosition(), radius);	// GeneralsX @feature dhaap 30/11/2026 ModernExplosionPunch
		}
		else
		{
			DEBUG_CRASH(("You must have a primary source for this effect"));
		}
	}

	virtual void doFXPos(const Coord3D *primary, const Matrix3D* /*primaryMtx*/, const Real /*primarySpeed*/, const Coord3D * /*secondary*/, const Real /*overrideRadius*/ ) const override
	{
		// GeneralsX @feature fbraz3 08/10/2026 Explosion dynamic light toggle via INI/Options
		if (TheGlobalData && !TheGlobalData->isExplosionDynamicLights())
			return;

		if (primary && s_fuelAirDone)
			return;	// GeneralsX @feature dhaap 27/12/2026 the fuel-air effect lights the ground itself: white flash, then the fire
		if (primary)
		{
			RGBColor color = m_color;
			if (TheGlobalData->isModernProjectiles() && m_radius <= 60.0f && m_color.red > 2.0f * m_color.green && m_color.red > 2.0f * m_color.blue)
			{
				// GeneralsX @bugfix dhaap 25/12/2026 heroic red: the light of each red shot painted the whole gun vehicle red
				color.red *= 0.4f; color.green *= 0.4f; color.blue *= 0.4f;
			}
			if (logsFX())
				fprintf(stderr, "[FXLIST] light %.2f %.2f %.2f radius %.0f frames %u %u\n", color.red, color.green, color.blue, m_radius, m_increaseFrames, m_decreaseFrames);
			TheDisplay->createLightPulse(primary, &color, 1, m_radius, m_increaseFrames, m_decreaseFrames);
			addLightPulseShockwave(primary, m_radius);	// GeneralsX @feature dhaap 30/11/2026 ModernExplosionPunch
		}
		else
		{
			DEBUG_CRASH(("You must have a primary source for this effect"));
		}
	}

	static void parse(INI *ini, void *instance, void* /*store*/, const void* /*userData*/)
	{
		static const FieldParse myFieldParse[] =
		{
			{ "Color",						INI::parseRGBColor,								nullptr, offsetof( LightPulseFXNugget, m_color ) },
			{ "Radius",						INI::parseReal,										nullptr, offsetof( LightPulseFXNugget, m_radius ) },
			{ "RadiusAsPercentOfObjectSize",		INI::parsePercentToReal,	nullptr, offsetof( LightPulseFXNugget, m_boundingCirclePct ) },
			{ "IncreaseTime",			INI::parseDurationUnsignedInt,	nullptr, offsetof( LightPulseFXNugget, m_increaseFrames ) },
			{ "DecreaseTime",			INI::parseDurationUnsignedInt,	nullptr, offsetof( LightPulseFXNugget, m_decreaseFrames ) },
			{ nullptr, nullptr, nullptr, 0 }
		};

		LightPulseFXNugget* nugget = newInstance( LightPulseFXNugget );
		ini->initFromINI(nugget, myFieldParse);
		((FXList*)instance)->addFXNugget(nugget);
	}

private:
	RGBColor			m_color;
	Real					m_radius;
	Real					m_boundingCirclePct;
	UnsignedInt		m_increaseFrames;
	UnsignedInt		m_decreaseFrames;
};
EMPTY_DTOR(LightPulseFXNugget)

//-------------------------------------------------------------------------------------------------

class ViewShakeFXNugget : public FXNugget
{
	MEMORY_POOL_GLUE_WITH_USERLOOKUP_CREATE(ViewShakeFXNugget, "ViewShakeFXNugget")
public:

	ViewShakeFXNugget() : m_shake(View::SHAKE_NORMAL)
	{
	}

	virtual void doFXPos(const Coord3D *primary, const Matrix3D* /*primaryMtx*/, const Real /*primarySpeed*/, const Coord3D * /*secondary*/, const Real /*overrideRadius*/ ) const override
	{
		if (primary)
		{
			if (logsFX())
				fprintf(stderr, "[FXLIST] shake %d\n", (Int)m_shake);
			if (TheTacticalView && !s_nukeDone)	// ModernNuke: W3DNukeFX plays it when the shock front arrives
				TheTacticalView->shake(primary, m_shake);
		}
		else
		{
			DEBUG_CRASH(("You must have a primary source for this effect"));
		}
	}

	static void parse(INI *ini, void *instance, void* /*store*/, const void* /*userData*/)
	{
		static const FieldParse myFieldParse[] =
		{
			{ "Type",				parseShakeType,								nullptr, offsetof( ViewShakeFXNugget, m_shake ) },
			{ nullptr, nullptr, nullptr, 0 }
		};

		ViewShakeFXNugget* nugget = newInstance( ViewShakeFXNugget );
		ini->initFromINI(nugget, myFieldParse);
		((FXList*)instance)->addFXNugget(nugget);
	}

protected:
	static void parseShakeType( INI* ini, void *instance, void *store, const void* /*userData*/ )
	{
		static const LookupListRec shakeTypeNames[] =
		{
			{ "SUBTLE", View::SHAKE_SUBTLE },
			{ "NORMAL", View::SHAKE_NORMAL },
			{ "STRONG", View::SHAKE_STRONG },
			{ "SEVERE", View::SHAKE_SEVERE },
			{ "CINE_EXTREME", View::SHAKE_CINE_EXTREME },
			{ "CINE_INSANE",  View::SHAKE_CINE_INSANE },
			{ nullptr, 0 }
		};
		static_assert(ARRAY_SIZE(shakeTypeNames) == View::SHAKE_COUNT + 1, "Incorrect array size");

		*(Int *)store = INI::scanLookupList(ini->getNextToken(), shakeTypeNames);
	}

private:
	View::CameraShakeType m_shake;
public:
	View::CameraShakeType getShake() const { return m_shake; }	// GeneralsX @feature dhaap 24/12/2026 ModernFireballs

};
EMPTY_DTOR(ViewShakeFXNugget)

//-------------------------------------------------------------------------------------------------
class TerrainScorchFXNugget : public FXNugget
{
	MEMORY_POOL_GLUE_WITH_USERLOOKUP_CREATE(TerrainScorchFXNugget, "TerrainScorchFXNugget")
public:

	TerrainScorchFXNugget() : m_scorch(-1), m_radius(0), m_stockRadius(-1.0f)
	{
	}

	virtual Bool runsInBothViews() const override { return TRUE; }
	Real getRadius() const { return m_radius; }
	void setStockRadius(Real radius) { m_stockRadius = radius; }

	virtual void doFXPos(const Coord3D *primary, const Matrix3D* /*primaryMtx*/, const Real /*primarySpeed*/, const Coord3D * /*secondary*/, const Real /*overrideRadius*/ ) const override
	{
		if (primary && s_fuelAirDone)
			return;	// GeneralsX @feature dhaap 27/12/2026 burnt ground from W3DNukeFX, not a crater 250 across
		if (primary)
		{
			Int scorch = m_scorch;
			if (scorch < 0)
			{
				scorch = GameClientRandomValue( SCORCH_1, SCORCH_4 );
			}
			if (logsFX())
				fprintf(stderr, "[FXLIST] scorch classic %.0f modern %.0f\n", m_stockRadius >= 0.0f ? m_stockRadius : m_radius, m_radius);
			GraphicsMaster::StockScorchRadius stock(m_stockRadius);	// GeneralsX @bugfix dhaap 28/12/2026 what the original list leaves (classic view)
			TheGameClient->addScorch(primary, m_radius, (Scorches)scorch);
		}
		else
		{
			DEBUG_CRASH(("You must have a primary source for this effect"));
		}
	}

	static void parse(INI *ini, void *instance, void* /*store*/, const void* /*userData*/)
	{
		static const FieldParse myFieldParse[] =
		{
			{ "Type",				parseScorchType,			nullptr, offsetof( TerrainScorchFXNugget, m_scorch ) },
			{ "Radius",			INI::parseReal,				nullptr, offsetof( TerrainScorchFXNugget, m_radius ) },
			{ nullptr, nullptr, nullptr, 0 }
		};

		TerrainScorchFXNugget* nugget = newInstance( TerrainScorchFXNugget );
		ini->initFromINI(nugget, myFieldParse);
		((FXList*)instance)->addFXNugget(nugget);
	}

protected:

	static void parseScorchType( INI* ini, void *instance, void *store, const void* /*userData*/ )
	{
		static const LookupListRec scorchTypeNames[] =
		{
			{ "SCORCH_1",				SCORCH_1 },
			{ "SCORCH_2",				SCORCH_2 },
			{ "SCORCH_3",				SCORCH_3 },
			{ "SCORCH_4",				SCORCH_4 },
			{ "SHADOW_SCORCH",	SHADOW_SCORCH },
			{ "RANDOM",					-1 },
			{ nullptr, 0 }
		};
		static_assert(ARRAY_SIZE(scorchTypeNames) == SCORCH_COUNT + 2, "Incorrect array size");

		*(Int *)store = INI::scanLookupList(ini->getNextToken(), scorchTypeNames);
	}

private:
	Int		m_scorch;
	Real	m_radius;
	Real	m_stockRadius;	///< GeneralsX @bugfix dhaap 28/12/2026 radius in the original list (0 = it leaves no mark), -1 = not overridden
};
EMPTY_DTOR(TerrainScorchFXNugget)

//-------------------------------------------------------------------------------------------------
// GeneralsX @feature dhaap 24/12/2026 ModernProjectiles: set while one FX list is played once its heavy burst replaced the stock one
static Bool s_heavyBurstDone = FALSE;
static Bool s_fireballDone = FALSE;	// GeneralsX @feature dhaap 24/12/2026 ModernFireballs: the list being run was drawn by W3DProjectileFX

// GeneralsX @feature dhaap 24/12/2026 ModernFireballs: a particle system of an explosion list that the fireball path draws instead: the burst-type flames,
// flares, rings and fast smoke (a system that keeps emitting, such as a wreck's fire or a smoke column, stays; so do debris models)
static Bool isStockFireballSystem(const ParticleSystemTemplate *tmp, const char *nm)
{
	if (strncmp(nm, "Reforged", 8) == 0)
		return TRUE;
	if (tmp->getTemplateSystemLifetime() == 0 || tmp->getTemplateSystemLifetime() > 60)
		return FALSE;
	if (tmp->isAdditive())
		return TRUE;
	// GeneralsX @bugfix dhaap 26/12/2026 flying dirt drawn with an alpha test: every pixel on or off, a dot pattern over the fire and
	// the ground (user report: pixelated explosions). The fireball throws sparks and burning pieces of its own
	if (tmp->isAlphaTest())
		return TRUE;
	if (tmp->getTemplateGravity() < -0.01f)
		return FALSE;	// earth and fragments
	return strstr(nm, "Smoke") != nullptr || strstr(nm, "Cloud") != nullptr || strstr(nm, "Explosion") != nullptr;
}

class ParticleSystemFXNugget : public FXNugget
{
	MEMORY_POOL_GLUE_WITH_USERLOOKUP_CREATE(ParticleSystemFXNugget, "ParticleSystemFXNugget")
public:

	ParticleSystemFXNugget()
	{
		m_name.clear();
		m_count = 1;
		m_radius.setRange(0, 0, GameClientRandomVariable::CONSTANT);
		m_height.setRange(0, 0, GameClientRandomVariable::CONSTANT);
		// -1 means "don't mess with it, just accept the particle-system's defaults"
		m_delay.setRange(-1, -1, GameClientRandomVariable::CONSTANT);
		m_offset.x = m_offset.y = m_offset.z = 0;
		m_orientToObject = false;
		m_attachToObject = false;
		m_createAtGroundHeight = FALSE;
		m_useCallersRadius = FALSE;
		m_rotateX = m_rotateY = m_rotateZ = 0;
	}

	virtual void doFXPos(const Coord3D *primary, const Matrix3D* primaryMtx, const Real /*primarySpeed*/, const Coord3D * /*secondary*/, const Real overrideRadius ) const override
	{
		if (primary)
		{
			reallyDoFX(primary, primaryMtx, nullptr, overrideRadius);
		}
		else
		{
			DEBUG_CRASH(("You must have a primary source for this effect"));
		}
	}

	virtual void doFXObj(const Object* primary, const Object* secondary) const override
	{
		if (primary)
		{

			if (m_ricochet && secondary)
			{
				// HERE WE MUST BUILD A MATRIX WHICH WILL ORIENT THE NEW PARTICLE SYSTEM TO FACE AWAY FROM THE SECONDARY OBJECT
				// THE RESULT SHOULD LOOK LIKE THE DIRECTION OF THE "ATTACK" IS CARRIED THROUGH LIKE A RICOCHET
				Real deltaX = primary->getPosition()->x - secondary->getPosition()->x;
				Real deltaY = primary->getPosition()->y - secondary->getPosition()->y;
				Real aimingAngle = atan2(deltaY, deltaX);
				Matrix3D aimingMatrix(1);
				aimingMatrix.Rotate_Z( aimingAngle );

				reallyDoFX(primary->getPosition(), &aimingMatrix, primary, 0.0f);
			}
			else
				// if we have an object, then adjust the offset and direction by the object's transformation
				// matrix, so that (say) an offset of +10 in the z axis "follows" the orientation of the object.
				reallyDoFX(primary->getPosition(), primary->getTransformMatrix(), primary, 0.0f);
		}
		else
		{
			DEBUG_CRASH(("You must have a primary source for this effect"));
		}
	}

	static void parse(INI *ini, void *instance, void* /*store*/, const void* /*userData*/)
	{
		static const FieldParse myFieldParse[] =
		{
			{ "Name",									INI::parseAsciiString,			nullptr, offsetof( ParticleSystemFXNugget, m_name ) },
			{ "Count",								INI::parseInt,							nullptr, offsetof( ParticleSystemFXNugget, m_count ) },
			{ "Offset",								INI::parseCoord3D,					nullptr, offsetof( ParticleSystemFXNugget, m_offset ) },
			{ "Radius",								INI::parseGameClientRandomVariable,		nullptr, offsetof( ParticleSystemFXNugget, m_radius ) },
			{ "Height",								INI::parseGameClientRandomVariable,		nullptr, offsetof( ParticleSystemFXNugget, m_height ) },
			{ "InitialDelay",					INI::parseGameClientRandomVariable,		nullptr, offsetof( ParticleSystemFXNugget, m_delay ) },
			{ "RotateX",							INI::parseAngleReal,				nullptr, offsetof( ParticleSystemFXNugget, m_rotateX ) },
			{ "RotateY",							INI::parseAngleReal,				nullptr, offsetof( ParticleSystemFXNugget, m_rotateY ) },
			{ "RotateZ",							INI::parseAngleReal,				nullptr, offsetof( ParticleSystemFXNugget, m_rotateZ ) },
			{ "OrientToObject",				INI::parseBool,							nullptr, offsetof( ParticleSystemFXNugget, m_orientToObject ) },
			{ "Ricochet",				      INI::parseBool,							nullptr, offsetof( ParticleSystemFXNugget, m_ricochet ) },
			{ "AttachToObject",				INI::parseBool,							nullptr, offsetof( ParticleSystemFXNugget, m_attachToObject ) },
			{ "CreateAtGroundHeight",	INI::parseBool,							nullptr, offsetof( ParticleSystemFXNugget, m_createAtGroundHeight ) },
			{ "UseCallersRadius",			INI::parseBool,							nullptr, offsetof( ParticleSystemFXNugget, m_useCallersRadius ) },
			{ nullptr, nullptr, nullptr, 0 }
		};

		ParticleSystemFXNugget* nugget = newInstance( ParticleSystemFXNugget );
		ini->initFromINI(nugget, myFieldParse);
		((FXList*)instance)->addFXNugget(nugget);
	}

protected:

	void reallyDoFX(const Coord3D *primary, const Matrix3D* mtx, const Object* thingToAttachTo, Real overrideRadius ) const
	{
		Coord3D offset = m_offset;
		if (mtx)
		{
			adjustVector(&offset, mtx);
			static const Bool s_logOffset = getenv("GX_FXPOS_LOG") != nullptr;	// GeneralsX @bugfix dhaap 25/12/2026 dev: where an offset effect stands
			if (s_logOffset && m_offset.length() > 1.0f)
				fprintf(stderr, "GX_FXPOS %s at (%.1f,%.1f,%.1f) ground %.1f offset (%.1f,%.1f,%.1f) sideways %.1f\n", m_name.str(), primary->x, primary->y, primary->z,
					TheTerrainLogic ? TheTerrainLogic->getGroundHeight(primary->x, primary->y) : 0.0f, offset.x, offset.y, offset.z, sqrtf(offset.x * offset.x + offset.y * offset.y));
		}

		const ParticleSystemTemplate *tmp = TheParticleSystemManager->findTemplate(m_name);
		DEBUG_ASSERTCRASH(tmp, ("ParticleSystem %s not found",m_name.str()));
		// GeneralsX @feature dhaap 18/12/2026 ModernProjectiles: tank muzzle smoke is drawn by W3DProjectileFX (grey blast
		// cloud and ground dust); the stock tinted puff goes. Client FX only.
		// The stock flame ball (it floats up off the barrel) goes too: the small muzzle flare stays as the flash.
		if (tmp && TheGlobalData && TheGlobalData->isModernProjectiles()
			&& (strstr(m_name.str(), "MuzzleFlashSmoke") != nullptr || strstr(m_name.str(), "MuzzleFlashFlame") != nullptr
				// the gun flash is drawn by W3DProjectileFX too: the lens flare sprite hung at the muzzle as a glow ball
				|| strstr(m_name.str(), "TankMuzzleFlare") != nullptr || strstr(m_name.str(), "CannonMuzzleFlare") != nullptr
				// the white star and spark wheel over every tank hit: the hit has its sparks and burst
				|| strcmp(m_name.str(), "TankStruckLenzflare") == 0 || strcmp(m_name.str(), "TankStruckSparks") == 0))
			tmp = nullptr;
		// GeneralsX @feature dhaap 24/12/2026 ModernProjectiles: a Scud warhead's stock burst is a firework of fireballs that
		// ride invisible carriers up for 8 seconds, plus a lens-flare ball and a glowing ring: W3DProjectileFX draws a ground
		// burst instead (fireball, earth, dust, a smoke column that rises with the heat and drifts off). Every other particle
		// system of the same FX list (the Reforged* layers) goes with it.
		if (tmp && TheGlobalData && TheGlobalData->isModernProjectiles() && GameClient::s_heavyBurstHook != nullptr)
		{
			const char *nm = m_name.str();
			if (strncmp(nm, "ScudMissle", 10) == 0 && strstr(nm, "ExplosionArms") != nullptr && strstr(nm, "Trail") == nullptr)
			{
				const Coord3D at = { primary->x, primary->y, primary->z };
				const Int kind = strstr(nm, "Toxin") != nullptr ? 1 : (strstr(nm, "Anthrax") != nullptr ? 2 : 0);
				if (GameClient::s_heavyBurstHook(&at, kind, strncmp(nm, "ScudMissleLauncher", 18) == 0 ? 1.0f : 1.3f))
					s_heavyBurstDone = TRUE;
			}
			if (s_heavyBurstDone && (strncmp(nm, "ScudMissle", 10) == 0 || strncmp(nm, "Reforged", 8) == 0))
				tmp = nullptr;
		}
		// GeneralsX @feature dhaap 25/12/2026 ModernNuke: the stock mushroom sprites go, the glow of the radiation field stays (it marks the danger)
		if (tmp && s_nukeDone && (strstr(m_name.str(), "Radiation") == nullptr || strstr(m_name.str(), "Initial") != nullptr)	// ("...Initial" only paints the ground yellow)
			&& (strstr(m_name.str(), "Nuke") != nullptr || strncmp(m_name.str(), "Reforged", 8) == 0))
			tmp = nullptr;
		if (tmp && s_fuelAirDone)
			tmp = nullptr;	// GeneralsX @feature dhaap 27/12/2026 fuel-air bomb: every sprite of the stock list (borrowed nuke stem, rings, flares) goes
		if (tmp && s_fireballDone && isStockFireballSystem(tmp, m_name.str()))
			tmp = nullptr;	// GeneralsX @feature dhaap 24/12/2026 ModernFireballs
		// "BuggyMissileExplosion" is the round additive glow ball of nearly every shell and missile hit (it washes the ground out to
		// a yellow disc): W3DProjectileFX draws a brief fireball rolling into dark smoke instead.
		if (tmp && GameClient::s_shellBurstHook != nullptr && TheGlobalData && TheGlobalData->isModernProjectiles()
			&& strcmp(m_name.str(), "BuggyMissileExplosion") == 0)
		{
			const Coord3D at = { primary->x + offset.x, primary->y + offset.y, primary->z + offset.z };
			if (GameClient::s_shellBurstHook(&at, m_useCallersRadius ? overrideRadius : 0.0f))
				tmp = nullptr;
		}
		// its stock smoke is opaque from the first frame and hides the fireball; shellBurst has its own, delayed
		if (tmp && GameClient::s_shellBurstHook != nullptr && TheGlobalData && TheGlobalData->isModernProjectiles()
			&& strcmp(m_name.str(), "BuggyMissileExplosionSmoke") == 0)
			tmp = nullptr;
		if (tmp)
		{
			for (Int i = 0; i < m_count; i++ )
			{
				ParticleSystem *sys = TheParticleSystemManager->createParticleSystem(tmp);
				if (sys)
				{
					// GeneralsX @bugfix dhaap 28/12/2026 the Reforged* layers (FXListGeneralsX.ini: embers, smoke, dust and heat rings) are not in
					// the original game: hidden while the classic view is on
					if (strncmp(m_name.str(), "Reforged", 8) == 0)
						GraphicsMaster::markModernOnly((UnsignedInt)sys->getSystemID());
					if (GraphicsMaster::isStockCannonSystem(m_name.str()))	// GeneralsX @feature dhaap 28/12/2026 ModernParticleCannon
						GraphicsMaster::markStockOnly((UnsignedInt)sys->getSystemID());
					Coord3D newPos;
					Real radius = m_radius.getValue();
					Real angle = GameClientRandomValueReal( 0.0f, 2.0f * PI );

					newPos.x = primary->x + offset.x + radius * cos(angle);
					newPos.y = primary->y + offset.y + radius * sin(angle);
					newPos.z = primary->z + offset.z;
					if( m_createAtGroundHeight && TheTerrainLogic )
					{
						//old way:
						//newPos.z = TheTerrainLogic->getGrsoundHeight( newPos.x, newPos.y ) + 1;// The plus one prevents scissoring with terrain

						//new way: now we allow bridges in the GroundHeight.
						PathfindLayerEnum layer = TheTerrainLogic->getLayerForDestination(&newPos);
						newPos.z = TheTerrainLogic->getLayerHeight( newPos.x, newPos.y, layer );
					}
					else
						newPos.z += m_height.getValue();


					// GeneralsX @feature dhaap 18/12/2026 ModernProjectiles: a real muzzle flash is a small, brief flame, not a
					// screen-size lens flare; shrink the stock "*Lenzflare" muzzle sprites (client FX only)
					if (TheGlobalData && TheGlobalData->isModernProjectiles())
					{
						const char *nm = m_name.str();
						// smoke of hits and explosions made of the soft round cloud sprite: the animated one (make_flipbooks.py).
						// GX_PROJFX_BOOK=0 (dev) keeps the still sprite here too.
						static const Bool books = !(getenv("GX_PROJFX_BOOK") && atoi(getenv("GX_PROJFX_BOOK")) == 0);
						if (books && sys->isUsingParticles() && sys->getShaderType() == ParticleSystemInfo::ALPHA
							&& sys->getParticleAlignment() == ParticleSystemInfo::PARTICLE_ALIGNMENT_BILLBOARD
							&& sys->getParticleTypeName().compareNoCase("EXCloud01.tga") == 0)
						{
							sys->setFlipbook(4, 4, 0.05f, 0.9f, "GXSmokeFB.tga");
							sys->m_angleZ.setRange(-0.9f, 0.9f);	// its light is baked from above
							sys->setTurnMode(ParticleSystem::TURN_FREE);	// GeneralsX @feature dhaap 28/12/2026 ModernSmokeLighting: the light follows the turn (applied when drawn)
							sys->setSizeMultiplier(1.25f);
						}
						if (strstr(nm, "Lenzflare") != nullptr)
							sys->setSizeMultiplier(strncmp(nm, "Heroic", 6) == 0 ? 0.75f : 0.55f);	// GeneralsX @bugfix dhaap 25/12/2026 heroic red: it carries the colour
						else if (strstr(nm, "MuzzleFlare") != nullptr)
							sys->setSizeMultiplier(0.35f);
					}

					if (m_orientToObject && mtx)
					{
						sys->setLocalTransform(mtx);
					}
					if (m_rotateX != 0.0f)
						sys->rotateLocalTransformX(m_rotateX);
					if (m_rotateY != 0.0f)
						sys->rotateLocalTransformY(m_rotateY);
					if (m_rotateZ != 0.0f)
						sys->rotateLocalTransformZ(m_rotateZ);

					if (m_attachToObject && thingToAttachTo)
						sys->attachToObject(thingToAttachTo);
					else
						sys->setPosition( &newPos );

					Real delayInMsec = m_delay.getValue();
					if (delayInMsec >= 0.0f)
					{
						UnsignedInt delayInFrames = REAL_TO_INT_CEIL(ConvertDurationFromMsecsToFrames(delayInMsec));
						sys->setInitialDelay(delayInFrames);
					}

					if( m_useCallersRadius  &&  overrideRadius )
					{
						ParticleSystemInfo::EmissionVolumeType type = sys->getEmisionVolumeType();

						if( type == ParticleSystemInfo::EmissionVolumeType::SPHERE )
							sys->setEmissionVolumeSphereRadius( overrideRadius );
						else if( type == ParticleSystemInfo::EmissionVolumeType::CYLINDER )
							sys->setEmissionVolumeCylinderRadius( overrideRadius );
					}
				}
			}
		}
	}


public:
	const AsciiString &getName() const { return m_name; }	// GeneralsX @feature dhaap 24/12/2026 ModernFireballs
private:
	AsciiString			m_name;
	Int							m_count;
	Coord3D					m_offset;
	GameClientRandomVariable	m_radius;
	GameClientRandomVariable	m_height;
	GameClientRandomVariable	m_delay;
	Real						m_rotateX, m_rotateY, m_rotateZ;
	Bool						m_orientToObject;
	Bool						m_attachToObject;
	Bool						m_createAtGroundHeight;
	Bool						m_useCallersRadius;
	Bool						m_ricochet;
};
EMPTY_DTOR(ParticleSystemFXNugget)

//-------------------------------------------------------------------------------------------------
class FXListAtBonePosFXNugget : public FXNugget
{
	MEMORY_POOL_GLUE_WITH_USERLOOKUP_CREATE(FXListAtBonePosFXNugget, "FXListAtBonePosFXNugget")
public:

	FXListAtBonePosFXNugget()
	{
		m_fx = nullptr;
    m_boneName.clear();
    m_orientToBone = true;
	}

	virtual void doFXPos(const Coord3D *primary, const Matrix3D* primaryMtx, const Real /*primarySpeed*/, const Coord3D * /*secondary*/, const Real /*overrideRadius*/ ) const override
	{
		DEBUG_CRASH(("You must use the object form for this effect"));
	}

	virtual void doFXObj(const Object* primary, const Object* /*secondary*/) const override
	{
		if (primary)
		{
      // first, try the unadorned name.
			doFxAtBones(primary, 0);

      // then, try the 01,02,03...etc names.
			doFxAtBones(primary, 1);
		}
		else
		{
			DEBUG_CRASH(("You must have a primary source for this effect"));
		}
	}

	static void parse(INI *ini, void *instance, void* /*store*/, const void* /*userData*/)
	{
		static const FieldParse myFieldParse[] =
		{
			{ "FX",								  	INI::parseFXList,			    nullptr, offsetof( FXListAtBonePosFXNugget, m_fx ) },
			{ "BoneName",							INI::parseAsciiString,		nullptr, offsetof( FXListAtBonePosFXNugget, m_boneName ) },
			{ "OrientToBone",					INI::parseBool,					  nullptr, offsetof( FXListAtBonePosFXNugget, m_orientToBone ) },
			{ nullptr, nullptr, nullptr, 0 }
		};

		FXListAtBonePosFXNugget* nugget = newInstance( FXListAtBonePosFXNugget );
		ini->initFromINI(nugget, myFieldParse);
		((FXList*)instance)->addFXNugget(nugget);
	}

protected:

	void doFxAtBones(const Object* obj, Int start) const
	{
    Coord3D bonePos[MAX_BONE_POINTS];
    Matrix3D boneMtx[MAX_BONE_POINTS];

    Drawable* draw = obj->getDrawable();
		if (draw)
		{
			// yes, BONEPOS_CURRENT_CLIENT_ONLY -- this is client-only, so should be safe to do.
			Int count = draw->getCurrentClientBonePositions(m_boneName.str(), start, bonePos, boneMtx, MAX_BONE_POINTS);
			for (Int i = 0; i < count; ++i)
			{
				Coord3D p;
				Matrix3D m;
				obj->convertBonePosToWorldPos(&bonePos[i], &boneMtx[i], &p, &m);
				FXList::doFXPos(m_fx, &p, &m, 0.0f, nullptr, 0.0f);
			}
		}
	}

private:

	enum { MAX_BONE_POINTS = 40 };

	const FXList*		m_fx;
  AsciiString     m_boneName;
  Bool            m_orientToBone;
};
EMPTY_DTOR(FXListAtBonePosFXNugget)

//-------------------------------------------------------------------------------------------------
// GeneralsX @feature dhaap 27/11/2026 Shockwave ring screen distortion for large explosions.
// Client visual only: hands the effect to TheSmudgeManager, which refracts the scene in a short
// inward pull followed by an expanding ring. Does nothing unless the ShockwaveDistortion option is
// on, so data that uses this nugget renders exactly as before by default. Uses no random values.
class ScreenDistortionFXNugget : public FXNugget
{
	MEMORY_POOL_GLUE_WITH_EXPLICIT_CREATE(ScreenDistortionFXNugget, "ScreenDistortionFXNugget", 32, 16)
public:

	ScreenDistortionFXNugget() :
		m_radius(0.0f),
		m_pullTimeMs(0),
		m_waveTimeMs(500),
		m_pullStrength(0.0f),
		m_waveStrength(0.06f),
		m_waveWidth(0.15f)
	{
	}

	virtual void doFXPos(const Coord3D *primary, const Matrix3D* /*primaryMtx*/, const Real /*primarySpeed*/, const Coord3D * /*secondary*/, const Real /*overrideRadius*/ ) const override
	{
		if (!primary || !TheGlobalData || !TheGlobalData->m_shockwaveDistortion || TheGlobalData->m_headless)
			return;
		if (s_fuelAirDone)
			return;	// GeneralsX @feature dhaap 27/12/2026 W3DNukeFX starts the pressure wave that goes with its dust wall

		if (!TheSmudgeManager || !TheSmudgeManager->getHardwareSupport())
			return;

		ScreenDistortionInfo info;
		info.m_radius = m_radius;
		info.m_pullTimeMs = m_pullTimeMs;
		info.m_waveTimeMs = m_waveTimeMs;
		info.m_pullStrength = m_pullStrength;
		info.m_waveStrength = m_waveStrength;
		info.m_waveWidth = m_waveWidth;

		TheSmudgeManager->addScreenDistortion(Vector3(primary->x, primary->y, primary->z), info);
	}

	static void parse(INI *ini, void *instance, void* /*store*/, const void* /*userData*/)
	{
		static const FieldParse myFieldParse[] =
		{
			{ "Radius",					INI::parseReal,						nullptr, offsetof( ScreenDistortionFXNugget, m_radius ) },
			{ "PullTime",				INI::parseUnsignedInt,		nullptr, offsetof( ScreenDistortionFXNugget, m_pullTimeMs ) },
			{ "WaveTime",				INI::parseUnsignedInt,		nullptr, offsetof( ScreenDistortionFXNugget, m_waveTimeMs ) },
			{ "PullStrength",		INI::parsePercentToReal,	nullptr, offsetof( ScreenDistortionFXNugget, m_pullStrength ) },
			{ "WaveStrength",		INI::parsePercentToReal,	nullptr, offsetof( ScreenDistortionFXNugget, m_waveStrength ) },
			{ "WaveWidth",			INI::parsePercentToReal,	nullptr, offsetof( ScreenDistortionFXNugget, m_waveWidth ) },
			{ nullptr, nullptr, nullptr, 0 }
		};

		ScreenDistortionFXNugget* nugget = newInstance( ScreenDistortionFXNugget );
		ini->initFromINI(nugget, myFieldParse);
		((FXList*)instance)->addFXNugget(nugget);
	}

private:
	Real					m_radius;				///< final ring radius in world units
	UnsignedInt		m_pullTimeMs;		///< inward pull duration in milliseconds
	UnsignedInt		m_waveTimeMs;		///< expanding ring duration in milliseconds
	Real					m_pullStrength;	///< pull displacement as a fraction of Radius
	Real					m_waveStrength;	///< ring displacement as a fraction of Radius
	Real					m_waveWidth;		///< ring half-width as a fraction of Radius
};
EMPTY_DTOR(ScreenDistortionFXNugget)

//-------------------------------------------------------------------------------------------------
//-------------------------------------------------------------------------------------------------
//-------------------------------------------------------------------------------------------------
//-------------------------------------------------------------------------------------------------

static const FieldParse TheFXListFieldParse[] =
{
	{ "Sound",											SoundFXNugget::parse, nullptr, 0},
	{ "RayEffect",									RayEffectFXNugget::parse, nullptr, 0},
	{ "Tracer",											TracerFXNugget::parse, nullptr, 0},
	{ "LightPulse",									LightPulseFXNugget::parse, nullptr, 0},
	{ "ViewShake",									ViewShakeFXNugget::parse, nullptr, 0},
	{ "TerrainScorch",							TerrainScorchFXNugget::parse, nullptr, 0},
	{ "ParticleSystem",							ParticleSystemFXNugget::parse, nullptr, 0},
	{ "FXListAtBonePos",						FXListAtBonePosFXNugget::parse, nullptr, 0},
	{ "ScreenDistortion",						ScreenDistortionFXNugget::parse, nullptr, 0},	// GeneralsX @feature dhaap 27/11/2026 shockwave ring
	{ nullptr, nullptr, nullptr, 0 }
};

//-------------------------------------------------------------------------------------------------
FXList::FXList()
{
}

//-------------------------------------------------------------------------------------------------
FXList::~FXList()
{
	clear();
}

//-------------------------------------------------------------------------------------------------
void FXList::clear()
{
	for (FXNuggetList::iterator it = m_nuggets.begin(); it != m_nuggets.end(); ++it)
	{
		deleteInstance(*it);
	}
	m_nuggets.clear();
	for (FXNuggetList::iterator it = m_stock.begin(); it != m_stock.end(); ++it)
	{
		deleteInstance(*it);
	}
	m_stock.clear();
	m_overridden = FALSE;
}

//-------------------------------------------------------------------------------------------------
// GeneralsX @bugfix dhaap 28/12/2026 Classic must be original: the lists FXListGeneralsX.ini re-declares lit the ground, shook the camera
// and burnt the terrain their own way in the classic view too
void FXList::beginOverride()
{
	if (m_overridden)
	{
		// declared twice: the original stays, the first override goes
		for (FXNuggetList::iterator it = m_nuggets.begin(); it != m_nuggets.end(); ++it)
			deleteInstance(*it);
		m_nuggets.clear();
		return;
	}
	m_stock.swap(m_nuggets);
	m_overridden = TRUE;
	m_stockScorch = 0.0f;
	for (FXNuggetList::iterator it = m_stock.begin(); it != m_stock.end(); )
	{
		if (const TerrainScorchFXNugget *scorch = dynamic_cast<const TerrainScorchFXNugget *>(*it))
			m_stockScorch = std::max(m_stockScorch, scorch->getRadius());
		if ((*it)->runsInBothViews())
		{
			deleteInstance(*it);
			it = m_stock.erase(it);
		}
		else
			++it;
	}
}

void FXList::endOverride()
{
	// no list of either file leaves more than one mark
	for (FXNuggetList::iterator it = m_nuggets.begin(); it != m_nuggets.end(); ++it)
		if (TerrainScorchFXNugget *scorch = dynamic_cast<TerrainScorchFXNugget *>(*it))
			scorch->setStockRadius(m_stockScorch);
}

Bool FXList::runsStock() const
{
	return m_overridden && GraphicsMaster::isClassic();
}

//-------------------------------------------------------------------------------------------------
// GeneralsX @feature dhaap 24/12/2026 ModernFireballs: is this list a fire explosion the fireball path should draw, and how big? Worked out from the list's name,
// its camera shake and its particle systems, once. Gas, nuclear, EMP, napalm and flash-bang lists keep their own look; Scud
// warheads have heavyBurst and shell / rocket hits shellBurst.
Real FXList::explosionScale() const
{
	if (m_gxScale >= 0.0f)
		return m_gxScale;
	m_gxScale = 0.0f;
	const char *nm = m_gxName.str();
	if (nm == nullptr || *nm == 0)
		return 0.0f;
	static const char *const s_not[] = { "Nuke", "Neutron", "EMP", "Toxi", "Anthrax", "Bio", "Chem", "Gas", "Flash", "Napalm",
		"Inferno", "Ignit", "Backblast", "Struck", "Laser", "Microwave", "Scud", "SCUD", "Muzzle", "Spark", "Tracer", "Fire",
		"Burn", "Poison", "Radiation", "Particle", "Spectre", "Gattling", "Gatling", "Sniper", "Dragon", "Smoke", "Dust",
		"Splash", "Water", "Weather", "Spawn", "Ion", "Frost", "Cine", "CINE", "Voice", "Ignite", "Gamma", "Beta", "Topple", "Crush",
		"Disable", nullptr };
	for (Int i = 0; s_not[i] != nullptr; ++i)
		if (strstr(nm, s_not[i]) != nullptr)
			return 0.0f;
	Int bursts = 0;
	Real scale = 0.8f;
	const Bool huge = strstr(nm, "MOAB") != nullptr || strstr(nm, "DaisyCutter") != nullptr;	// its stock look borrows nuke systems
	const Bool named = strstr(nm, "Death") != nullptr || strstr(nm, "Explo") != nullptr || strstr(nm, "Detonat") != nullptr
		|| strstr(nm, "Destroy") != nullptr || huge;
	for (FXNuggetList::const_iterator it = m_nuggets.begin(); it != m_nuggets.end(); ++it)
	{
		if (const ViewShakeFXNugget *vs = dynamic_cast<const ViewShakeFXNugget *>(*it))
		{
			switch (vs->getShake())
			{
				case View::SHAKE_SUBTLE: scale = std::max(scale, 1.0f); break;
				case View::SHAKE_NORMAL: scale = std::max(scale, 1.35f); break;
				case View::SHAKE_STRONG: scale = std::max(scale, 1.7f); break;
				case View::SHAKE_SEVERE: scale = std::max(scale, 2.3f); break;
				default: scale = std::max(scale, 2.8f); break;
			}
		}
		else if (const ParticleSystemFXNugget *ps = dynamic_cast<const ParticleSystemFXNugget *>(*it))
		{
			const char *pn = ps->getName().str();
			if (strcmp(pn, "BuggyMissileExplosion") == 0 || strncmp(pn, "Scud", 4) == 0 || strstr(pn, "Gas") != nullptr
				|| strstr(pn, "Toxi") != nullptr || strstr(pn, "Anthrax") != nullptr || (!huge && strstr(pn, "Nuke") != nullptr))
				return 0.0f;
			const ParticleSystemTemplate *tmp = TheParticleSystemManager ? TheParticleSystemManager->findTemplate(ps->getName()) : nullptr;
			// any burst of an explosion system (vehicle deaths draw theirs with alpha smoke and flame slaves, buildings with smoke)
			if (tmp && (named || (tmp->getTemplateSystemLifetime() > 0 && tmp->getTemplateSystemLifetime() <= 60))
				&& (strstr(pn, "Explosion") != nullptr || strstr(pn, "Arms") != nullptr || strstr(pn, "HotPillar") != nullptr
					|| strstr(pn, "HotCore") != nullptr || strstr(pn, "Fireball") != nullptr || strstr(pn, "Explo") != nullptr))
				++bursts;
		}
	}
	if (bursts == 0)
		return 0.0f;
	if (strstr(nm, "Small") != nullptr || strstr(nm, "Tiny") != nullptr || strstr(nm, "Transition") != nullptr)
		scale *= 0.7f;
	else if (strstr(nm, "MOAB") != nullptr)
		scale = std::max(scale, 4.2f);
	else if (strstr(nm, "Huge") != nullptr || strstr(nm, "DaisyCutter") != nullptr)
		scale = std::max(scale, 3.6f);
	else if (strstr(nm, "CarpetBomb") != nullptr || strstr(nm, "BunkerBuster") != nullptr)
		scale *= 1.5f;	// an aircraft bomb, not a vehicle
	else if (strstr(nm, "Humvee") != nullptr || strstr(nm, "Car") != nullptr || strstr(nm, "Buggy") != nullptr || strstr(nm, "Technical") != nullptr)
		scale *= 0.75f;	// a light vehicle
	else if (strstr(nm, "Large") != nullptr || strstr(nm, "Big") != nullptr)
		scale *= 1.2f;
	if (strstr(nm, "Structure") != nullptr || strstr(nm, "Factory") != nullptr || strstr(nm, "Building") != nullptr)
		scale *= 1.6f;	// a building's stores and fuel
	else if (strstr(nm, "Demo") != nullptr)
		scale *= 1.1f;	// a charge of explosives
	else if (strstr(nm, "Suicide") != nullptr)
		scale *= 1.3f;
	else if (strstr(nm, "Jet") != nullptr || strstr(nm, "Raptor") != nullptr || strstr(nm, "Mig") != nullptr || strstr(nm, "Plane") != nullptr
		|| strstr(nm, "Stealth") != nullptr || strstr(nm, "Aurora") != nullptr || strstr(nm, "Comanche") != nullptr || strstr(nm, "Helicopter") != nullptr)
		scale *= 1.4f;	// an aircraft's fuel	// a charge of explosives / a building's stores: more than the shake says
	m_gxScale = scale;
	static const Bool s_log = getenv("GX_FIREBALL_LOG") != nullptr;
	if (s_log)
		fprintf(stderr, "GX_FIREBALL list %s scale %.2f\n", nm, scale);
	return scale;
}

// GeneralsX @feature dhaap 25/12/2026 ModernNuke: a list with a mushroom cloud of its own is a nuclear detonation; its systems tell the size
Bool FXList::nuke(const Coord3D *pos) const
{
	if (pos == nullptr || GameClient::s_nukeHook == nullptr || TheGlobalData == nullptr || !TheGlobalData->isModernNuke())
		return FALSE;
	Real scale = 0.0f;
	Int shake = -1;
	for (FXNuggetList::const_iterator it = m_nuggets.begin(); it != m_nuggets.end(); ++it)
	{
		if (const ViewShakeFXNugget *vs = dynamic_cast<const ViewShakeFXNugget *>(*it))
			shake = std::max(shake, (Int)vs->getShake());
		else if (const ParticleSystemFXNugget *ps = dynamic_cast<const ParticleSystemFXNugget *>(*it))
		{
			const char *pn = ps->getName().str();
			if (strncmp(pn, "Nuke", 4) != 0 || strstr(pn, "Mushroom") == nullptr)
				continue;
			scale = std::max(scale, strstr(pn, "Cannon") != nullptr ? 0.58f : (strstr(pn, "GLA") != nullptr ? 0.62f : (strstr(pn, "Baikonur") != nullptr ? 1.45f : 1.28f)));
		}
	}
	if (scale <= 0.0f)
		return FALSE;
	const char *nm = m_gxName.str();
	if (strstr(nm, "CarpetBomb") != nullptr || strstr(nm, "Napalm") != nullptr)
		scale = 0.42f;	// a tactical bomb
	else if (strstr(nm, "PowerPlant") != nullptr)
		scale = 0.5f;	// a reactor
	return GameClient::s_nukeHook(pos, scale, shake);
}

// GeneralsX @feature dhaap 27/12/2026 ModernFireballs: the MOAB is a fuel-air blast of its own (W3DNukeFX), not a bigger vehicle fireball
Bool FXList::fuelAir(const Coord3D *pos) const
{
	if (pos == nullptr || GameClient::s_fuelAirHook == nullptr || TheGlobalData == nullptr || !TheGlobalData->isModernFireballs())
		return FALSE;
	if (strstr(m_gxName.str(), "MOAB") == nullptr || explosionScale() <= 0.0f)
		return FALSE;
	return GameClient::s_fuelAirHook(pos, 1.0f);
}

// GeneralsX @feature dhaap 29/12/2026 ModernEffekseer: discharges over an EMP blast (the list itself plays as it is)
void FXList::emp(const Coord3D *pos) const
{
	if (pos == nullptr || GameClient::s_empHook == nullptr)
		return;
	const char *nm = m_gxName.str();
	if (strstr(nm, "EMPPulseImpact") != nullptr)
		GameClient::s_empHook(pos, 3.2f);
	else if (strstr(nm, "EMPRocketDetonation") != nullptr)
		GameClient::s_empHook(pos, 0.7f);
}

Bool FXList::fireball(const Coord3D *pos) const
{
	if (pos == nullptr || GameClient::s_fireballHook == nullptr || TheGlobalData == nullptr || !TheGlobalData->isModernFireballs())
		return FALSE;
	const Real scale = explosionScale();
	return scale > 0.0f && GameClient::s_fireballHook(pos, scale);
}

//-------------------------------------------------------------------------------------------------
void FXList::doFXPos(const Coord3D *primary, const Matrix3D* primaryMtx, const Real primarySpeed, const Coord3D *secondary, const Real overrideRadius ) const
{
	const Int playerIndex = rts::getObservedOrLocalPlayer()->getPlayerIndex();

	if (ThePartitionManager->getShroudStatusForPlayer(playerIndex, primary) != CELLSHROUD_CLEAR)
		return;

	s_heavyBurstDone = FALSE;	// GeneralsX @feature dhaap 24/12/2026 ModernProjectiles
	const Bool outer = !s_fireballDone && !s_nukeDone && !s_fuelAirDone;	// a list run from inside another (FXListAtBonePos) keeps the outer one's state
	if (outer && primary)
	{
		s_nukeDone = nuke(primary);
		s_fuelAirDone = !s_nukeDone && fuelAir(primary);
		s_fireballDone = !s_nukeDone && !s_fuelAirDone && fireball(primary);
		emp(primary);
	}
	const Bool stock = runsStock();	// GeneralsX @bugfix dhaap 28/12/2026 classic view: the original list
	if (stock)
		for (FXNuggetList::const_iterator it = m_stock.begin(); it != m_stock.end(); ++it)
			(*it)->doFXPos(primary, primaryMtx, primarySpeed, secondary, overrideRadius);
	for (FXNuggetList::const_iterator it = m_nuggets.begin(); it != m_nuggets.end(); ++it)
	{
		if (stock && !(*it)->runsInBothViews())
			continue;
		(*it)->doFXPos(primary, primaryMtx, primarySpeed, secondary, overrideRadius);
	}
	s_heavyBurstDone = FALSE;
	if (outer)
		s_fireballDone = s_nukeDone = s_fuelAirDone = FALSE;
}

//-------------------------------------------------------------------------------------------------
void FXList::doFXObj(const Object* primary, const Object* secondary) const
{
	const Int playerIndex = rts::getObservedOrLocalPlayer()->getPlayerIndex();

	if (primary && primary->getShroudedStatus(playerIndex) > OBJECTSHROUD_PARTIAL_CLEAR)
		return;	//the primary object is fogged or shrouded so don't bother with the effect.

	const Bool outer = !s_fireballDone && !s_nukeDone && !s_fuelAirDone;	// GeneralsX @feature dhaap 24/12/2026 ModernFireballs
	if (outer && primary)
	{
		s_nukeDone = nuke(primary->getPosition());
		s_fuelAirDone = !s_nukeDone && fuelAir(primary->getPosition());
		s_fireballDone = !s_nukeDone && !s_fuelAirDone && fireball(primary->getPosition());
		emp(primary->getPosition());
	}
	const Bool stock = runsStock();	// GeneralsX @bugfix dhaap 28/12/2026 classic view: the original list
	if (stock)
		for (FXNuggetList::const_iterator it = m_stock.begin(); it != m_stock.end(); ++it)
			(*it)->doFXObj(primary, secondary);
	for (FXNuggetList::const_iterator it = m_nuggets.begin(); it != m_nuggets.end(); ++it)
	{
		if (stock && !(*it)->runsInBothViews())
			continue;

		// HERE THE PRIMARY IS THE GUY RECEIVING THE FX, AND SECONDARY MIGHT BE THE GUY DEALING IT
		(*it)->doFXObj(primary, secondary);
	}
	if (outer)
		s_fireballDone = s_nukeDone = s_fuelAirDone = FALSE;
}



//-------------------------------------------------------------------------------------------------
//-------------------------------------------------------------------------------------------------
//-------------------------------------------------------------------------------------------------

//-------------------------------------------------------------------------------------------------
FXListStore::FXListStore()
{
}

//-------------------------------------------------------------------------------------------------
FXListStore::~FXListStore()
{
	m_fxmap.clear();
}

//-------------------------------------------------------------------------------------------------
const FXList *FXListStore::findFXList(const char* name) const
{
	if (stricmp(name, "None") == 0)
		return nullptr;

  FXListMap::const_iterator it = m_fxmap.find(NAMEKEY(name));
  if (it != m_fxmap.end())
	{
		return &(*it).second;
	}
	return nullptr;
}

//-------------------------------------------------------------------------------------------------
/*static */ void FXListStore::parseFXListDefinition(INI *ini)
{
	// read the FXList name
	const char *c = ini->getNextToken();

	// GeneralsX @bugfix fbraz3 31/10/2026 Never allocate new NameKeys from optional visual override FXListGeneralsX.ini
	if (ini->getFilename().endsWithNoCase("FXListGeneralsX.ini"))
	{
		for (FXListMap::iterator it = TheFXListStore->m_fxmap.begin(); it != TheFXListStore->m_fxmap.end(); ++it)
		{
			if (strcmp(TheNameKeyGenerator->keyToName(it->first).str(), c) == 0)
			{
				FXList& fxl = it->second;
				fxl.beginOverride();
				fxl.setGXName(c);	// GeneralsX @feature dhaap 24/12/2026 ModernFireballs
				ini->initFromINI(&fxl, TheFXListFieldParse);
				fxl.endOverride();
				return;
			}
		}
		FXList ignoredFX;
		ini->initFromINI(&ignoredFX, TheFXListFieldParse);
		return;
	}

	NameKeyType key = TheNameKeyGenerator->nameToKey(c);
	FXList& fxl = TheFXListStore->m_fxmap[key];
	fxl.clear();
	fxl.setGXName(c);	// GeneralsX @feature dhaap 24/12/2026 ModernFireballs
	ini->initFromINI(&fxl, TheFXListFieldParse);
}

//-------------------------------------------------------------------------------------------------
/*static*/ void INI::parseFXListDefinition(INI *ini)
{
	FXListStore::parseFXListDefinition(ini);
}
