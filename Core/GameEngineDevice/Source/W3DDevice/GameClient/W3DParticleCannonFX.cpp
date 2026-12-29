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
// GeneralsX @feature dhaap 28/12/2026 ModernParticleCannon: the strike of the particle cannon.
// The stock effect is a tube of twelve scrolling billboards, a lens flare on the ground and a few sprites. Here:
// - the beam is a volume drawn by CannonBeamPS (blinding core, turbulent sheath, energy streaming along it),
// - the ground is melted: a heat and burn map per strike (CPU, one step per logic frame) drawn by CannonGroundPS as a molten
//   furrow that cools through orange and red to black glass and stays; the same pass lights everything around the strike,
//   with shadows,
// - dust and vapour driven outward, clods, sparks, short arcs, hot air, a pressure ring, a shake that grows.
// The game logic is only read: the beams are the drawables it creates (W3DLaserDraw registers them), so replays, saves and the
// player's steering need nothing here. The stock parts stay alive and are shown in the classic view (GraphicsMaster).

#include "W3DDevice/GameClient/W3DParticleCannonFX.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <algorithm>
#include <vector>
#include "Common/GameType.h"
#include "Common/MapObject.h"
#include "Common/GlobalData.h"
#include "Common/GraphicsMaster.h"
#include "Common/GameUtility.h"
#include "Common/Player.h"
#include "Common/PlayerList.h"
#include "Common/ThingTemplate.h"
#include "GameClient/ClientRandomValue.h"
#include "GameClient/Drawable.h"
#include "GameClient/DrawableInfo.h"
#include "GameClient/GameClient.h"
#include "GameClient/ParticleSys.h"
#include "GameClient/Smudge.h"
#include "GameClient/View.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/LaserUpdate.h"
#include "GameLogic/PartitionManager.h"
#include "GameLogic/ScriptEngine.h"
#include "GameLogic/TerrainLogic.h"
#include "W3DDevice/GameClient/CameraShakeSystem.h"
#include "W3DDevice/GameClient/Module/W3DLaserDraw.h"
#include "W3DDevice/GameClient/W3DAssetManager.h"
#include "W3DDevice/GameClient/W3DDisplay.h"
#include "W3DDevice/GameClient/W3DDustTrails.h"
#include "W3DDevice/GameClient/W3DHeatHaze.h"
#include "W3DDevice/GameClient/W3DPostProcess.h"
#include "W3DDevice/GameClient/W3DScene.h"
#include "W3DDevice/GameClient/W3DVoxelDestruction.h"
#include "WW3D2/camera.h"
#include "WW3D2/coltest.h"
#include "WW3D2/dx8wrapper.h"
#include "WW3D2/scenedepth.h"
#include "WW3D2/softparticles.h"
#include "WW3D2/texture.h"
#include "WW3D2/ww3d.h"

namespace
{
	enum Role
	{
		ROLE_DUST,		///< dust driven outward along the ground
		ROLE_WISP,		///< thin smoke off the cooling furrow
		ROLE_VAPOUR,	///< pale vapour rising round the beam
		ROLE_CLOD,		///< earth thrown up
		ROLE_SPARK,		///< molten drops
		ROLE_COUNT
	};

	const Int MAP_SIZE = 512;				///< texels of a furrow map
	const Real MAP_TEXEL = 1.5f;			///< world units per texel
	const size_t MAX_FURROWS = 6;
	const Real FULL_RADIUS = 13.0f;			///< stock beam radius (OuterBeamWidth / 2)
	const UnsignedInt FALL_MS = 120;		///< the front needs this long from the sky to the ground
	const Real LIGHT_REACH = 230.0f;

	/// what a strike leaves on the ground
	struct Furrow
	{
		Real x0, y0;						///< world position of the map's corner
		std::vector<float> heat, burn;
		IDirect3DTexture8 *tex;
		Int hx0, hy0, hx1, hy1;				///< texels that may be hot (x1 / y1 exclusive), empty when cold
		Int ux0, uy0, ux1, uy1;				///< texels to upload
		Int bx0, by0, bx1, by1;				///< texels ever touched
		Real zMin, zMax;
		struct Spot { Real x, y; UnsignedInt frame; };
		std::vector<Spot> path;				///< where the beam has been, for the smoke
	};

	struct Beam
	{
		W3DLaserDraw *draw;
		Bool launch;						///< from the dish up
		Bool begun;							///< first seen
		Bool landed;						///< the front has reached the ground
		Bool seen;							///< not in the fog of war
		Bool wet;							///< over water
		Bool fading;
		UnsignedInt bornMs;
		Real width, lastWidth;				///< stock width scale
		Real power;							///< 0..1+
		Vector3 foot;						///< smoothed
		Vector3 goal;						///< where the logic has it
		Real touchZ, touchGoal;				///< top of what it hits
		ObjectID under, cutOf;				///< building in the beam, and the one cutZ belongs to
		Real cutZ;							///< how far down the beam has cut into it
		Bool restore;						///< read from a save: the furrow is laid again along the trail
		Real seed;
		Real owedDust, owedSpark, owedWisp;
		Vector3 colA, colB;
		Vector3 dust;
		Furrow *furrow;
	};

	struct SparkArc { Vector3 p[15]; Int count; Real life, age; Real gain; };

	std::vector<W3DLaserDraw *> s_lasers;
	std::vector<Beam> s_beams;
	std::vector<Furrow *> s_furrows;
	std::vector<SparkArc> s_arcs;
	ParticleSystemID s_sys[ROLE_COUNT] = {};
	const ParticleSystemTemplate *s_smokeT = nullptr, *s_fireT = nullptr;
	IDirect3DTexture8 *s_noise = nullptr;
	UnsignedInt s_lastFrame = 0, s_lastMs = 0;
	UnsignedInt s_landMs = 0;
	Real s_landSeen = 0.0f;
	Int s_missed = 0;						///< frames since the scene could draw the passes
	Bool s_passOk = FALSE;
	Bool s_loaded = FALSE, s_marked = FALSE, s_warmDraw = FALSE;
	Real s_day = 1.0f;

	const Int s_skip = getenv("GX_PCANNON_SKIP") ? atoi(getenv("GX_PCANNON_SKIP")) : 0;	// dev: 1 ground, 2 beam, 4 particles, 8 heat haze, 16 furrow upkeep, 32 height probe

	Real clamp01(Real x) { return x < 0.0f ? 0.0f : (x > 1.0f ? 1.0f : x); }
	Real smooth(Real a, Real b, Real x) { const Real t = clamp01((x - a) / (b - a)); return t * t * (3.0f - 2.0f * t); }
	Real mix(Real a, Real b, Real t) { return a + (b - a) * t; }
	Real groundAt(Real x, Real y) { return TheTerrainLogic ? TheTerrainLogic->getGroundHeight(x, y) : 0.0f; }
	Real rnd(Real a, Real b) { return GameClientRandomValueReal(a, b); }
	Real wrap(Real x) { return x - floorf(x); }
	UnsignedInt nowMs() { return WW3D::Get_Logic_Time_Milliseconds(); }

	/// the user wants it, whatever view is on: the strike goes on under the classic view
	Bool wanted() { return TheGlobalData != nullptr && !TheGlobalData->m_headless && GraphicsMaster::userModern(TheGlobalData->m_modernParticleCannon); }
	Bool shown() { return TheGlobalData != nullptr && TheGlobalData->isModernParticleCannon() && s_passOk; }

	// ---- tileable noise ----
	UnsignedInt hash(Int x, Int y, UnsignedInt seed)
	{
		UnsignedInt h = (UnsignedInt)x * 374761393u + (UnsignedInt)y * 668265263u + seed * 2246822519u;
		h = (h ^ (h >> 13)) * 1274126177u;
		return h ^ (h >> 16);
	}
	Real hash01(Int x, Int y, UnsignedInt seed) { return (Real)(hash(x, y, seed) & 0xffffu) / 65535.0f; }

	Real tileNoise(Real x, Real y, Int period, UnsignedInt seed)
	{
		const Int ix = (Int)floorf(x), iy = (Int)floorf(y);
		const Real fx = x - ix, fy = y - iy;
		const Real ux = fx * fx * fx * (fx * (fx * 6.0f - 15.0f) + 10.0f), uy = fy * fy * fy * (fy * (fy * 6.0f - 15.0f) + 10.0f);
		const Int x0 = ((ix % period) + period) % period, y0 = ((iy % period) + period) % period, x1 = (x0 + 1) % period, y1 = (y0 + 1) % period;
		return mix(mix(hash01(x0, y0, seed), hash01(x1, y0, seed), ux), mix(hash01(x0, y1, seed), hash01(x1, y1, seed), ux), uy);
	}

	Real tileFbm(Real u, Real v, Int period, Int octaves, UnsignedInt seed, Bool ridged)
	{
		Real sum = 0.0f, amp = 0.5f, total = 0.0f;
		for (Int o = 0; o < octaves; ++o)
		{
			Real n = tileNoise(u * period, v * period, period, seed + 17u * (UnsignedInt)o);
			if (ridged)
				n = 1.0f - fabsf(2.0f * n - 1.0f);
			sum += n * amp; total += amp;
			amp *= 0.5f; period *= 2;
		}
		return sum / total;
	}

