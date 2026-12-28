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

// FILE: W3DJetVapor.cpp //////////////////////////////////////////////////////
// GeneralsX @feature dhaap 10/12/2026 ModernJetVapor: see W3DJetVapor.h.

#include "W3DDevice/GameClient/W3DJetVapor.h"
#include <math.h>
#include <stdlib.h>
#include <stdio.h>
#include <algorithm>
#include <vector>
#include "Common/GameType.h"
#include "Common/GlobalData.h"
#include "Common/GraphicsMaster.h"
#include "Common/Geometry.h"
#include "Common/KindOf.h"
#include "GameClient/Drawable.h"
#include "GameClient/GameClient.h"
#include "GameClient/ParticleSys.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Object.h"
#include "GameLogic/Module/PhysicsUpdate.h"
#include "WW3D2/camera.h"
#include "WW3D2/ww3d.h"
#include "WWMath/sphere.h"

namespace
{
	struct JetTrack
	{
		DrawableID drawID = INVALID_DRAWABLE_ID;
		UnsignedInt seenFrame = 0;		///< logic frame of the last sample
		UnsignedInt seenMs = 0;
		Coord3D lastVel = { 0.0f, 0.0f, 0.0f };
		Bool hasVel = false;
		Real load = 0.0f;				///< smoothed manoeuvre load (units / frame^2)
		Bool armed = true;				///< a new manoeuvre may roll for vapor
		Bool vapor = false;				///< this manoeuvre forms vapor
		UnsignedInt vaporStartMs = 0;
		UnsignedInt cooldownUntilMs = 0;
		Real intensity = 0.0f;			///< 0..1 faded
		ParticleSystemID blanket = INVALID_PARTICLE_SYSTEM_ID;
	};

	std::vector<JetTrack> s_jets;
	const ParticleSystemTemplate *s_template = nullptr;		///< blanket puffs (white steam)
	Bool s_templateLooked = false;
	UnsignedInt s_lastMs = 0;
	UnsignedInt s_lastLogMs = 0;

	// tuning (GX_JETVAPOR=loadThreshold,chance,alpha,size,minSpeed)
	Bool s_tuned = false;
	Real s_loadThreshold = 0.30f;	///< units / logic frame^2 of velocity change (lateral + vertical)
	Real s_chance = 0.55f;			///< per manoeuvre
	Real s_alpha = 1.0f;
	Real s_size = 1.0f;
	Real s_minSpeed = 2.0f;			///< units / logic frame; slower aircraft (helicopters, drones) never form vapor
	Int s_log = 0;

	const Real FADE_IN_S = 0.25f;
	const Real FADE_OUT_S = 0.7f;
	const UnsignedInt MIN_VAPOR_MS = 450;
	const UnsignedInt MAX_VAPOR_MS = 3500;
	const UnsignedInt COOLDOWN_MS = 2500;
	const UnsignedInt FORGET_MS = 3000;
	const Real MAX_CAMERA_DIST = 1600.0f;

	void loadTuning()
	{
		if (s_tuned)
			return;
		s_tuned = true;
		if (const char *e = getenv("GX_JETVAPOR"))
		{
			float a = s_loadThreshold, b = s_chance, c = s_alpha, d = s_size, f = s_minSpeed;
			sscanf(e, "%f,%f,%f,%f,%f", &a, &b, &c, &d, &f);
			s_loadThreshold = a; s_chance = b; s_alpha = c; s_size = d; s_minSpeed = f;
		}
		const char *l = getenv("GX_JETVAPOR_LOG");
		s_log = l ? atoi(l) : 0;
	}

	Bool isJet(const Drawable *d)
	{
		return d->isKindOf(KINDOF_AIRCRAFT) && !d->isKindOf(KINDOF_PRODUCED_AT_HELIPAD);
	}