	/// 1 on the borders between irregular cells, 0 inside them
	Real tileCracks(Real u, Real v, Int period, UnsignedInt seed)
	{
		const Real x = u * period, y = v * period;
		const Int ix = (Int)floorf(x), iy = (Int)floorf(y);
		Real d1 = 9.0f, d2 = 9.0f;
		for (Int j = -1; j <= 1; ++j)
			for (Int i = -1; i <= 1; ++i)
			{
				const Int cx = ((ix + i) % period + period) % period, cy = ((iy + j) % period + period) % period;
				const Real dx = ix + i + hash01(cx, cy, seed) - x, dy = iy + j + hash01(cx, cy, seed + 5u) - y;
				const Real d = sqrtf(dx * dx + dy * dy);
				if (d < d1) { d2 = d1; d1 = d; } else if (d < d2) d2 = d;
			}
		return 1.0f - clamp01((d2 - d1) * 2.6f);
	}

	Bool makeNoise()
	{
		if (s_noise != nullptr)
			return TRUE;
		LPDIRECT3DDEVICE8 pDev = DX8Wrapper::_Get_D3D_Device8();
		const Int N = 256, LEVELS = 6;
		if (pDev == nullptr || FAILED(pDev->CreateTexture(N, N, LEVELS, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &s_noise)) || s_noise == nullptr)
		{
			s_noise = nullptr;
			return FALSE;
		}
		std::vector<UnsignedByte> cur((size_t)N * N * 4), next;
		for (Int y = 0; y < N; ++y)
			for (Int x = 0; x < N; ++x)
			{
				const Real u = (x + 0.5f) / N, v = (y + 0.5f) / N;
				const Real wu = u + 0.05f * (tileNoise(u * 6.0f, v * 6.0f, 6, 91u) - 0.5f), wv = v + 0.05f * (tileNoise(u * 6.0f, v * 6.0f, 6, 97u) - 0.5f);
				const Real c[4] = { smooth(0.18f, 0.82f, tileFbm(u, v, 4, 5, 11u, FALSE)), smooth(0.2f, 0.8f, tileFbm(u, v, 9, 4, 23u, FALSE)),
					smooth(0.45f, 0.98f, tileFbm(wu, wv, 5, 4, 37u, TRUE)), tileCracks(wu, wv, 11, 53u) };
				UnsignedByte *p = &cur[((size_t)y * N + x) * 4];
				p[2] = (UnsignedByte)(c[0] * 255.0f + 0.5f); p[1] = (UnsignedByte)(c[1] * 255.0f + 0.5f);
				p[0] = (UnsignedByte)(c[2] * 255.0f + 0.5f); p[3] = (UnsignedByte)(c[3] * 255.0f + 0.5f);
			}
		Int n = N;
		for (Int l = 0; l < LEVELS; ++l)
		{
			D3DLOCKED_RECT lr;
			if (SUCCEEDED(s_noise->LockRect(l, &lr, nullptr, 0)))
			{
				for (Int y = 0; y < n; ++y)
					memcpy((BYTE *)lr.pBits + (size_t)y * lr.Pitch, &cur[(size_t)y * n * 4], (size_t)n * 4);
				s_noise->UnlockRect(l);
			}
			const Int h = n / 2;
			next.resize((size_t)h * h * 4);
			for (Int y = 0; y < h; ++y)
				for (Int x = 0; x < h; ++x)
					for (Int c = 0; c < 4; ++c)
						next[((size_t)y * h + x) * 4 + c] = (UnsignedByte)((cur[((size_t)2 * y * n + 2 * x) * 4 + c] + cur[((size_t)2 * y * n + 2 * x + 1) * 4 + c]
							+ cur[((size_t)(2 * y + 1) * n + 2 * x) * 4 + c] + cur[((size_t)(2 * y + 1) * n + 2 * x + 1) * 4 + c] + 2) / 4);
			cur.swap(next);
			n = h;
		}
		return TRUE;
	}

	// ---- furrow ----
	void freeFurrow(Furrow *f)
	{
		for (Beam &b : s_beams)
			if (b.furrow == f)
				b.furrow = nullptr;
		if (f->tex)
			f->tex->Release();
		delete f;
	}

	Furrow *newFurrow(const Vector3 &at)
	{
		LPDIRECT3DDEVICE8 pDev = DX8Wrapper::_Get_D3D_Device8();
		if (pDev == nullptr)
			return nullptr;
		if (s_furrows.size() >= MAX_FURROWS)
		{
			freeFurrow(s_furrows.front());
			s_furrows.erase(s_furrows.begin());
		}
		Furrow *f = new Furrow;
		f->tex = nullptr;
		if (FAILED(pDev->CreateTexture(MAP_SIZE, MAP_SIZE, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &f->tex)) || f->tex == nullptr)
		{
			delete f;
			return nullptr;
		}
		D3DLOCKED_RECT lr;
		if (SUCCEEDED(f->tex->LockRect(0, &lr, nullptr, 0)))
		{
			for (Int y = 0; y < MAP_SIZE; ++y)
				memset((BYTE *)lr.pBits + (size_t)y * lr.Pitch, 0, (size_t)MAP_SIZE * 4);
			f->tex->UnlockRect(0);
		}
		f->x0 = at.X - 0.5f * MAP_SIZE * MAP_TEXEL;
		f->y0 = at.Y - 0.5f * MAP_SIZE * MAP_TEXEL;
		f->heat.assign((size_t)MAP_SIZE * MAP_SIZE, 0.0f);
		f->burn.assign((size_t)MAP_SIZE * MAP_SIZE, 0.0f);
		f->hx0 = f->hy0 = f->ux0 = f->uy0 = f->bx0 = f->by0 = MAP_SIZE;
		f->hx1 = f->hy1 = f->ux1 = f->uy1 = f->bx1 = f->by1 = 0;
		f->zMin = f->zMax = at.Z;
		s_furrows.push_back(f);
		return f;
	}

	void grow(Int &x0, Int &y0, Int &x1, Int &y1, Int ax0, Int ay0, Int ax1, Int ay1)
	{
		x0 = std::min(x0, ax0); y0 = std::min(y0, ay0); x1 = std::max(x1, ax1); y1 = std::max(y1, ay1);
	}

	/// the beam stands here for one logic frame: radius of the melt, strength 0..1
	void melt(Furrow &f, const Vector3 &at, Real radius, Real strength)
	{
		if (radius < 0.5f || strength <= 0.0f || f.heat.empty())
			return;
		const Real reach = 2.6f * radius;
		const Int x0 = std::max(0, (Int)((at.X - reach - f.x0) / MAP_TEXEL)), x1 = std::min(MAP_SIZE, (Int)((at.X + reach - f.x0) / MAP_TEXEL) + 2);
		const Int y0 = std::max(0, (Int)((at.Y - reach - f.y0) / MAP_TEXEL)), y1 = std::min(MAP_SIZE, (Int)((at.Y + reach - f.y0) / MAP_TEXEL) + 2);
		if (x0 >= x1 || y0 >= y1)
			return;
		for (Int y = y0; y < y1; ++y)
			for (Int x = x0; x < x1; ++x)
			{
				const Real wx = f.x0 + (x + 0.5f) * MAP_TEXEL, wy = f.y0 + (y + 0.5f) * MAP_TEXEL;
				const Real dx = wx - at.X, dy = wy - at.Y;
				// ragged edge, fixed to the ground
				const Real rag = tileNoise(wx * 0.11f, wy * 0.11f, 4096, 7u) + 0.6f * tileNoise(wx * 0.27f, wy * 0.27f, 4096, 9u);
				const Real d = sqrtf(dx * dx + dy * dy) / (radius * (0.62f + 0.48f * rag));
				const size_t i = (size_t)y * MAP_SIZE + x;
				const Real h = 1.28f * strength * expf(-d * d * 1.1f);
				if (h > f.heat[i])
					f.heat[i] += (h - f.heat[i]) * 0.55f;
				// dust and grass scorch well outside the melt, more the longer the beam stays
				const Real b = strength * std::max(1.0f - smooth(0.75f, 1.25f, d), 0.62f * (1.0f - smooth(0.9f, 2.3f, d)));
				if (b > f.burn[i])
					f.burn[i] += (b - f.burn[i]) * 0.22f;
			}
		grow(f.hx0, f.hy0, f.hx1, f.hy1, x0, y0, x1, y1);
		grow(f.bx0, f.by0, f.bx1, f.by1, x0, y0, x1, y1);
		f.zMin = std::min(f.zMin, at.Z); f.zMax = std::max(f.zMax, at.Z);
	}

	/// one logic frame of cooling: fast while white hot, slow at the end; no two spots alike
	void cool(Furrow &f)
	{
		if (f.hx0 >= f.hx1)
			return;
		Bool hot = FALSE;
		for (Int y = f.hy0; y < f.hy1; ++y)
			for (Int x = f.hx0; x < f.hx1; ++x)
			{
				float &h = f.heat[(size_t)y * MAP_SIZE + x];
				if (h <= 0.0f)
					continue;
				const Real vary = 0.72f + 0.56f * hash01(x >> 2, y >> 2, 77u);
				h -= vary * (0.052f + 0.155f * h * h) / LOGICFRAMES_PER_SECOND;
				if (h <= 0.0f)
					h = 0.0f;
				else
					hot = TRUE;
			}
		grow(f.ux0, f.uy0, f.ux1, f.uy1, f.hx0, f.hy0, f.hx1, f.hy1);
		if (!hot)
		{
			f.hx0 = f.hy0 = MAP_SIZE;
			f.hx1 = f.hy1 = 0;
		}
	}

	void upload(Furrow &f)
	{
		if (f.ux0 >= f.ux1 || f.uy0 >= f.uy1 || f.tex == nullptr)
			return;
		RECT rc;
		rc.left = f.ux0; rc.top = f.uy0; rc.right = f.ux1; rc.bottom = f.uy1;
		D3DLOCKED_RECT lr;
		if (SUCCEEDED(f.tex->LockRect(0, &lr, &rc, 0)))
		{
			for (Int y = f.uy0; y < f.uy1; ++y)
			{
				DWORD *row = (DWORD *)((BYTE *)lr.pBits + (size_t)(y - f.uy0) * lr.Pitch);
				const float *h = &f.heat[(size_t)y * MAP_SIZE], *b = &f.burn[(size_t)y * MAP_SIZE];
				for (Int x = f.ux0; x < f.ux1; ++x)
					row[x - f.ux0] = 0xff000000u | ((DWORD)(clamp01(h[x] / 1.3f) * 255.0f + 0.5f) << 16) | ((DWORD)(clamp01(b[x]) * 255.0f + 0.5f) << 8);
			}
			f.tex->UnlockRect(0);
		}
		f.ux0 = f.uy0 = MAP_SIZE;
		f.ux1 = f.uy1 = 0;
	}

	// ---- particles: free flight, one shared system per role ----
	void key(ParticleSystem *sys, Int i, Real alpha, Real frame)
	{
		sys->m_alphaKey[i].var.setRange(alpha, alpha);
		sys->m_alphaKey[i].frame = (UnsignedInt)frame;
	}

	void colour(ParticleSystem *sys, Int i, Real r, Real g, Real b, Real frame)
	{
		sys->m_colorKey[i].color.red = r; sys->m_colorKey[i].color.green = g; sys->m_colorKey[i].color.blue = b;
		sys->m_colorKey[i].frame = (UnsignedInt)frame;
	}

	void velocity(ParticleSystem *sys, Real vx, Real vy, Real vz)
	{
		sys->m_emissionVelocity.ortho.x.setRange(vx, vx);
		sys->m_emissionVelocity.ortho.y.setRange(vy, vy);
		sys->m_emissionVelocity.ortho.z.setRange(vz, vz);
	}

	ParticleSystem *roleSystem(Int role)
	{
		if (s_sys[role] != INVALID_PARTICLE_SYSTEM_ID)
			if (ParticleSystem *old = TheParticleSystemManager->findParticleSystem(s_sys[role]))
				return old;
		const Bool spark = role == ROLE_SPARK;
		const ParticleSystemTemplate *tmpl = spark ? s_fireT : s_smokeT;
		ParticleSystem *sys = tmpl ? TheParticleSystemManager->createParticleSystem(tmpl, FALSE) : nullptr;
		s_sys[role] = sys ? sys->getSystemID() : INVALID_PARTICLE_SYSTEM_ID;
		if (sys == nullptr)
			return nullptr;
		GraphicsMaster::markModernOnly((UnsignedInt)sys->getSystemID());
		sys->m_particleType = ParticleSystemInfo::PARTICLE;
		sys->m_shaderType = spark ? ParticleSystemInfo::ADDITIVE : ParticleSystemInfo::ALPHA;
		sys->m_priority = CRITICAL;
		sys->m_startSizeRate.setRange(0.0f, 0.0f);
		sys->m_sizeRate.setRange(0.0f, 0.0f);
		sys->m_sizeRateDamping.setRange(0.97f, 0.98f);
		sys->m_velDamping.setRange(0.93f, 0.95f);
		sys->m_angleZ.setRange(-0.8f, 0.8f);
		sys->m_angularRateZ.setRange(-0.008f, 0.008f);
		sys->m_angularDamping.setRange(0.99f, 0.99f);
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
		velocity(sys, 0.0f, 0.0f, 0.0f);
		for (Int i = 0; i < MAX_KEYFRAMES; ++i)
		{
			key(sys, i, 0.0f, 0.0f);
			colour(sys, i, 0.5f, 0.5f, 0.5f, 0.0f);
		}
		sys->setBlastReactive(FALSE);
		sys->setSaveable(FALSE);
		sys->setSystemLifetime(0x3fffffff);
		sys->stop();
		sys->setShortSoftFade(TRUE);
		sys->m_particleTypeName = "GXSmokeFB.tga";
		switch (role)
		{
			case ROLE_DUST:
				sys->setFlipbook(4, 4, 0.05f, 0.75f);
				sys->m_velDamping.setRange(0.925f, 0.95f);
				sys->m_driftVelocity.z = 0.05f;
				break;
			case ROLE_VAPOUR:
				sys->setFlipbook(4, 4, 0.1f, 0.95f);
				sys->m_velDamping.setRange(0.975f, 0.985f);
				break;
			case ROLE_WISP:
				sys->setFlipbook(4, 4, 0.05f, 0.95f);
				sys->m_velDamping.setRange(0.985f, 0.992f);
				break;
			case ROLE_CLOD:
				sys->m_particleTypeName = "EXCloud01.tga";
				sys->m_velDamping.setRange(0.978f, 0.988f);
				sys->m_gravity = -0.13f;
				break;
			case ROLE_SPARK:
				sys->m_particleTypeName = "GXSparkFB.tga";
				sys->setFlipbook(2, 4);
				sys->setMotionSprite(TRUE);
				sys->m_velDamping.setRange(0.962f, 0.975f);
				sys->m_gravity = -0.14f;
				sys->m_angularRateZ.setRange(0.0f, 0.0f);
				break;
			default: break;
		}
		return sys;
	}

	void emit(ParticleSystem *sys, Real x, Real y, Real z)
	{
		if (s_skip & 4)
			return;
		const Coord3D p = { x, y, z };
		sys->emitModern(p, p, 1);
	}

	/// dust driven outward; hard = the first blow
	void throwDust(const Beam &b, Int count, Bool hard)
	{
		ParticleSystem *sys = roleSystem(ROLE_DUST);
		if (sys == nullptr)
			return;
		const Real light = mix(0.45f, 0.92f, s_day);
		for (Int i = 0; i < count; ++i)
		{
			const Real a = hard ? 6.2832f * ((Real)i + rnd(0.0f, 1.0f)) / (Real)count : rnd(0.0f, 6.2832f);
			const Real v = hard ? rnd(2.4f, 8.2f) : rnd(1.6f, 4.6f), life = hard ? rnd(50.0f, 95.0f) : rnd(36.0f, 74.0f);
			const Real r0 = hard ? 6.0f : rnd(5.0f, 11.0f);
			const Real x = b.foot.X + cosf(a) * r0, y = b.foot.Y + sinf(a) * r0, size = hard ? rnd(9.0f, 24.0f) : rnd(7.0f, 14.0f);
			sys->m_lifetime.setRange(life, life);
			sys->m_startSize.setRange(size, size);
			const Real gain = hard ? rnd(0.5f, 0.95f) : rnd(0.35f, 0.7f);
			sys->m_sizeRate.setRange(gain, gain);
			const Real top = b.wet ? (hard ? 0.24f : 0.16f) : (hard ? 0.32f : 0.26f);
			key(sys, 0, 0.0f, 0.0f); key(sys, 1, top, 4.0f); key(sys, 2, 0.72f * top, 0.45f * life); key(sys, 3, 0.0f, life);
			const Real tone = light * rnd(0.82f, 1.05f);
			for (Int c = 0; c < 2; ++c)
				colour(sys, c, b.dust.X * tone, b.dust.Y * tone * 0.96f, b.dust.Z * tone * 0.90f, (Real)c);
			velocity(sys, cosf(a) * v, sinf(a) * v, hard ? rnd(0.05f, 0.75f) : rnd(0.0f, 0.55f));
			emit(sys, x, y, (b.wet ? b.foot.Z : groundAt(x, y)) + 0.22f * size);
		}
	}

	void throwVapour(const Beam &b, Int count)
	{
		ParticleSystem *sys = roleSystem(ROLE_VAPOUR);
		if (sys == nullptr)
			return;
		for (Int i = 0; i < count; ++i)
		{
			const Real a = rnd(0.0f, 6.2832f), r = rnd(5.0f, 15.0f), life = rnd(50.0f, 95.0f), size = rnd(7.0f, 13.0f), gain = rnd(0.35f, 0.6f);
			sys->m_lifetime.setRange(life, life);
			sys->m_startSize.setRange(size, size);
			sys->m_sizeRate.setRange(gain, gain);
			const Real top = b.wet ? 0.30f : 0.15f;
			key(sys, 0, 0.0f, 0.0f); key(sys, 1, top, 9.0f); key(sys, 2, 0.6f * top, 0.5f * life); key(sys, 3, 0.0f, life);
			const Real tone = mix(0.34f, 0.72f, s_day) * rnd(0.9f, 1.1f);
			for (Int c = 0; c < 2; ++c)
				colour(sys, c, tone, tone, tone * 1.03f, (Real)c);
			velocity(sys, cosf(a) * 0.35f, sinf(a) * 0.35f, rnd(0.7f, 1.9f));
			emit(sys, b.foot.X + cosf(a) * r, b.foot.Y + sinf(a) * r, b.touchZ + 0.4f * size);
		}
	}

	void throwSparks(const Beam &b, Int count, Real force)
	{
		ParticleSystem *sys = roleSystem(ROLE_SPARK);
		if (sys == nullptr)
			return;
		for (Int i = 0; i < count; ++i)
		{
			const Real a = rnd(0.0f, 6.2832f), tilt = rnd(0.25f, 1.45f), u = rnd(0.0f, 1.0f), v = force * (1.8f + 5.4f * u * u), life = rnd(14.0f, 44.0f);
			const Real size = rnd(3.0f, 7.5f);
			sys->m_lifetime.setRange(life, life);
			sys->m_startSize.setRange(size, size);
			colour(sys, 0, 0.92f, 0.95f, 1.0f, 0.0f);
			colour(sys, 1, 1.0f, 0.80f, 0.48f, 0.22f * life);
			colour(sys, 2, 0.95f, 0.42f, 0.12f, 0.65f * life);
			colour(sys, 3, 0.0f, 0.0f, 0.0f, life);
			key(sys, 0, 1.0f, 0.0f); key(sys, 1, 0.9f, 0.7f * life); key(sys, 2, 0.0f, life);
			velocity(sys, cosf(a) * sinf(tilt) * v, sinf(a) * sinf(tilt) * v, cosf(tilt) * v + 0.4f);
			emit(sys, b.foot.X + cosf(a) * 4.0f, b.foot.Y + sinf(a) * 4.0f, b.touchZ + 2.0f);
		}
	}