	void baseSetup(ParticleSystem *sys)
	{
		sys->m_startSizeRate.setRange(0.0f, 0.0f);
		sys->m_sizeRateDamping.setRange(0.97f, 0.98f);
		sys->m_angleZ.setRange(0.0f, 6.28f);
		sys->m_angularRateZ.setRange(-0.02f, 0.02f);
		sys->m_angularDamping.setRange(0.99f, 0.99f);
		sys->m_velDamping.setRange(0.9f, 0.94f);
		sys->m_gravity = 0.0f;
		sys->m_colorScale.setRange(0.0f, 0.0f);
		sys->m_burstDelay.setRange(0.0f, 0.0f);
		sys->m_emissionVelocityType = ParticleSystemInfo::OUTWARD;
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
		// slightly blue-grey white (condensation lit by the sky), a touch brighter as it thins
		sys->m_colorKey[0].color.red = 0.95f; sys->m_colorKey[0].color.green = 0.97f; sys->m_colorKey[0].color.blue = 1.0f;
		sys->m_colorKey[0].frame = 0;
		sys->m_colorKey[1].color.red = 1.0f; sys->m_colorKey[1].color.green = 1.0f; sys->m_colorKey[1].color.blue = 1.0f;
		sys->m_colorKey[1].frame = 12;
		sys->setSaveable(FALSE);
	}

	/// wing blanket: box over the wing area (centred a little aft), short-lived soft puffs that move with the jet
	ParticleSystem *createBlanket(const Drawable *d, Real length, Real span, Real height)
	{
		ParticleSystem *sys = TheParticleSystemManager->createParticleSystem(s_template, FALSE);
		if (sys == nullptr)
			return nullptr;
		GraphicsMaster::markModernOnly((UnsignedInt)sys->getSystemID());	// GeneralsX @bugfix dhaap 28/12/2026 hidden while the classic view is on
		baseSetup(sys);
		sys->m_lifetime.setRange(6.0f, 9.0f);
		const Real size = std::max(3.0f, span * 0.2f) * s_size;
		sys->m_startSize.setRange(size * 0.85f, size * 1.15f);
		sys->m_sizeRate.setRange(0.05f, 0.1f);
		sys->m_burstCount.setRange(5.0f, 7.0f);
		sys->m_emissionVelocity.outward.speed.setRange(0.0f, 0.06f);
		sys->m_emissionVelocity.outward.otherSpeed.setRange(0.0f, 0.03f);
		// alpha puffs with a short soft fade: the default alpha fade (14 units) hid every puff near the wing
		sys->setShortSoftFade(TRUE);
		sys->m_emissionVolumeType = ParticleSystemInfo::BOX;
		sys->m_emissionVolume.box.halfSize.x = length * 0.1f;
		sys->m_emissionVolume.box.halfSize.y = span * 0.33f;
		sys->m_emissionVolume.box.halfSize.z = 0.5f;
		// lifted a little off the wing (the short soft fade still softens where a puff meets the skin)
		Matrix3D local(true);
		local.Set_Translation(Vector3(-length * 0.12f, 0.0f, height * 0.25f + size * 0.25f));
		sys->setLocalTransform(&local);
		sys->attachToDrawable(d);
		return sys;
	}

	void setLook(ParticleSystem *sys, Real alpha, Int peakFrame, Int endFrame)
	{
		sys->m_alphaKey[0].var.setRange(0.0f, 0.0f); sys->m_alphaKey[0].frame = 0;
		sys->m_alphaKey[1].var.setRange(alpha * 0.8f, alpha); sys->m_alphaKey[1].frame = peakFrame;
		sys->m_alphaKey[2].var.setRange(0.0f, 0.0f); sys->m_alphaKey[2].frame = endFrame;
	}

	/// immediate: remove the puffs now (option switched off); else stop emitting and let them fade out
	void destroySystem(ParticleSystemID &id, Bool immediate)
	{
		if (id != INVALID_PARTICLE_SYSTEM_ID && TheParticleSystemManager)
			if (ParticleSystem *sys = TheParticleSystemManager->findParticleSystem(id))
			{
				if (immediate)
					deleteInstance(sys);	// called outside the manager's update / draw loops
				else
					sys->destroy();
			}
		id = INVALID_PARTICLE_SYSTEM_ID;
	}

	void releaseTrack(JetTrack &t, Bool immediate = false)
	{
		destroySystem(t.blanket, immediate);
	}
}

void W3DJetVapor::reset()
{
	s_jets.clear();
	s_templateLooked = false;
	s_template = nullptr;
}