	void throwClods(const Beam &b, Int count, Real force)
	{
		ParticleSystem *sys = b.wet ? nullptr : roleSystem(ROLE_CLOD);
		if (sys == nullptr)
			return;
		for (Int i = 0; i < count; ++i)
		{
			const Real a = rnd(0.0f, 6.2832f), tilt = rnd(0.2f, 1.1f), v = force * rnd(1.8f, 5.6f), life = rnd(28.0f, 62.0f), tone = rnd(0.16f, 0.42f) * mix(0.5f, 1.0f, s_day);
			const Real big = rnd(0.0f, 1.0f);
			sys->m_lifetime.setRange(life, life);
			sys->m_startSize.setRange(0.7f + 1.7f * big * big, 0.9f + 1.9f * big * big);
			for (Int c = 0; c < 2; ++c)
				colour(sys, c, b.dust.X * tone, b.dust.Y * tone * 0.92f, b.dust.Z * tone * 0.84f, (Real)c);
			key(sys, 0, 1.0f, 0.0f); key(sys, 1, 1.0f, 0.75f * life); key(sys, 2, 0.0f, life);
			velocity(sys, cosf(a) * sinf(tilt) * v, sinf(a) * sinf(tilt) * v, cosf(tilt) * v);
			emit(sys, b.foot.X + cosf(a) * 7.0f, b.foot.Y + sinf(a) * 7.0f, b.foot.Z + 1.5f);
		}
	}

	/// smoke off the furrow where it is still hot
	void smoulder(Furrow &f, UnsignedInt now)
	{
		if (f.path.empty())
			return;
		ParticleSystem *sys = roleSystem(ROLE_WISP);
		const Furrow::Spot &s = f.path[(size_t)GameClientRandomValue(0, (Int)f.path.size() - 1)];
		const Real age = (Real)(now - s.frame) / LOGICFRAMES_PER_SECOND;
		if (sys == nullptr || age < 0.6f || age > 15.0f || rnd(0.0f, 1.0f) > 1.0f - smooth(6.0f, 15.0f, age) * 0.75f)
			return;
		const Real x = s.x + rnd(-10.0f, 10.0f), y = s.y + rnd(-10.0f, 10.0f), life = rnd(70.0f, 130.0f), size = rnd(4.0f, 9.0f), gain = rnd(0.22f, 0.42f);
		sys->m_lifetime.setRange(life, life);
		sys->m_startSize.setRange(size, size);
		sys->m_sizeRate.setRange(gain, gain);
		const Real top = 0.36f * (1.0f - 0.5f * smooth(5.0f, 15.0f, age));
		key(sys, 0, 0.0f, 0.0f); key(sys, 1, top, 12.0f); key(sys, 2, 0.55f * top, 0.5f * life); key(sys, 3, 0.0f, life);
		const Real tone = mix(0.16f, 0.30f, smooth(1.0f, 10.0f, age)) * mix(0.6f, 1.0f, s_day) * rnd(0.85f, 1.15f);
		for (Int c = 0; c < 2; ++c)
			colour(sys, c, tone, tone * 0.97f, tone * 0.94f, (Real)c);
		Real wx = 0.10f, wy = 0.13f;
		if (TheScriptEngine != nullptr)
		{
			const BreezeInfo &info = TheScriptEngine->getBreezeInfo();
			const Real len = sqrtf(info.m_directionVec.x * info.m_directionVec.x + info.m_directionVec.y * info.m_directionVec.y);
			if (len > 0.001f) { wx = 0.17f * info.m_directionVec.x / len; wy = 0.17f * info.m_directionVec.y / len; }
		}
		velocity(sys, wx + rnd(-0.05f, 0.05f), wy + rnd(-0.05f, 0.05f), rnd(0.45f, 1.0f));
		emit(sys, x, y, groundAt(x, y) + 0.3f * size);
	}

	/// a short arc from the strike to the ground near it
	void addArc(const Beam &b)
	{
		if (s_arcs.size() >= 5)
			return;
		SparkArc arc;
		const Real a = rnd(0.0f, 6.2832f), reach = rnd(11.0f, 30.0f);
		const Vector3 from(b.foot.X + rnd(-2.0f, 2.0f), b.foot.Y + rnd(-2.0f, 2.0f), b.touchZ + rnd(3.0f, 22.0f));
		Vector3 to(b.foot.X + cosf(a) * reach, b.foot.Y + sinf(a) * reach, 0.0f);
		to.Z = (b.wet ? b.foot.Z : groundAt(to.X, to.Y)) + 0.4f;
		arc.count = 15;
		for (Int i = 0; i < arc.count; ++i)
		{
			const Real t = (Real)i / (arc.count - 1), k = sinf(3.1416f * t) * reach * 0.13f;
			arc.p[i] = from + (to - from) * t;
			arc.p[i].X += rnd(-k, k); arc.p[i].Y += rnd(-k, k); arc.p[i].Z += k * 0.7f + rnd(-0.6f * k, 0.6f * k);
		}
		arc.age = 0.0f;
		arc.life = rnd(2.0f, 5.0f);
		arc.gain = rnd(0.7f, 1.2f);
		s_arcs.push_back(arc);
	}

	Bool inFog(const Vector3 &p)
	{
		Player *player = rts::getObservedOrLocalPlayer();
		if (ThePartitionManager == nullptr || player == nullptr)
			return FALSE;
		const Coord3D c = { p.X, p.Y, p.Z };
		return ThePartitionManager->getShroudStatusForPlayer(player->getPlayerIndex(), &c) != CELLSHROUD_CLEAR;
	}

	/// height of whatever the beam hits first; under: the building, if it is one
	Real topAt(const Vector3 &foot, ObjectID &under)
	{
		under = INVALID_ID;
		if (W3DDisplay::m_3DScene == nullptr)
			return foot.Z;
		CastResultStruct result;
		LineSegClass ray(Vector3(foot.X, foot.Y, foot.Z + 160.0f), Vector3(foot.X, foot.Y, foot.Z));
		RayCollisionTestClass test(ray, &result, COLL_TYPE_ALL);
		if (!W3DDisplay::m_3DScene->castRay(test, FALSE, (Int)(PICK_TYPE_SELECTABLE | PICK_TYPE_FORCEATTACKABLE)) || result.StartBad)
			return foot.Z;
		if (test.CollidedRenderObj != nullptr)
			if (const DrawableInfo *info = (const DrawableInfo *)test.CollidedRenderObj->Get_User_Data())
				if (info->m_drawable != nullptr && info->m_drawable->getObject() != nullptr && info->m_drawable->getObject()->isKindOf(KINDOF_STRUCTURE))
					under = info->m_drawable->getObject()->getID();
		return std::max(foot.Z, foot.Z + 160.0f * (1.0f - result.Fraction));
	}

	/// GeneralsX @feature dhaap 29/12/2026 the beam cuts into a building: a bite every few frames, always out of what stands highest under
	/// it, so it goes down through the floors where it lingers and leaves a slot where it moves (W3DVoxelDestruction; the health
	/// of the building limits what may go). Returns the height the beam reaches now.
	Real burnBuilding(Beam &b, UnsignedInt now, Real top)
	{
		Object *obj = b.under != INVALID_ID ? TheGameLogic->findObjectByID(b.under) : nullptr;
		Drawable *d = obj ? obj->getDrawable() : nullptr;
		if (d == nullptr)
		{
			b.cutOf = INVALID_ID;
			return top;
		}
		if (b.cutOf != b.under)
		{
			b.cutOf = b.under;
			b.cutZ = top;
		}
		if (now % 4 == 0 && b.power > 0.3f)
		{
			Vector3 at(b.goal.X, b.goal.Y, top);
			if (W3DVoxelDestruction::burnDown(obj, d, b.goal, 3.4f + 3.2f * b.width, at))
			{
				b.cutZ = at.Z;
				throwSparks(b, 5, 0.9f);
				if (now % 8 == 0)
					throwDust(b, 2, FALSE);
			}
			else
				b.cutZ = W3DVoxelDestruction::isCarved(obj, Vector3(b.goal.X, b.goal.Y, top - 1.5f)) ? b.goal.Z : top;
		}
		return std::max(b.goal.Z, std::min(top, b.cutZ));
	}

	/// a save made during the strike: the logic leaves a chain of burning remnants behind the beam and saves them; the furrow is
	/// melted again along them, the older ones cooled down
	void restoreFurrow(Beam &b)
	{
		b.restore = FALSE;
		std::vector<std::pair<ObjectID, Vector3> > trail;
		for (Object *o = TheGameLogic->getFirstObject(); o != nullptr; o = o->getNextObject())
			if (o->getTemplate() != nullptr && strstr(o->getTemplate()->getName().str(), "TrailRemnant") != nullptr)
			{
				const Coord3D *p = o->getPosition();
				trail.push_back(std::make_pair(o->getID(), Vector3(p->x, p->y, p->z)));
			}
		std::sort(trail.begin(), trail.end(), [](const std::pair<ObjectID, Vector3> &x, const std::pair<ObjectID, Vector3> &y) { return x.first < y.first; });
		if (trail.empty() || b.wet || (b.furrow == nullptr && (b.furrow = newFurrow(b.goal)) == nullptr))
			return;
		Vector3 last = trail.front().second;
		for (const auto &t : trail)
		{
			const Vector3 step = t.second - last;
			const Int n = step.Length() < 60.0f ? std::max(1, (Int)(step.Length() / 4.0f)) : 1;	// (another cannon's trail: no line across)
			for (Int k = 1; k <= n; ++k)
			{
				const Vector3 p = n > 1 ? last + step * ((Real)k / n) : t.second;
				const Real uneven = 0.70f + 0.75f * tileNoise(p.X * 0.045f, p.Y * 0.045f, 4096, 31u);
				for (Int j = 0; j < 8; ++j)
					melt(*b.furrow, p, 13.0f * uneven, 1.0f);
				for (Int j = 0; j < 4; ++j)
					cool(*b.furrow);
			}
			last = t.second;
		}
	}

	const LaserUpdate *laserUpdate(W3DLaserDraw *draw)
	{
		static NameKeyType key_LaserUpdate = NAMEKEY("LaserUpdate");
		Drawable *d = draw->getOrbitalDrawable();
		return d ? (const LaserUpdate *)d->findClientUpdateModule(key_LaserUpdate) : nullptr;
	}

	/// the first blow
	void land(Beam &b)
	{
		b.landed = TRUE;
		b.power = 0.55f;
		if (!b.seen)
			return;
		throwDust(b, 150, TRUE);
		throwVapour(b, 16);
		throwSparks(b, 90, 1.25f);
		throwClods(b, 70, 1.15f);
		for (Int i = 0; i < 3; ++i)
			addArc(b);
		if (TheSmudgeManager != nullptr && TheSmudgeManager->getHardwareSupport() && TheGlobalData->m_shockwaveDistortion && !GraphicsMaster::isClassic())
		{
			ScreenDistortionInfo info;
			info.m_radius = 190.0f;
			info.m_pullTimeMs = 0;
			info.m_waveTimeMs = 620;
			info.m_pullStrength = 0.0f;
			info.m_waveStrength = 0.07f;
			info.m_waveWidth = 0.10f;
			const Coord3D at = { b.foot.X, b.foot.Y, b.foot.Z };
			W3DDustTrails::claimRing(at);
			TheSmudgeManager->addScreenDistortion(Vector3(b.foot.X, b.foot.Y, b.foot.Z + 4.0f), info);
		}
		s_landMs = nowMs();
		s_landSeen = 0.0f;
		if (TheTacticalView != nullptr)
		{
			const Coord2D look = TheTacticalView->getPosition2D();
			const Real dx = look.x - b.foot.X, dy = look.y - b.foot.Y;
			s_landSeen = 1.0f - smooth(350.0f, 1000.0f, sqrtf(dx * dx + dy * dy));
			if (!GraphicsMaster::isClassic())
				CameraShakerSystem.Add_Camera_Shake(b.foot, 900.0f, 0.55f, 0.42f * TheGlobalData->m_cameraShakeScale);
		}
	}

	/// one logic frame of a strike on the ground
	void stepStrike(Beam &b, UnsignedInt now)
	{
		if (!b.landed)
		{
			if (nowMs() - b.bornMs < FALL_MS)
				return;
			land(b);
		}
		b.touchGoal = s_skip & 32 ? b.goal.Z : burnBuilding(b, now, topAt(b.goal, b.under));
		if (!b.seen)
			return;
		const Real p = b.power;
		if (b.restore)
			restoreFurrow(b);
		if (!b.wet)
		{
			if (b.furrow == nullptr)
				b.furrow = newFurrow(b.goal);
			if (b.furrow != nullptr && b.touchGoal < b.goal.Z + 6.0f)	// not through a roof
			{
				// (the cut wanders and widens with the ground)
				const Real uneven = 0.70f + 0.75f * tileNoise(b.goal.X * 0.045f, b.goal.Y * 0.045f, 4096, 31u);
				melt(*b.furrow, b.goal, 13.0f * uneven * (0.35f + 0.65f * b.width), clamp01(0.35f + 0.8f * b.width) * clamp01(b.power * 1.6f));
				std::vector<Furrow::Spot> &path = b.furrow->path;
				const Furrow::Spot s = { b.goal.X, b.goal.Y, now };
				if (path.empty() || fabsf(path.back().x - s.x) + fabsf(path.back().y - s.y) > 5.0f)
					path.push_back(s);
				else
					path.back() = s;
			}
		}
		b.owedDust += p * (b.wet ? 1.6f : 2.4f);
		if (b.owedDust >= 1.0f) { const Int n = (Int)b.owedDust; throwDust(b, n, FALSE); b.owedDust -= n; }
		if (rnd(0.0f, 1.0f) < p * (b.wet ? 0.9f : 0.42f))
			throwVapour(b, 1);
		b.owedSpark += p * 2.4f;
		if (b.owedSpark >= 1.0f) { const Int n = (Int)b.owedSpark; throwSparks(b, n, 0.62f); b.owedSpark -= n; }
		if (rnd(0.0f, 1.0f) < 0.10f * p)	// the melt spits
		{
			throwSparks(b, GameClientRandomValue(10, 26), 1.0f);
			throwClods(b, GameClientRandomValue(4, 12), 0.95f);
			throwDust(b, 5, FALSE);
		}
		if (rnd(0.0f, 1.0f) < 0.16f * p)
			addArc(b);
		if (now % 12 == 0 && p > 0.3f && !(s_skip & 8))
			W3DHeatHaze::addBurst(Vector3(b.foot.X, b.foot.Y, b.foot.Z), 105.0f);
		// the stock strike does not shake the camera at all: a tremble that grows with the beam, well under a tank shell's kick
		if (now % 5 == 0 && !GraphicsMaster::isClassic())
			CameraShakerSystem.Add_Camera_Shake(b.foot, 700.0f, 0.30f, 0.10f * p * b.width * TheGlobalData->m_cameraShakeScale);
	}

	/// the beam as it is drawn this frame
	void follow(Beam &b, Real dt)
	{
		const LaserUpdate *u = laserUpdate(b.draw);
		if (u == nullptr)
			return;
		const Coord3D &s = *u->getStartPos(), &e = *u->getEndPos();
		if (s.z == e.z && s.x == e.x)
			return;	// not placed yet
		const UnsignedInt ms = nowMs();
		const Coord3D &foot = s.z < e.z ? s : e;
		b.goal.Set(foot.x, foot.y, foot.z);
		b.lastWidth = b.width;
		b.width = u->getWidthScale();
		if (!b.begun)
		{
			b.begun = TRUE;
			b.launch = s.z < e.z;
			b.bornMs = ms;
			b.foot = b.goal;
			b.touchZ = b.touchGoal = foot.z;
			b.lastWidth = b.width;
			b.seed = rnd(0.0f, 1.0f);
			if (b.width > 0.2f && !b.launch)
			{
				b.restore = TRUE;
				b.landed = TRUE;	// a save made during the strike: it goes on, without the first blow
				b.bornMs = ms - 1000;
			}
			// the general's colour: the outer colour of the stock beam (blue, or the superweapon general's magenta)
			Real r = 0.0f, g = 0.0f, bl = 1.0f, a = 1.0f;
			GameGetColorComponentsReal(b.draw->getOuterColour(), &r, &g, &bl, &a);
			b.colA.Set(mix(0.36f, 0.95f, r), mix(0.60f, 0.45f, r) + 0.2f * g, 1.0f);
			b.colB.Set(mix(0.27f, 0.80f, r), mix(0.22f, 0.12f, r) + 0.3f * g, 1.0f);
			Real amount;
			if (!W3DDustTrails::groundDust(foot.x, foot.y, amount, b.dust.X, b.dust.Y, b.dust.Z))
				b.dust.Set(0.60f, 0.57f, 0.53f);
		}
		const Real k = 1.0f - expf(-dt * 14.0f);
		b.foot += (b.goal - b.foot) * k;
		b.touchZ += (b.touchGoal - b.touchZ) * (1.0f - expf(-dt * 22.0f));
		if (b.width < b.lastWidth - 1e-5f)
			b.fading = TRUE;
		else if (b.width > b.lastWidth + 1e-5f)
			b.fading = FALSE;
		Real p = b.fading ? 0.22f + 0.78f * b.width : 0.55f + 0.45f * smooth(0.0f, 0.9f, b.width);
		if (b.fading)
			p *= smooth(0.0f, 0.10f, b.width);
		if (!b.launch && !b.landed)
			p = 0.0f;
		b.power = p;
	}

	Beam *findBeam(W3DLaserDraw *draw)
	{
		for (Beam &b : s_beams)
			if (b.draw == draw)
				return &b;
		return nullptr;
	}

	Real flicker(const Beam &b)
	{
		const Real t = (Real)(nowMs() % 600000u) * 0.001f + 40.0f * b.seed;
		return 1.0f + 0.10f * sinf(t * 31.0f) * sinf(t * 7.3f + 1.0f) + 0.08f * sinf(t * 53.0f + 2.0f * sinf(t * 11.0f)) + 0.05f * sinf(t * 97.0f);
	}

	/// a new contact burns brighter for a moment
	Real surge(const Beam &b)
	{
		return b.landed || b.launch ? 1.0f + 2.0f * expf(-(Real)(nowMs() - b.bornMs - (b.launch ? 0 : FALL_MS)) / 240.0f) : 0.0f;
	}

	// ---- drawing ----
	Vector3 toView(const Vector3 &p)
	{
		const Matrix3D &cam = SceneDepthClass::Get_Camera_Transform();
		const Vector3 d(p.X - cam[0][3], p.Y - cam[1][3], p.Z - cam[2][3]);
		return Vector3(cam[0][0] * d.X + cam[1][0] * d.Y + cam[2][0] * d.Z, cam[0][1] * d.X + cam[1][1] * d.Y + cam[2][1] * d.Z,
			cam[0][2] * d.X + cam[1][2] * d.Y + cam[2][2] * d.Z);
	}