void W3DJetVapor::update(CameraClass *camera)
{
	const Bool want = camera != nullptr && TheGlobalData != nullptr && TheGlobalData->isModernJetVapor()
		&& TheGlobalData->m_useFX && TheGameClient != nullptr && TheParticleSystemManager != nullptr
		&& TheGameLogic != nullptr && TheGameLogic->isInGame() && !TheGlobalData->m_headless;
	if (!want)
	{
		for (JetTrack &t : s_jets)
			releaseTrack(t, true);
		s_jets.clear();
		return;
	}
	loadTuning();
	if (!s_templateLooked)
	{
		s_templateLooked = true;
		s_template = TheParticleSystemManager->findTemplate("Steam");
		if (s_template == nullptr)
			s_template = TheParticleSystemManager->findTemplate("TechnicalDust");
		if (s_log > 0)
			fprintf(stderr, "GX_JETVAPOR template %s\n", s_template ? "found" : "missing");
	}
	if (s_template == nullptr)
		return;

	const UnsignedInt nowMs = WW3D::Get_Logic_Time_Milliseconds();
	Real dt = (Real)(nowMs - s_lastMs) * 0.001f;
	s_lastMs = nowMs;
	if (dt < 0.0f || dt > 0.25f)
		dt = 0.0f;
	const UnsignedInt frame = TheGameLogic->getFrame();
	const Vector3 camPos = camera->Get_Position();

	for (Drawable *d = TheGameClient->firstDrawable(); d != nullptr; d = d->getNextDrawable())
	{
		if (!isJet(d))
			continue;
		const Object *obj = d->getObject();
		if (obj == nullptr || obj->isEffectivelyDead())
			continue;
		PhysicsBehavior *physics = const_cast<Object *>(obj)->getPhysics();
		if (physics == nullptr)
			continue;

		JetTrack *track = nullptr;
		for (JetTrack &t : s_jets)
			if (t.drawID == d->getID()) { track = &t; break; }
		if (track == nullptr)
		{
			if ((Int)s_jets.size() >= 4 * MAX_JETS)
				continue;
			JetTrack nt;
			nt.drawID = d->getID();
			s_jets.push_back(nt);
			track = &s_jets.back();
		}
		JetTrack &t = *track;
		t.seenMs = nowMs;

		// manoeuvre load: change of the velocity vector per logic frame (turns and pull-ups), only at speed
		const Coord3D vel = *physics->getVelocity();
		const Real speed = sqrtf(vel.x * vel.x + vel.y * vel.y + vel.z * vel.z);
		if (frame != t.seenFrame)
		{
			const UnsignedInt frames = t.hasVel ? std::min<UnsignedInt>(frame - t.seenFrame, 4u) : 0u;
			Real raw = 0.0f;
			if (frames > 0 && speed >= s_minSpeed)
			{
				const Real ax = vel.x - t.lastVel.x, ay = vel.y - t.lastVel.y, az = vel.z - t.lastVel.z;
				raw = sqrtf(ax * ax + ay * ay + az * az) / (Real)frames;
			}
			t.load += (raw - t.load) * 0.5f;
			t.lastVel = vel;
			t.hasVel = true;
			t.seenFrame = frame;
		}

		// one roll per manoeuvre: crossing the threshold arms a roll, dropping well below re-arms
		const Bool hard = t.load >= s_loadThreshold;
		if (hard && t.armed && !t.vapor && nowMs >= t.cooldownUntilMs)
		{
			t.armed = false;
			if ((Real)rand() / (Real)RAND_MAX < s_chance)
			{
				t.vapor = true;
				t.vaporStartMs = nowMs;
			}
			if (s_log > 0)
				fprintf(stderr, "GX_JETVAPOR jet %u load %.2f speed %.2f -> %s\n", (unsigned)t.drawID, t.load, speed, t.vapor ? "vapor" : "no");
		}
		if (t.load < s_loadThreshold * 0.6f)
			t.armed = true;
		if (t.vapor)
		{
			const UnsignedInt age = nowMs - t.vaporStartMs;
			if ((age >= MIN_VAPOR_MS && t.load < s_loadThreshold * 0.7f) || age >= MAX_VAPOR_MS)
			{
				t.vapor = false;
				t.cooldownUntilMs = nowMs + COOLDOWN_MS;
			}
		}
		if (t.vapor)
			t.intensity = std::min(1.0f, t.intensity + dt / FADE_IN_S);
		else
			t.intensity = std::max(0.0f, t.intensity - dt / FADE_OUT_S);

		// visibility: hidden / shrouded / stealthed / far jets emit nothing
		const Coord3D *pos = d->getPosition();
		const Real dx = pos->x - camPos.X, dy = pos->y - camPos.Y, dz = pos->z - camPos.Z;
		const Bool visible = !d->isDrawableEffectivelyHidden() && !d->getFullyObscuredByShroud()
			&& d->getStealthLook() != STEALTHLOOK_INVISIBLE && dx * dx + dy * dy + dz * dz < MAX_CAMERA_DIST * MAX_CAMERA_DIST
			&& !camera->Cull_Sphere(SphereClass(Vector3(pos->x, pos->y, pos->z), 80.0f));
		const Real level = visible ? t.intensity * t.intensity * (3.0f - 2.0f * t.intensity) : 0.0f;
		if (level <= 0.01f)
		{
			if (t.blanket != INVALID_PARTICLE_SYSTEM_ID && !t.vapor && t.intensity <= 0.0f)
				releaseTrack(t);
			else
			{
				if (ParticleSystem *sys = t.blanket != INVALID_PARTICLE_SYSTEM_ID ? TheParticleSystemManager->findParticleSystem(t.blanket) : nullptr)
					sys->stop();
			}
			continue;
		}

		const GeometryInfo &geom = obj->getGeometryInfo();
		Real length = std::max(8.0f, 2.0f * geom.getMajorRadius());
		Real span = std::max(8.0f, 2.0f * geom.getMinorRadius());
		{
			// the model is usually larger than the collision geometry: size from the render object bounds
			Coord3D rp; Real radius = 0.0f; Matrix3D rm;
			if (d->clientOnly_getFirstRenderObjInfo(&rp, &radius, &rm) && radius > length * 0.5f)
			{
				const Real scale = radius / (length * 0.5f);
				length *= scale;
				span *= scale;
			}
		}
		const Real height = std::max(2.0f, geom.getMaxHeightAbovePosition());
		ParticleSystem *blanket = t.blanket != INVALID_PARTICLE_SYSTEM_ID ? TheParticleSystemManager->findParticleSystem(t.blanket) : nullptr;
		if (blanket == nullptr)
		{
			blanket = createBlanket(d, length, span, height);
			t.blanket = blanket ? blanket->getSystemID() : INVALID_PARTICLE_SYSTEM_ID;
			if (s_log > 0)
				fprintf(stderr, "GX_JETVAPOR start jet %u length %.1f span %.1f height %.1f at %.1f %.1f %.1f\n", (unsigned)t.drawID, length, span, height, pos->x, pos->y, pos->z);
		}
		if (blanket)
		{
			// puffs ride along with the jet (drift = its velocity, a little less so they shed off the trailing edge)
			blanket->m_driftVelocity.x = vel.x * 0.9f;
			blanket->m_driftVelocity.y = vel.y * 0.9f;
			blanket->m_driftVelocity.z = vel.z * 0.9f;
			setLook(blanket, 0.42f * level * s_alpha, 2, 9);
			blanket->setSizeMultiplier(0.75f + 0.25f * level);
			blanket->start();
		}
	}

	// forget jets that vanished (landed and removed, died, map reset)
	for (size_t i = 0; i < s_jets.size();)
	{
		if (nowMs - s_jets[i].seenMs > FORGET_MS)
		{
			releaseTrack(s_jets[i]);
			s_jets[i] = s_jets.back();
			s_jets.pop_back();
		}
		else
			++i;
	}

	if (s_log > 1 && nowMs - s_lastLogMs > 500)
	{
		s_lastLogMs = nowMs;
		for (const JetTrack &t : s_jets)
			fprintf(stderr, "GX_JETVAPOR jet %u load %.2f intensity %.2f vapor %d\n", (unsigned)t.drawID, t.load, t.intensity, (int)t.vapor);
	}
}