	/// view position -> clip space x, y (as the depth passes rebuild it); the caller checks -v.Z
	void toClip(const Vector3 &v, Real &x, Real &y)
	{
		const Vector4 &recon = SceneDepthClass::Get_Reconstruct();
		const Real id = 1.0f / std::max(-v.Z, 0.01f);
		x = 2.0f * (v.X * id - recon.Y) / recon.X - 1.0f;
		y = 1.0f - 2.0f * (v.Y * id - recon.W) / recon.Z;
	}

	struct ClipRect
	{
		Real x0 = 1.0f, y0 = 1.0f, x1 = -1.0f, y1 = -1.0f;
		void add(Real x, Real y, Real rx, Real ry) { x0 = std::min(x0, x - rx); x1 = std::max(x1, x + rx); y0 = std::min(y0, y - ry); y1 = std::max(y1, y + ry); }
		Bool clip() { x0 = std::max(x0, -1.0f); y0 = std::max(y0, -1.0f); x1 = std::min(x1, 1.0f); y1 = std::min(y1, 1.0f); return x0 < x1 && y0 < y1; }
	};

	ClipRect boxRect(const Vector3 &lo, const Vector3 &hi)
	{
		ClipRect r;
		for (Int i = 0; i < 8; ++i)
		{
			const Vector3 v = toView(Vector3((i & 1) ? hi.X : lo.X, (i & 2) ? hi.Y : lo.Y, (i & 4) ? hi.Z : lo.Z));
			if (-v.Z < 4.0f)
			{
				r.x0 = r.y0 = -1.0f; r.x1 = r.y1 = 1.0f;
				return r;
			}
			Real x, y;
			toClip(v, x, y);
			r.add(x, y, 0.0f, 0.0f);
		}
		return r;
	}

	void setSampler(Int stage, Bool linear, Bool wrapped, Bool mips)
	{
		DX8Wrapper::Set_DX8_Texture_Stage_State(stage, D3DTSS_ADDRESSU, wrapped ? D3DTADDRESS_WRAP : D3DTADDRESS_CLAMP);
		DX8Wrapper::Set_DX8_Texture_Stage_State(stage, D3DTSS_ADDRESSV, wrapped ? D3DTADDRESS_WRAP : D3DTADDRESS_CLAMP);
		DX8Wrapper::Set_DX8_Texture_Stage_State(stage, D3DTSS_MINFILTER, linear ? D3DTEXF_LINEAR : D3DTEXF_POINT);
		DX8Wrapper::Set_DX8_Texture_Stage_State(stage, D3DTSS_MAGFILTER, linear ? D3DTEXF_LINEAR : D3DTEXF_POINT);
		DX8Wrapper::Set_DX8_Texture_Stage_State(stage, D3DTSS_MIPFILTER, mips ? D3DTEXF_LINEAR : D3DTEXF_NONE);
	}

	void setCamera(LPDIRECT3DDEVICE8 pDev, Int reg)
	{
		const Matrix3D &cam = SceneDepthClass::Get_Camera_Transform();
		const float rows[12] = { cam[0][0], cam[0][1], cam[0][2], cam[0][3], cam[1][0], cam[1][1], cam[1][2], cam[1][3], cam[2][0], cam[2][1], cam[2][2], cam[2][3] };
		pDev->SetPixelShaderConstant(reg, rows, 3);
	}

	Real linearOf(Real c) { return powf(clamp01(c), 2.2f); }
}

void W3DParticleCannonFX::addLaser(W3DLaserDraw *draw)
{
	const Drawable *d = draw ? draw->getOrbitalDrawable() : nullptr;
	if (d == nullptr || d->getTemplate() == nullptr || strstr(d->getTemplate()->getName().str(), "OrbitalLaser") == nullptr)
		return;
	s_lasers.push_back(draw);
}

void W3DParticleCannonFX::removeLaser(W3DLaserDraw *draw)
{
	s_lasers.erase(std::remove(s_lasers.begin(), s_lasers.end(), draw), s_lasers.end());
	for (size_t i = 0; i < s_beams.size();)
		if (s_beams[i].draw == draw)
			s_beams.erase(s_beams.begin() + i);
		else
			++i;
}

void W3DParticleCannonFX::reset()
{
	s_beams.clear();	// (the drawables go with the match and take themselves off s_lasers)
	s_arcs.clear();
	while (!s_furrows.empty())
	{
		freeFurrow(s_furrows.back());
		s_furrows.pop_back();
	}
	for (ParticleSystemID &id : s_sys)
		id = INVALID_PARTICLE_SYSTEM_ID;
	s_smokeT = s_fireT = nullptr;
	s_loaded = s_marked = FALSE;
	s_passOk = FALSE;
	s_landSeen = 0.0f;
	if (s_noise != nullptr)
		s_noise->Release();
	s_noise = nullptr;
}

// one particle of every role, the noise, a furrow map and the three shaders are used once behind the loading screen
void W3DParticleCannonFX::warm()
{
	if (!shown() && !(TheGlobalData != nullptr && TheGlobalData->isModernParticleCannon()))
		return;
	if (s_smokeT == nullptr || s_fireT == nullptr || TheTacticalView == nullptr || TheParticleSystemManager == nullptr)
		return;
	s_warmDraw = makeNoise();
	const Coord2D look = TheTacticalView->getPosition2D();
	Beam b = {};
	b.foot.Set(look.x, look.y, groundAt(look.x, look.y));
	b.touchZ = b.foot.Z;
	b.dust.Set(0.6f, 0.57f, 0.53f);
	throwDust(b, 1, FALSE);
	throwVapour(b, 1);
	throwSparks(b, 1, 0.5f);
	throwClods(b, 1, 0.5f);
	addArc(b);
	b.begun = b.landed = TRUE;
	b.width = b.power = 1.0f;
	b.goal = b.foot;
	b.colA.Set(0.4f, 0.7f, 1.0f);
	b.colB.Set(0.3f, 0.3f, 1.0f);
	b.furrow = newFurrow(b.foot);
	if (b.furrow != nullptr)
	{
		melt(*b.furrow, b.foot, 8.0f, 1.0f);
		cool(*b.furrow);
		upload(*b.furrow);
	}
	s_beams.push_back(b);
}

void W3DParticleCannonFX::endWarm()
{
	if (!s_warmDraw)
		return;
	s_warmDraw = FALSE;
	for (size_t i = 0; i < s_beams.size();)
		if (s_beams[i].draw == nullptr)
		{
			if (Furrow *f = s_beams[i].furrow)
			{
				freeFurrow(f);
				s_furrows.erase(std::remove(s_furrows.begin(), s_furrows.end(), f), s_furrows.end());
			}
			s_beams.erase(s_beams.begin() + i);
		}
		else
			++i;
	s_arcs.clear();
	for (ParticleSystemID &id : s_sys)
		id = INVALID_PARTICLE_SYSTEM_ID;	// deleted with the other systems of the warm pass
}

float W3DParticleCannonFX::flashEV()
{
	if (s_landSeen <= 0.0f || !shown())
		return 0.0f;
	const UnsignedInt ms = nowMs();
	if (ms < s_landMs || ms - s_landMs > 2500)
		return 0.0f;
	// two frames of glare, then the eye closes against it and opens again
	const Real t = (Real)(ms - s_landMs);
	return s_landSeen * (0.55f * expf(-t / 45.0f) - 0.50f * smooth(20.0f, 140.0f, t) * expf(-t / 620.0f));
}

void W3DParticleCannonFX::addParticleLights(const CameraClass &camera, SoftParticleLightingStruct &lit)
{
	if (!shown())
		return;
	for (const Beam &b : s_beams)
	{
		if (!b.begun || !b.seen || b.power <= 0.02f)
			continue;
		const Vector3 at(b.foot.X, b.foot.Y, (b.launch ? b.foot.Z : b.touchZ) + 12.0f);
		const Real reach = b.launch ? 110.0f : 230.0f;
		if (const_cast<CameraClass &>(camera).Cull_Sphere(SphereClass(at, reach)))
			continue;
		// first of the four: it outshines the rest
		const Int last = SoftParticleLightingStruct::MAX_POINTS - 1;
		if (lit.PointCount <= last)
			++lit.PointCount;
		for (Int i = lit.PointCount - 1; i > 0; --i)
		{
			lit.PointPos[i] = lit.PointPos[i - 1];
			lit.PointColor[i] = lit.PointColor[i - 1];
		}
		const Real g = b.power * flicker(b) * (b.launch ? 1.2f : 2.6f) * std::min(1.8f, surge(b));
		lit.PointPos[0].Set(at.X, at.Y, at.Z, reach);
		lit.PointColor[0].Set(g * (0.35f + 0.5f * b.colA.X), g * (0.35f + 0.5f * b.colA.Y), g, 0.0f);
	}
}

void W3DParticleCannonFX::update(CameraClass *camera)
{
	const Bool alive = camera != nullptr && TheGameClient != nullptr && TheParticleSystemManager != nullptr && TheGameLogic != nullptr
		&& TheGameLogic->isInGame() && wanted() && TheGlobalData->m_useFX;
	if (TheGlobalData != nullptr && TheGlobalData->isModernParticleCannon() && ++s_missed > 4)
		s_passOk = FALSE;	// no pass was offered lately (option off, no depth): the stock beam it is
	const Bool hide = alive && shown();
	for (W3DLaserDraw *l : s_lasers)
		l->setLinesHidden(hide);
	GraphicsMaster::setStockCannonHidden(hide);
	if (!alive)
	{
		if (!s_beams.empty())
			s_beams.clear();
		return;
	}
	if (!s_loaded)
	{
		s_loaded = TRUE;
		s_smokeT = TheParticleSystemManager->findTemplate("TechnicalDust");
		if (s_smokeT == nullptr)
			s_smokeT = TheParticleSystemManager->findTemplate("RocketBuggyDust");
		s_fireT = TheParticleSystemManager->findTemplate("InfernoTrail");
		if (s_fireT == nullptr)
			s_fireT = s_smokeT;
		static const char *const names[] = { "GXSmokeFB.tga", "GXSparkFB.tga", "EXCloud01.tga" };
		for (const char *name : names)
			if (W3DDisplay::m_assetManager != nullptr)
				if (TextureClass *tex = W3DDisplay::m_assetManager->Get_Texture(name))
				{
					tex->Init();
					tex->Release_Ref();
				}
		makeNoise();
	}
	const UnsignedInt now = TheGameLogic->getFrame();
	if (!s_marked || now < s_lastFrame || now > s_lastFrame + 1)
	{
		// a save made during a strike brings the stock sprites with it (the frame number jumps when it has been read)
		s_marked = TRUE;
		for (ParticleSystem *sys : TheParticleSystemManager->getAllParticleSystems())
			if (sys != nullptr && sys->getTemplate() != nullptr && GraphicsMaster::isStockCannonSystem(sys->getTemplate()->getName().str()))
				GraphicsMaster::markStockOnly((UnsignedInt)sys->getSystemID());
	}
	const RGBColor &amb = TheGlobalData->m_terrainAmbient[0], &sun = TheGlobalData->m_terrainDiffuse[0];
	s_day = smooth(0.45f, 1.0f, 0.30f * (amb.red + sun.red) + 0.59f * (amb.green + sun.green) + 0.11f * (amb.blue + sun.blue));

	const UnsignedInt ms = nowMs();
	const Real dt = ms > s_lastMs && ms - s_lastMs < 250 ? (Real)(ms - s_lastMs) * 0.001f : 0.0f;
	s_lastMs = ms;
	for (W3DLaserDraw *l : s_lasers)
		if (findBeam(l) == nullptr)
		{
			Beam b = {};
			b.draw = l;
			s_beams.push_back(b);
		}
	for (Beam &b : s_beams)
		if (b.draw != nullptr)
			follow(b, dt);

	if (now == s_lastFrame)
		return;
	s_lastFrame = now;
	for (Beam &b : s_beams)
	{
		if (!b.begun || b.draw == nullptr)
			continue;
		b.seen = !inFog(b.goal);
		if (b.launch)
			continue;
		Real waterZ = 0.0f;
		b.wet = TheTerrainLogic != nullptr && TheTerrainLogic->isUnderwater(b.goal.X, b.goal.Y, &waterZ);
		if (b.wet)
		{
			b.goal.Z = waterZ;
			b.dust.Set(0.74f, 0.78f, 0.82f);
		}
		stepStrike(b, now);
	}
	for (size_t i = 0; i < s_arcs.size();)
		if ((s_arcs[i].age += 1.0f) > s_arcs[i].life)
			s_arcs.erase(s_arcs.begin() + i);
		else
			++i;
	for (Furrow *f : s_furrows)
	{
		if (f->hx0 >= f->hx1)
			continue;
		if (s_skip & 16)
			continue;
		cool(*f);
		upload(*f);
		for (Int i = 0; i < 2; ++i)
			smoulder(*f, now);
		if (f->hx0 >= f->hx1)
		{
			std::vector<float>().swap(f->heat);	// cold for good unless its beam is still there
			f->path.clear();
			f->heat.shrink_to_fit();
			Bool used = FALSE;
			for (const Beam &b : s_beams)
				used = used || b.furrow == f;
			if (used)
				f->heat.assign((size_t)MAP_SIZE * MAP_SIZE, 0.0f);
			else
				std::vector<float>().swap(f->burn);
		}
	}
}

// ---- passes (W3DPostProcess::renderParticleCannonInScene saves and restores the state around them) ----

void W3DPostProcess::drawCannonQuad(DWORD pixelShader, float x0, float y0, float x1, float y1, DWORD writeMask)
{
	LPDIRECT3DDEVICE8 pDev = DX8Wrapper::_Get_D3D_Device8();
	struct QuadVertex { float x, y, z, w, u, v; };
	const float u0 = 0.5f * (x0 + 1.0f), u1 = 0.5f * (x1 + 1.0f), v0 = 0.5f * (1.0f - y1), v1 = 0.5f * (1.0f - y0);
	const QuadVertex quad[4] = { { x0, y1, 0.0f, 1.0f, u0, v0 }, { x1, y1, 0.0f, 1.0f, u1, v0 }, { x0, y0, 0.0f, 1.0f, u0, v1 }, { x1, y0, 0.0f, 1.0f, u1, v1 } };
	const float halfPixel[4] = { -1.0f / (float)m_sceneWidth, 1.0f / (float)m_sceneHeight, 0.0f, 0.0f };
	DX8Wrapper::Set_DX8_Render_State(D3DRS_COLORWRITEENABLE, writeMask);
	pDev->SetVertexShaderConstant(0, halfPixel, 1);
	pDev->SetVertexShader(m_vsFullscreenSM3);
	pDev->SetPixelShader(pixelShader);
	pDev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, quad, sizeof(QuadVertex));
}

bool W3DPostProcess::wantParticleCannon(bool beams) const
{
	if (!m_vsFullscreenSM3 || !m_psCannonGround || !m_psCannonBeam || !m_psCannonArc || !TheGlobalData || !TheGlobalData->isModernParticleCannon())
		return false;
	if (!SceneDepthClass::Is_Valid() || SceneDepthClass::Get_Width() != m_sceneWidth || SceneDepthClass::Get_Height() != m_sceneHeight)
		return false;
	s_missed = 0;
	s_passOk = s_noise != nullptr;
	return s_passOk && (!s_beams.empty() || (!beams && !s_furrows.empty()) || (beams && !s_arcs.empty()));
}

void W3DPostProcess::drawParticleCannonGround()
{
	if (s_skip & 1)
		return;
	LPDIRECT3DDEVICE8 pDev = DX8Wrapper::_Get_D3D_Device8();
	const Vector4 &recon = SceneDepthClass::Get_Reconstruct();
	setSampler(0, FALSE, FALSE, FALSE);
	setSampler(1, FALSE, FALSE, FALSE);
	setSampler(3, TRUE, FALSE, FALSE);
	setSampler(4, TRUE, FALSE, FALSE);
	setSampler(5, TRUE, TRUE, TRUE);
	pDev->SetTexture(0, SceneDepthClass::Peek_Texture());
	pDev->SetTexture(1, m_opaqueCopyValid ? m_opaqueTexture : nullptr);
	bindGBufferStage(2);
	float terrUV[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
	extern IDirect3DTexture8 *W3DPostProcess_TerrainHeight(float mapUV[4]);
	IDirect3DTexture8 *terr = W3DPostProcess_TerrainHeight(terrUV);
	if (terr == nullptr)
		terrUV[0] = 0.0f;
	pDev->SetTexture(3, terr);
	pDev->SetTexture(5, s_noise);
	const RGBColor &amb = TheGlobalData->m_terrainAmbient[0], &sun = TheGlobalData->m_terrainDiffuse[0];
	const Real level = 0.35f * linearOf(amb.red + 0.8f * sun.red) + 0.45f * linearOf(amb.green + 0.8f * sun.green) + 0.2f * linearOf(amb.blue + 0.8f * sun.blue);
	Vector3 toSun(-TheGlobalData->m_terrainLightPos[0].x, -TheGlobalData->m_terrainLightPos[0].y, -TheGlobalData->m_terrainLightPos[0].z);
	toSun.Normalize();
	const float c0[4] = { recon.X, recon.Y, recon.Z, recon.W };
	const float c1[4] = { SceneDepthClass::Get_Far(), isHDRScene() ? 1.0f : 0.0f, m_opaqueCopyValid ? 1.0f : 0.0f, 255.0f * MAP_HEIGHT_SCALE };
	pDev->SetPixelShaderConstant(0, c0, 1);
	pDev->SetPixelShaderConstant(1, c1, 1);
	setCamera(pDev, 2);
	pDev->SetPixelShaderConstant(5, terrUV, 1);
	float gp[4];
	getGBufferParams(gp);
	pDev->SetPixelShaderConstant(10, gp, 1);
	const float c11[4] = { toSun.X, toSun.Y, toSun.Z, 0.8f * linearOf(0.5f * (sun.red + sun.green)) };
	pDev->SetPixelShaderConstant(11, c11, 1);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_SRCBLEND, D3DBLEND_ONE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_DESTBLEND, D3DBLEND_SRCALPHA);

	// every furrow, with the light of its beam in the same quad; then the lights without one (launch, water)
	const Int count = (Int)s_furrows.size() + (Int)s_beams.size();
	for (Int i = 0; i < count; ++i)
	{
		const Furrow *f = i < (Int)s_furrows.size() ? s_furrows[i] : nullptr;
		const Beam *b = f ? nullptr : &s_beams[i - s_furrows.size()];
		if (b != nullptr && b->furrow != nullptr)
			continue;
		if (f != nullptr)
			for (const Beam &o : s_beams)
				if (o.furrow == f)
					b = &o;
		const Bool lit = b != nullptr && b->begun && b->seen && b->power > 0.01f;
		if (f == nullptr && !lit)
			continue;
		Vector3 lo(1e9f, 1e9f, 1e9f), hi(-1e9f, -1e9f, -1e9f);
		float c6[4] = { 0.0f, 0.0f, 0.0f, 0.0f }, c7[4] = { 0.0f, 0.0f, 0.0f, 0.0f }, c8[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
		float c9[4] = { 1.0f / std::max(level, 0.05f), 0.0f, 1.0f / (Real)MAP_SIZE, 0.0f };
		if (f != nullptr && f->bx0 < f->bx1)
		{
			c6[0] = f->x0; c6[1] = f->y0; c6[2] = 1.0f / (MAP_SIZE * MAP_TEXEL); c6[3] = 1.0f;
			lo.Set(f->x0 + f->bx0 * MAP_TEXEL - 12.0f, f->y0 + f->by0 * MAP_TEXEL - 12.0f, f->zMin - 25.0f);
			hi.Set(f->x0 + f->bx1 * MAP_TEXEL + 12.0f, f->y0 + f->by1 * MAP_TEXEL + 12.0f, f->zMax + 25.0f);
		}
		if (lit)
		{
			const Real reach = b->launch ? 200.0f : LIGHT_REACH, z = b->launch ? b->foot.Z : b->touchZ;
			const Real g = b->power * flicker(*b) * surge(*b) * (b->launch ? 8.0f : 11.0f) * (0.45f + 0.55f * b->width);
			c7[0] = b->foot.X; c7[1] = b->foot.Y; c7[2] = z; c7[3] = reach;
			c8[0] = g * (0.50f + 0.42f * b->colA.X); c8[1] = g * (0.50f + 0.42f * b->colA.Y); c8[2] = g;
			c8[3] = b->launch ? 3.0f : 3.0f + 5.5f * b->width;
			c9[3] = b->launch ? 0.0f : clamp01(1.3f * b->power);
			lo.X = std::min(lo.X, b->foot.X - reach); lo.Y = std::min(lo.Y, b->foot.Y - reach); lo.Z = std::min(lo.Z, b->foot.Z - 30.0f);
			hi.X = std::max(hi.X, b->foot.X + reach); hi.Y = std::max(hi.Y, b->foot.Y + reach); hi.Z = std::max(hi.Z, z + 60.0f);
		}
		if (lo.X > hi.X)
			continue;
		ClipRect r = boxRect(lo, hi);
		if (!r.clip())
			continue;
		pDev->SetTexture(4, f ? f->tex : nullptr);
		pDev->SetPixelShaderConstant(6, c6, 1);
		pDev->SetPixelShaderConstant(7, c7, 1);
		pDev->SetPixelShaderConstant(8, c8, 1);
		pDev->SetPixelShaderConstant(9, c9, 1);
		drawCannonQuad(m_psCannonGround, r.x0, r.y0, r.x1, r.y1, D3DCOLORWRITEENABLE_RED | D3DCOLORWRITEENABLE_GREEN | D3DCOLORWRITEENABLE_BLUE);
	}
	for (Int stage = 0; stage < 6; ++stage)
		pDev->SetTexture(stage, nullptr);
}

void W3DPostProcess::drawParticleCannonBeams()
{
	if (s_skip & 2)
		return;
	LPDIRECT3DDEVICE8 pDev = DX8Wrapper::_Get_D3D_Device8();
	const Vector4 &recon = SceneDepthClass::Get_Reconstruct();
	const float zfar = SceneDepthClass::Get_Far();
	setSampler(0, FALSE, FALSE, FALSE);
	setSampler(1, TRUE, TRUE, FALSE);
	pDev->SetTexture(0, SceneDepthClass::Peek_Texture());
	pDev->SetTexture(1, s_noise);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_SRCBLEND, D3DBLEND_ONE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_DESTBLEND, D3DBLEND_ONE);
	const DWORD all = 0xF;
	const Real sec = (Real)(nowMs() % 3600000u) * 0.001f;
	const float c0[4] = { recon.X, recon.Y, recon.Z, recon.W };
	for (const Beam &b : s_beams)
	{
		if (!b.begun)
			continue;
		const Real fallen = b.launch || b.landed ? 1.0f : clamp01((Real)(nowMs() - b.bornMs) / FALL_MS);
		const Real power = b.launch || b.landed ? b.power : 0.9f;
		if (power <= 0.005f)
			continue;
		const Real flick = flicker(b), up = surge(b);
		// thin at first, swelling with the stock width; at the end it falls together to a thread
		const Real swell = b.fading ? 0.10f + 0.90f * b.width * b.width : 0.30f + 0.70f * smooth(0.0f, 0.9f, b.width);
		const Real R = FULL_RADIUS * (b.launch ? 0.85f : 1.40f) * swell;
		const Real footZ = b.launch ? b.foot.Z - 6.0f : b.goal.Z;	// it comes out of the opening of the dish
		const Real halo = 5.0f * FULL_RADIUS * (0.35f + 0.65f * swell);
		ClipRect r;
		for (Int i = 0; i < 260; ++i)
		{
			const Real h = -6.0f + 14.0f * i;
			const Vector3 v = toView(Vector3(b.foot.X, b.foot.Y, footZ + h));
			if (-v.Z < 12.0f)
				break;
			Real x, y;
			toClip(v, x, y);
			const Real rx = 2.0f * halo / (-v.Z * fabsf(recon.X)), ry = 2.0f * (i == 0 ? halo : 14.0f) / (-v.Z * fabsf(recon.Z));
			r.add(x, y, rx, ry);
			if (y - ry > 1.0f)
				break;
		}
		if (!r.clip())
			continue;
		const Real way = b.launch ? -1.0f : 1.0f;
		const float c1[4] = { zfar, b.seed, (b.launch ? 3.2f : 4.6f) * power * flick * std::min(up, 1.7f), (b.launch ? 0.95f : 1.25f) * power * (0.7f + 0.3f * flick) };
		const float c5[4] = { b.foot.X, b.foot.Y, footZ, std::max(R, 0.6f) };
		const float c6[4] = { b.colA.X, b.colA.Y, b.colA.Z, std::max(0.6f, R * 0.095f) };
		const float c7[4] = { b.colB.X, b.colB.Y, b.colB.Z, fallen < 1.0f ? 1100.0f * (1.0f - fallen) : -1000.0f };
		const float c8[4] = { wrap(way * sec * 1.35f), wrap(way * sec * 1.9f), wrap(sec * 0.16f), wrap(sec * 0.05f) };
		const float c9[4] = { b.foot.X, b.foot.Y, (b.launch ? b.foot.Z : b.touchZ) + 1.5f, b.launch || b.landed ? power * flick * up * (b.launch ? 1.4f : 1.0f) : 0.0f };
		const float c10[4] = { (b.launch ? 0.85f : 0.62f) * power * flick, (b.launch ? 8.0f : 6.0f + 7.5f * swell), b.launch ? 0.0f : 0.7f, halo };
		pDev->SetPixelShaderConstant(0, c0, 1);
		pDev->SetPixelShaderConstant(1, c1, 1);
		setCamera(pDev, 2);
		pDev->SetPixelShaderConstant(5, c5, 1);
		pDev->SetPixelShaderConstant(6, c6, 1);
		pDev->SetPixelShaderConstant(7, c7, 1);
		pDev->SetPixelShaderConstant(8, c8, 1);
		pDev->SetPixelShaderConstant(9, c9, 1);
		pDev->SetPixelShaderConstant(10, c10, 1);
		drawCannonQuad(m_psCannonBeam, r.x0, r.y0, r.x1, r.y1, all);
	}
	pDev->SetTexture(1, nullptr);

	for (const SparkArc &a : s_arcs)
	{
		struct V { float x, y, z, w, u, v; } verts[30];
		Real cx[15], cy[15], depth[15];
		Bool ok = TRUE;
		for (Int i = 0; i < a.count; ++i)
		{
			const Vector3 v = toView(a.p[i]);
			depth[i] = -v.Z;
			ok = ok && depth[i] > 10.0f;
			toClip(v, cx[i], cy[i]);
		}
		if (!ok)
			continue;
		const Real aspect = (Real)m_sceneWidth / std::max(1, m_sceneHeight);
		for (Int i = 0; i < a.count; ++i)
		{
			const Int p = std::max(0, i - 1), n = std::min(a.count - 1, i + 1);
			Real dx = (cx[n] - cx[p]) * aspect, dy = cy[n] - cy[p];
			const Real len = std::max(1e-5f, sqrtf(dx * dx + dy * dy));
			dx /= len; dy /= len;
			const Real wide = 2.0f * 1.25f * (1.0f - 0.6f * (Real)i / (a.count - 1)) / (depth[i] * fabsf(recon.Z));
			const V lft = { cx[i] - dy * wide / aspect, cy[i] + dx * wide, 0.0f, 1.0f, -1.0f, depth[i] / zfar }, rgt = { cx[i] + dy * wide / aspect, cy[i] - dx * wide, 0.0f, 1.0f, 1.0f, depth[i] / zfar };
			verts[2 * i] = lft; verts[2 * i + 1] = rgt;
		}
		const Real g = a.gain * (1.0f - 0.6f * a.age / a.life);
		const float tint[4] = { 0.55f * g, 0.72f * g, 1.3f * g, zfar };
		const float screen[4] = { 1.0f / (float)m_sceneWidth, 1.0f / (float)m_sceneHeight, g, 0.0f };
		pDev->SetPixelShaderConstant(0, tint, 1);
		pDev->SetPixelShaderConstant(1, screen, 1);
		DX8Wrapper::Set_DX8_Render_State(D3DRS_COLORWRITEENABLE, all);
		pDev->SetVertexShader(m_vsFullscreenSM3);
		pDev->SetPixelShader(m_psCannonArc);
		pDev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2 * a.count - 2, verts, sizeof(V));
	}
	pDev->SetTexture(0, nullptr);
}
