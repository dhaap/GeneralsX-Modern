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
// GeneralsX @feature dhaap 25/12/2026 ModernNuke: nuclear detonations.
// The stock effect is a handful of sprites that grow in place. Here the cloud is a flow: every particle has a fixed role
// (cap, stem, base surge ...) and its position, size and colour are worked out from the time since the detonation, so the
// cap rolls (up through the middle, out over the top, down the outside, back in underneath) and the stem feeds it with
// dust drawn in along the ground. The particles are ordinary client particles: they are given the velocity that takes them
// to where they belong one logic frame later, which keeps the render interpolation, soft depth fade, sun light and shroud.
// The colour follows the heat: white, yellow, orange, dull red, soot, then pale dust that the sun lights.
// Client visuals only: the stock damage, radiation field, sound and scorch are untouched, and the FX list that starts this
// is not played at all where the player cannot see it (FXList::doFXPos).

#include "W3DDevice/GameClient/W3DNukeFX.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <algorithm>
#include <vector>
#include "Common/GameType.h"
#include "Common/GlobalData.h"
#include "Common/GraphicsMaster.h"
#include "GameClient/ClientRandomValue.h"
#include "GameClient/Display.h"
#include "GameClient/GameClient.h"
#include "GameClient/ParticleSys.h"
#include "GameClient/Smudge.h"
#include "GameClient/View.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/ScriptEngine.h"
#include "GameLogic/TerrainLogic.h"
#include "W3DDevice/GameClient/W3DAssetManager.h"
#include "W3DDevice/GameClient/W3DDisplay.h"
#include "W3DDevice/GameClient/W3DDustTrails.h"
#include "WW3D2/camera.h"
#include "WW3D2/texture.h"
#include "WW3D2/ww3d.h"

namespace
{
	enum Role
	{
		ROLE_SHADOW,	///< the cloud's shadow on the ground
		ROLE_SURGE,		///< dust wall behind the shock front
		ROLE_SKIRT,		///< dust left behind the front, drawn back in to feed the stem
		ROLE_STEM,		///< dust and smoke drawn up into the cap
		ROLE_CAP,		///< rolling smoke ring and its dome
		ROLE_CONDENSE,	///< short-lived ring of condensed vapour
		ROLE_SMOULDER,	///< dark smoke of the fires around the crater
		ROLE_ASH,		///< flakes sinking out of the cloud
		ROLE_FIRE,		///< the fireball, later the glow inside the cap
		ROLE_STEMFIRE,	///< burning gas following the ball up
		ROLE_EMBER,		///< small fires left around the crater
		ROLE_FLASH,		///< the first frames
		ROLE_COUNT
	};

	struct Nuke
	{
		Coord3D at;				///< on the ground under the detonation
		Real k;					///< size (1 = the superweapon)
		Real ts;				///< time scale: small ones live faster
		Real amount;			///< share of the particles (several at once: fewer each)
		Real seed;
		Real dust[3];			///< ground colour
		Real wx, wy;			///< breeze, units / frame
		UnsignedInt start;
		Real stemOwed, stemFireOwed, smoulderOwed;
		Int shake;				///< the FX list's shake, -1 = none; played when the front arrives
		UnsignedInt shakeAt;
		Int spawned;			///< spawn steps done
		Int lights;
		Bool ashDone;
		ParticleSystemID sys[ROLE_COUNT];
	};

	std::vector<Nuke> s_nukes;
	const size_t MAX_NUKES = 16;
	const Int SPAWN_STEPS = 6;
	const Real CAP_LIFE = 1000.0f, STEM_LIFE = 170.0f, SMOULDER_LIFE = 150.0f;
	UnsignedInt s_lastFrame = 0;
	UnsignedInt s_flashMs = 0;
	Real s_flashPeak = 0.0f;
	Real s_day = 1.0f;	///< 0 = night .. 1 = day, from the light of the map
	Bool s_warmed = FALSE;
	const ParticleSystemTemplate *s_smokeT = nullptr, *s_fireT = nullptr;
	Vector3 s_camPos(0.0f, 0.0f, 0.0f);

	const Int s_skip = getenv("GX_NUKE_SKIP") ? atoi(getenv("GX_NUKE_SKIP")) : 0;	// dev: 1 no light, 2 no refraction, 4 no particles, 8 no flash
	Real clamp01(Real x) { return x < 0.0f ? 0.0f : (x > 1.0f ? 1.0f : x); }
	Real smooth(Real a, Real b, Real x) { const Real t = clamp01((x - a) / (b - a)); return t * t * (3.0f - 2.0f * t); }
	Real mix(Real a, Real b, Real t) { return a + (b - a) * t; }
	Real groundAt(Real x, Real y) { return TheTerrainLogic ? TheTerrainLogic->getGroundHeight(x, y) : 0.0f; }

	/// fixed random number i of a particle
	Real rnd(UnsignedInt id, UnsignedInt i)
	{
		UnsignedInt h = id * 2654435761u + i * 1597334677u + 0x9e3779b9u;
		h ^= h >> 15; h *= 0x85ebca6bu; h ^= h >> 13; h *= 0xc2b2ae35u; h ^= h >> 16;
		return (Real)(h & 0xffffffu) / 16777216.0f;
	}

	/// glow of gas at heat h (1 = white hot, 0 = dark)
	void glow(Real h, Real &r, Real &g, Real &b)
	{
		static const Real K[6][4] = { { 0.0f, 0.02f, 0.0f, 0.0f }, { 0.18f, 0.26f, 0.065f, 0.025f }, { 0.38f, 0.76f, 0.26f, 0.065f },
			{ 0.6f, 1.0f, 0.48f, 0.11f }, { 0.8f, 1.0f, 0.78f, 0.36f }, { 1.0f, 1.0f, 0.97f, 0.88f } };
		h = clamp01(h);
		Int i = 0;
		while (i < 4 && h > K[i + 1][0])
			++i;
		const Real t = (h - K[i][0]) / (K[i + 1][0] - K[i][0]);
		r = mix(K[i][1], K[i + 1][1], t); g = mix(K[i][2], K[i + 1][2], t); b = mix(K[i][3], K[i + 1][3], t);
	}

	// ---- shape of the cloud, t = scaled frames since the detonation, lengths for k = 1 ----
	// (the camera looks down at 37 degrees: a cap much wider than this hides its own stem). The ball lets go of the ground
	// early and turns into a ring within some two seconds, while it still burns: a mushroom from then on, not a fireball
	Real capHeight(Real t) { return 22.0f + 122.0f * (1.0f - expf(-t / 44.0f)) + 0.006f * t; }
	Real capRadius(Real t) { return 9.0f + 56.0f * (1.0f - expf(-t / 48.0f)) + 0.026f * t; }	///< centre line of the ring
	Real capTube(Real t) { return 26.0f + 14.0f * smooth(0.0f, 12.0f, t) * (1.0f - smooth(16.0f, 62.0f, t)) + 0.012f * t; }	///< the burning ball first, then the ring
	Real capRoll(Real t) { return 4.6f * (1.0f - expf(-t / 70.0f)) + 0.006f * t; }	///< radians turned
	Real frontRadius(Real t) { return 22.0f + 210.0f * (1.0f - expf(-t / 35.0f)) + 0.05f * t; }

	/// billows of the cap, 0 = crease, 1 = crest: they stay on the surface and turn with it
	Real billow(Real phi, Real th, Real seed)
	{
		return 0.5f + 0.28f * sinf(6.0f * phi + seed + 1.4f * sinf(2.0f * th)) * cosf(2.0f * th + 0.7f * seed)
			+ 0.22f * sinf(11.0f * phi - 2.1f * seed + th) * sinf(3.0f * th + 1.1f);
	}

	/// the few big lobes the cap is made of, about -1..1
	Real lobe(Real phi, Real up, Real seed)
	{
		return 0.55f * sinf(3.0f * phi + seed + 1.7f * up) + 0.45f * sinf(5.0f * phi - 2.3f * seed - 2.6f * up);
	}

	/// sun and sky on the big shape (the shader lights each puff only for itself); lit = how open this spot is, 0..1
	Real shapeLight(Real nx, Real ny, Real nz, Real lit)
	{
		const Coord3D &l = TheGlobalData->m_terrainLightPos[0];	// the way the sun light travels
		const Real len = std::max(0.01f, sqrtf(l.x * l.x + l.y * l.y + l.z * l.z));
		const Real sun = -(nx * l.x + ny * l.y + nz * l.z) / len;
		// the particle shader keeps a puff near its own colour at any time of day: at night the cloud would glow
		return mix(0.42f, 1.0f, s_day) * (mix(0.52f, 0.36f, s_day) * (0.7f + 0.3f * nz) + mix(0.80f, 1.15f, s_day) * clamp01(0.15f + 0.85f * sun) * lit);
	}

	const Int NESTS = 13;	///< places around the crater that burn, no two alike
	Real nest(const Nuke &n, Int q, Int i) { return rnd((UnsignedInt)(n.seed * 100000.0f) + (UnsignedInt)q * 131u, 40 + i); }

	struct Pose { Coord3D pos; Real size; Real r, g, b; };

	/// where particle `id` of a role is at time t (scaled frames), a = its own age
	void pose(const Nuke &n, Int role, UnsignedInt id, Real t, Real a, Pose &o)
	{
		const Real u0 = rnd(id, 0), u1 = rnd(id, 1), u2 = rnd(id, 2), u3 = rnd(id, 3), u4 = rnd(id, 4), u5 = rnd(id, 5);
		const Real phi = 6.2832f * u0;
		Real ang = phi;
		Real rad = 0.0f, z = 0.0f;
		Bool onGround = FALSE;
		const Real H = capHeight(t) * (n.k < 0.8f ? 1.1f : 1.0f), grown = n.k < 0.8f ? 1.0f : 1.0f + 0.16f * smooth(10.0f, 90.0f, t);
		const Real R = capRadius(t) * grown, T = capTube(t) * grown;	// a superweapon spreads wider than it is tall
		o.r = o.g = o.b = 0.0f;
		switch (role)
		{
			case ROLE_CAP:
			case ROLE_FIRE:
			{
				// not round, and no two clouds are alike
				const Real big = 1.0f + 0.10f * sinf(2.0f * phi + n.seed) + 0.07f * sinf(3.0f * phi - 2.3f * n.seed);
				if (role == ROLE_FIRE)
				{
					// inside the smoke: it shows through the creases and under the rim
					const Real th = 6.2832f * u2 - capRoll(t), rho = mix(1.25f, 0.45f, smooth(75.0f, 150.0f, t)) * T * sqrtf(u1);	// all over the ball first
					rad = std::max(0.0f, 0.9f * R + rho * cosf(th)) * big;
					z = H - 0.12f * T + 0.8f * rho * sinf(th);
					o.size = T * (1.05f + 0.75f * u3);
					glow((0.85f + 0.3f * u3) * expf(-t / 120.0f), o.r, o.g, o.b);
					const Real power = mix(1.0f, 0.75f, smooth(6.0f, 60.0f, t)) * (1.0f - smooth(120.0f, 212.0f, t));
					o.r *= power; o.g *= power; o.b *= power;
					break;
				}
				Real nh, nz, lb, inner;	// the way this part of the surface faces: outward, up; its billow; how far inside the ring
				if (u4 < 0.40f)	// the dome
				{
					const Real f = sqrtf(u1);
					const Real lo = lobe(phi, 1.0f - f, n.seed) * smooth(0.0f, 0.35f, f);
					lb = clamp01(billow(phi, 1.57f + 1.2f * f - 0.2f * capRoll(t), n.seed) + 0.30f * lo);
					rad = f * (R + 0.55f * T) * big * (1.0f + 0.10f * lo);
					z = H + T * (1.42f - 1.05f * f * f) * (0.74f + 0.30f * lb + 0.16f * lo);
					nh = 0.75f * f; nz = sqrtf(1.0f - 0.56f * f * f);
					inner = 0.0f;
				}
				else	// the ring: up through the middle, out, down the outside and back in underneath
				{
					const Real at = 6.2832f * u2, th = at - capRoll(t) * (0.85f + 0.3f * u3);
					const Real lo = lobe(phi, 0.4f * sinf(at), n.seed);
					lb = clamp01(billow(phi, at, n.seed) + 0.30f * lo);
					const Real rho = T * (0.62f + 0.28f * lb + 0.20f * lo) * (0.86f + 0.14f * u1);
					nh = cosf(th); nz = sinf(th);
					rad = std::max(0.0f, R + rho * nh) * big;
					z = H + rho * nz * (nz < 0.0f ? 0.80f : 0.95f);
					inner = std::max(0.0f, -nh);
				}
				const Real under = std::max(0.0f, -nz);
				const Real lit = shapeLight(cosf(phi) * nh, sinf(phi) * nh, nz, (1.0f - 0.75f * under) * (1.0f - 0.8f * inner) * (0.45f + 0.75f * lb))
					* (0.92f + 0.16f * u3) * (0.66f + 0.64f * lb);
				o.size = T * (0.66f + 0.42f * u3 + (u5 > 0.72f ? 0.45f : 0.0f)) * (1.0f + 0.12f * smooth(0.0f, 300.0f, t));
				// the skin cools first; creases, the inside and the underside glow longest
				const Real deep = 0.55f * clamp01(1.15f - 1.25f * lb) + 0.75f * inner + 0.45f * under;
				const Real heat = std::min(0.86f, expf(-t / 58.0f) * mix(1.5f, 1.05f + 1.15f * deep - 0.35f * lb, smooth(15.0f, 50.0f, t)) + 0.45f * expf(-t / 200.0f) * deep);
				Real gr, gg, gb;
				glow(heat, gr, gg, gb);
				const Real e = 0.55f * smooth(0.16f, 0.46f, heat), pale = smooth(60.0f, 210.0f, t);	// soot, then the pale dust the stem has brought up
				o.r = mix(mix(0.44f, 0.86f + 0.12f * n.dust[0], pale) * lit, gr, e);
				o.g = mix(mix(0.38f, 0.80f + 0.12f * n.dust[1], pale) * lit, gg, e);
				o.b = mix(mix(0.34f, 0.73f + 0.12f * n.dust[2], pale) * lit, gb, e);
				break;
			}
			case ROLE_STEM:
			case ROLE_STEMFIRE:
			{
				// drawn in along the ground, up the column, out under the cap
				const Real climb = mix(38.0f, 118.0f, smooth(4.0f, 90.0f, t - a));	// the first dust chases the ball
				const Real s = role == ROLE_STEM ? 1.0f - powf(1.0f - clamp01(a / climb), 1.5f) : 1.0f - expf(-a / 28.0f);
				const Real low = (1.0f - s) * (1.0f - s) * (1.0f - s);
				const Real lb = 0.5f + 0.5f * sinf(5.0f * phi + 9.0f * s - 0.03f * t + n.seed) * sinf(17.0f * s + 2.0f * phi - 0.05f * t);
				const Real neck = 18.0f + 9.0f * smooth(0.0f, 300.0f, t);
				rad = neck * (0.62f + 0.38f * sqrtf(u1)) * (0.85f + 0.3f * lb) * (1.0f + 0.35f * smooth(0.7f, 1.0f, s))
					+ 85.0f * low * (0.30f + 0.70f * u2) + 0.45f * R * smooth(0.86f, 1.0f, s) * u3;
				z = std::max(10.0f, H - 0.10f * T) * std::min(1.0f, s / 0.97f) + 3.0f + 16.0f * low * u4;
				o.size = (24.0f + 13.0f * u3) * (0.85f + 0.35f * s) + 17.0f * low;
				if (role == ROLE_STEM)
				{
					const Real heat = (0.30f + 0.55f * u2) * (0.35f + 0.9f * s) * 1.3f * expf(-t / 52.0f) + 0.40f * smooth(0.6f, 1.0f, s) * expf(-t / 150.0f);
					Real gr, gg, gb;
					glow(heat, gr, gg, gb);
					const Real shadow = 1.0f - mix(0.2f, 0.4f, s_day) * smooth(0.42f, 0.85f, z / H) * smooth(20.0f, 70.0f, t);	// the cap's, on the column
					const Real lit = shapeLight(cosf(phi), sinf(phi), 0.15f, shadow * (0.55f + 0.6f * lb)) * (0.92f + 0.16f * u3) * 1.1f * mix(0.95f, 0.80f, s);
					const Real e = smooth(0.16f, 0.46f, heat);
					o.r = mix(n.dust[0] * lit, gr, e); o.g = mix(n.dust[1] * lit, gg, e); o.b = mix(n.dust[2] * lit, gb, e);
				}
				else
				{
					rad *= 0.7f;
					glow((0.55f + 0.3f * u2) * expf(-t / 80.0f), o.r, o.g, o.b);
					const Real power = 0.70f * smooth(0.0f, 5.0f, a) * (1.0f - smooth(30.0f, 68.0f, a));
					o.r *= power; o.g *= power; o.b *= power;
				}
				break;
			}
			case ROLE_SURGE:
			case ROLE_SKIRT:
			{
				const Bool wall = role == ROLE_SURGE;
				ang = 6.2832f * (0.618034f * (Real)(id % 4096u) + 0.02f * u0);	// evenly round, or gaps open in the wall as it spreads
				const Real torn = 1.0f + 0.10f * sinf(4.0f * ang + 1.7f * n.seed) + 0.07f * sinf(9.0f * ang - n.seed);
				const Real lb = 0.5f + 0.5f * sinf(13.0f * ang + n.seed) * sinf(5.0f * ang - 2.0f * n.seed);
				const Real f = wall ? 0.72f + 0.28f * sqrtf(u2) : (0.22f + 0.62f * u2) * mix(1.0f, 0.40f, smooth(45.0f, 260.0f, t));	// the skirt is sucked back in
				rad = frontRadius(t) * f * torn;
				o.size = (30.0f + 14.0f * u3) * (0.6f + 0.4f * smooth(0.0f, 25.0f, t)) + (wall ? 46.0f : 26.0f) * (1.0f - expf(-t / 80.0f)) * (0.35f + 0.95f * u4);
				z = o.size * 0.16f + u4 * u4 * (wall ? 16.0f + 16.0f * lb : 9.0f) * smooth(0.0f, 30.0f, t);
				onGround = TRUE;
				const Real tilt = wall ? 0.30f : 0.15f;
				const Real shade = 0.92f * shapeLight(cosf(ang) * tilt, sinf(ang) * tilt, 0.6f + 0.3f * u4, 0.6f + 0.5f * lb) * (0.92f + 0.14f * u3);
				const Real lit = expf(-t / 14.0f);	// the fireball lights the wall from behind
				o.r = n.dust[0] * shade + 0.45f * lit; o.g = n.dust[1] * 0.93f * shade + 0.28f * lit; o.b = n.dust[2] * 0.84f * shade + 0.10f * lit;
				break;
			}
			case ROLE_CONDENSE:
				rad = 34.0f + 190.0f * (1.0f - expf(-t / 24.0f)) + 7.0f * u1;
				z = 62.0f + 9.0f * u2 + 0.10f * t;
				o.size = 24.0f + 10.0f * u3 + 0.4f * t;
				o.r = o.g = 0.95f * mix(0.45f, 1.0f, s_day); o.b = 1.02f * o.r;
				break;
			case ROLE_ASH:
			{
				rad = 20.0f + 175.0f * sqrtf(u1);
				z = 130.0f + 40.0f * u2 - a * (0.24f + 0.16f * u3);
				o.size = 0.8f + 0.9f * u4;
				o.r = o.g = o.b = 0.16f + 0.2f * u3;
				break;
			}
			case ROLE_EMBER:
			{
				// a few places burn: some wide and long, some hardly at all
				const Int q = (Int)(u1 * (Real)NESTS);
				const Real wide = nest(n, q, 4), hot = nest(n, q, 3);
				ang = 6.2832f * nest(n, q, 0) + (u0 - 0.5f) * 0.55f * (1.0f + wide);
				rad = 30.0f + 95.0f * nest(n, q, 1) + (u2 - 0.5f) * 20.0f * (0.4f + nest(n, q, 2));
				o.size = (4.0f + 34.0f * hot * hot * u3 + 8.0f * u3 * u3 * u3) * (0.85f + 0.15f * sinf(t * 0.4f + 40.0f * u5));
				z = 0.40f * o.size;
				onGround = TRUE;
				glow(0.48f + 0.26f * nest(n, q, 2) + 0.08f * u4, o.r, o.g, o.b);
				const Real life = 200.0f + 650.0f * nest(n, q, 5) * (0.6f + 0.4f * u4);
				const Real power = smooth(12.0f, 40.0f, t) * (1.0f - smooth(0.5f * life, life, t)) * (0.85f + 0.15f * sinf(t * 0.9f + 60.0f * u2));
				o.r *= power; o.g *= power; o.b *= power;
				break;
			}
			case ROLE_SMOULDER:
			{
				Int q = (Int)(u1 * (Real)NESTS);
				if (nest(n, q, 3) < 0.35f)
					q = (q + 3) % NESTS;	// mostly from the bigger fires
				ang = 6.2832f * nest(n, q, 0) + 0.05f * (u0 - 0.5f);
				rad = 30.0f + 95.0f * nest(n, q, 1) + 5.0f * (u2 - 0.5f);
				o.size = 7.0f + 0.16f * a + 6.0f * u3;
				z = 3.0f + 0.34f * a;
				onGround = TRUE;
				o.r = (0.16f + 0.08f * u3) * mix(0.5f, 1.0f, s_day); o.g = 0.91f * o.r; o.b = 0.82f * o.r;
				break;
			}
			case ROLE_FLASH:
			{
				z = 30.0f;
				o.size = 230.0f * (0.8f + 0.4f * smooth(0.0f, 8.0f, t));
				const Real power = 0.9f * expf(-t / 4.5f) - 0.03f;
				o.r = std::max(0.0f, power); o.g = 0.95f * o.r; o.b = 0.84f * o.r;
				break;
			}
			default: break;
		}
		// the breeze takes the top first
		const Real lean = 0.65f * t * powf(clamp01(z / 180.0f), 1.6f) * smooth(220.0f, 700.0f, t) + (role == ROLE_SURGE ? 0.35f * t : (role == ROLE_SMOULDER ? 0.7f * a : 0.0f));
		const Real k = n.k;
		const Real turn = role == ROLE_STEM || role == ROLE_STEMFIRE ? 0.006f * a : 0.0f;
		o.pos.x = n.at.x + cosf(ang + turn) * rad * k + n.wx * lean * n.ts;
		o.pos.y = n.at.y + sinf(ang + turn) * rad * k + n.wy * lean * n.ts;
		const Real ground = onGround ? groundAt(o.pos.x, o.pos.y) : n.at.z;
		o.pos.z = ground + z * k;
		// GeneralsX @tweak dhaap 26/12/2026 the finer smoke sprites fill less of their cell: larger, so stem and cap stay closed
		o.size *= k * (role == ROLE_CAP || role == ROLE_STEM || role == ROLE_SURGE || role == ROLE_SKIRT ? 1.20f : 1.0f);
		if (role == ROLE_SHADOW)
		{
			const Coord3D &l = TheGlobalData->m_terrainLightPos[0];	// the way the sun light travels
			const Real down = std::max(0.35f, (Real)fabs(l.z));
			o.pos.x = n.at.x + n.wx * 0.32f * t * n.ts * smooth(220.0f, 700.0f, t) + l.x / down * H * k;
			o.pos.y = n.at.y + n.wy * 0.32f * t * n.ts * smooth(220.0f, 700.0f, t) + l.y / down * H * k;
			o.pos.z = groundAt(o.pos.x, o.pos.y) + 0.5f;
			o.size = 2.7f * (R + T) * k;
		}
	}

	void key(ParticleSystem *sys, Int i, Real alpha, Real frame)
	{
		sys->m_alphaKey[i].var.setRange(alpha, alpha);
		sys->m_alphaKey[i].frame = (UnsignedInt)frame;
	}

	ParticleSystem *roleSystem(Nuke &n, Int role)
	{
		if (n.sys[role] != INVALID_PARTICLE_SYSTEM_ID)
			return TheParticleSystemManager->findParticleSystem(n.sys[role]);
		const Bool fire = role == ROLE_FIRE || role == ROLE_STEMFIRE || role == ROLE_EMBER || role == ROLE_FLASH;
		const ParticleSystemTemplate *tmpl = fire ? s_fireT : s_smokeT;
		ParticleSystem *sys = tmpl ? TheParticleSystemManager->createParticleSystem(tmpl, FALSE) : nullptr;
		if (sys == nullptr)
			return nullptr;
		n.sys[role] = sys->getSystemID();
		GraphicsMaster::markModernOnly((UnsignedInt)sys->getSystemID());
		sys->m_particleType = ParticleSystemInfo::PARTICLE;
		sys->m_shaderType = fire ? ParticleSystemInfo::ADDITIVE : ParticleSystemInfo::ALPHA;
		sys->m_priority = CRITICAL;	// a superweapon: a crowded battle must not eat holes into the cloud
		sys->m_startSizeRate.setRange(0.0f, 0.0f);
		sys->m_startSize.setRange(1.0f, 1.0f);
		sys->m_sizeRate.setRange(0.0f, 0.0f);
		sys->m_sizeRateDamping.setRange(1.0f, 1.0f);
		sys->m_velDamping.setRange(1.0f, 1.0f);
		sys->m_angleZ.setRange(-0.8f, 0.8f);	// the sprites are lit from above: tilt, never upside down
		sys->m_angularRateZ.setRange(-0.004f, 0.004f);
		sys->m_angularDamping.setRange(0.998f, 0.998f);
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
		for (Int i = 0; i < MAX_KEYFRAMES; ++i)
		{
			key(sys, i, 0.0f, 0.0f);
			// no colour keys (they are set by pose()); not black, or an additive particle would be dropped as burnt out
			sys->m_colorKey[i].color.red = sys->m_colorKey[i].color.green = sys->m_colorKey[i].color.blue = 0.5f;
			sys->m_colorKey[i].frame = 0;
		}
		sys->setBlastReactive(FALSE);
		sys->setSaveable(FALSE);
		sys->setSystemLifetime(0x3fffffff);
		sys->stop();
		sys->setShortSoftFade(TRUE);
		sys->m_particleTypeName = fire ? "GXFireFB.tga" : "GXSmokeFB.tga";
		const Real ts = n.ts;
		Real life = 0.0f;
		switch (role)
		{
			case ROLE_CAP:
				sys->setFlipbook(4, 4, 0.0f, 0.50f);
				life = CAP_LIFE;
				key(sys, 0, 0.0f, 0.0f); key(sys, 1, 0.12f, 12.0f * ts); key(sys, 2, 0.50f, 48.0f * ts); key(sys, 3, 0.95f, 105.0f * ts);
				key(sys, 4, 0.92f, 480.0f * ts); key(sys, 5, 0.50f, 740.0f * ts); key(sys, 6, 0.0f, CAP_LIFE * ts);
				break;
			case ROLE_STEM:
				sys->setFlipbook(4, 4, 0.0f, 0.55f);
				life = STEM_LIFE;
				key(sys, 0, 0.0f, 0.0f); key(sys, 1, 0.94f, 8.0f * ts); key(sys, 2, 0.94f, 118.0f * ts); key(sys, 3, 0.0f, STEM_LIFE * ts);
				break;
			case ROLE_SURGE:
				sys->setFlipbook(4, 4, 0.0f, 0.40f);
				life = 430.0f;
				key(sys, 0, 0.35f, 0.0f); key(sys, 1, 0.85f, 6.0f * ts); key(sys, 2, 0.66f, 50.0f * ts); key(sys, 3, 0.26f, 140.0f * ts); key(sys, 4, 0.0f, 300.0f * ts);
				break;
			case ROLE_SKIRT:
				sys->setFlipbook(4, 4, 0.0f, 0.40f);
				life = 430.0f;
				key(sys, 0, 0.0f, 0.0f); key(sys, 1, 0.12f, 14.0f * ts); key(sys, 2, 0.52f, 62.0f * ts); key(sys, 3, 0.40f, 260.0f * ts); key(sys, 4, 0.0f, 430.0f * ts);
				break;
			case ROLE_SMOULDER:
				sys->setFlipbook(4, 4, 0.0f, 0.80f);
				life = SMOULDER_LIFE;
				key(sys, 0, 0.0f, 0.0f); key(sys, 1, 0.72f, 14.0f * ts); key(sys, 2, 0.0f, SMOULDER_LIFE * ts);
				break;
			case ROLE_CONDENSE:
				sys->setFlipbook(4, 4, 0.3f, 1.0f);
				life = 52.0f;
				key(sys, 0, 0.0f, 0.0f); key(sys, 1, 0.0f, 4.0f * ts); key(sys, 2, 0.30f, 12.0f * ts); key(sys, 3, 0.0f, 52.0f * ts);
				break;
			case ROLE_ASH:
				sys->m_particleTypeName = "EXCloud01.tga";
				life = 420.0f;
				key(sys, 0, 0.0f, 0.0f); key(sys, 1, 0.7f, 50.0f * ts); key(sys, 2, 0.6f, 300.0f * ts); key(sys, 3, 0.0f, 420.0f * ts);
				break;
			case ROLE_SHADOW:
				sys->m_particleTypeName = "EXCloud01.tga";
				sys->m_particleAlignment = ParticleSystemInfo::PARTICLE_ALIGNMENT_CONFORMING;
				life = CAP_LIFE;
				key(sys, 0, 0.0f, 0.0f); key(sys, 1, 0.0f, 40.0f * ts); key(sys, 2, 0.60f, 130.0f * ts); key(sys, 3, 0.50f, 450.0f * ts); key(sys, 4, 0.0f, 950.0f * ts);
				break;
			case ROLE_FIRE:
				sys->setFlipbook(3, 4, 0.12f, 1.0f);
				life = 212.0f;
				break;
			case ROLE_STEMFIRE:
				sys->setFlipbook(3, 4, 0.25f, 0.9f);
				life = 70.0f;
				break;
			case ROLE_EMBER:
				sys->setFlipbook(3, 4, 0.0f, 0.75f);
				sys->setFlipbookPeriod(38.0f);	// they lick and flicker
				life = 1010.0f;
				break;
			case ROLE_FLASH:
				sys->setGlowOnly(TRUE);
				sys->setFlipbook(3, 4, 0.0f, 0.02f);	// its first cell: a smooth round ball, black to the border
				life = 16.0f;
				break;
			default: break;
		}
		if (fire)
			key(sys, 0, 1.0f, 0.0f);
		sys->m_lifetime.setRange(life * ts, life * ts);
		return sys;
	}

	void emit(Nuke &n, Int role, Int count)
	{
		// GeneralsX @performance dhaap 26/12/2026 the larger puffs of the finer sprites cover the same with fewer of them
		if (role == ROLE_CAP || role == ROLE_SURGE || role == ROLE_SKIRT)
			count = std::max(1, (Int)(0.58f * (Real)count + 0.5f));
		if (ParticleSystem *sys = (s_skip & 4) ? nullptr : roleSystem(n, role))
			sys->emitModern(n.at, n.at, count);
	}

	/// GameClient::s_nukeHook
	Bool detonate(const Coord3D *pos, Real k, Int shake)
	{
		if (pos == nullptr || s_smokeT == nullptr || s_fireT == nullptr || TheGameClient == nullptr || TheParticleSystemManager == nullptr)
			return FALSE;
		Int alive = 0;	// young clouds close by: a nuclear carpet bombing is one big cloud, not ten full ones
		const UnsignedInt now = TheGameClient->getFrame();
		for (const Nuke &o : s_nukes)
			if (now - o.start < 240)
				++alive;
		if (s_nukes.size() >= MAX_NUKES)
			return TRUE;
		Nuke n;
		n.at.x = pos->x; n.at.y = pos->y; n.at.z = groundAt(pos->x, pos->y);
		n.k = k;
		n.ts = 0.45f + 0.55f * std::min(1.0f, k);
		n.amount = (0.55f + 0.45f * std::min(1.0f, k)) / (1.0f + 0.45f * (Real)alive);
		n.seed = GameClientRandomValueReal(0.0f, 6.2832f);
		Real amount;
		if (!W3DDustTrails::groundDust(n.at.x, n.at.y, amount, n.dust[0], n.dust[1], n.dust[2]))
			{ n.dust[0] = 0.60f; n.dust[1] = 0.57f; n.dust[2] = 0.53f; }
		n.wx = 0.10f; n.wy = 0.13f;
		if (TheScriptEngine != nullptr)
		{
			const BreezeInfo &info = TheScriptEngine->getBreezeInfo();
			const Real len = sqrtf(info.m_directionVec.x * info.m_directionVec.x + info.m_directionVec.y * info.m_directionVec.y);
			if (len > 0.001f) { n.wx = 0.16f * info.m_directionVec.x / len; n.wy = 0.16f * info.m_directionVec.y / len; }
		}
		n.start = now;
		n.stemOwed = n.stemFireOwed = n.smoulderOwed = 0.0f;
		n.spawned = 0;
		n.ashDone = FALSE;
		for (ParticleSystemID &id : n.sys)
			id = INVALID_PARTICLE_SYSTEM_ID;

		// the shake travels with the front: the stock strength, felt when it gets to where the player looks
		n.shake = shake;
		n.shakeAt = now;
		Real seen = 1.0f;
		if (TheTacticalView != nullptr)
		{
			const Coord2D look = TheTacticalView->getPosition2D();
			const Real dx = look.x - n.at.x, dy = look.y - n.at.y, d = sqrtf(dx * dx + dy * dy);
			n.shakeAt += (UnsignedInt)std::min(40.0f, d / 14.0f);
			seen = 1.0f - smooth(500.0f, 1500.0f, d);
		}

		// one flash; another nuke while the eye still recovers adds none (no strobing in a carpet bombing)
		const UnsignedInt ms = WW3D::Get_Logic_Time_Milliseconds();
		if (seen > 0.0f && !(s_skip & 8) && (s_flashPeak <= 0.0f || ms - s_flashMs > 2500 || ms < s_flashMs))
		{
			s_flashMs = ms;
			s_flashPeak = (k > 0.8f ? 5.5f : 2.6f * k) * seen;
		}

		n.lights = alive > 1 ? 1 : 2;	// see step(): one of many needs no long light of its own
		// the front bends the light
		if (TheSmudgeManager != nullptr && !(s_skip & 2) && TheSmudgeManager->getHardwareSupport())
		{
			ScreenDistortionInfo info;
			info.m_radius = 235.0f * k;
			info.m_pullTimeMs = 0;
			info.m_waveTimeMs = (UnsignedInt)(1150.0f * n.ts);
			info.m_pullStrength = 0.0f;
			info.m_waveStrength = 0.06f;
			info.m_waveWidth = 0.10f;
			TheSmudgeManager->addScreenDistortion(Vector3(n.at.x, n.at.y, n.at.z + 6.0f * k), info);
		}
		static const Bool s_log = getenv("GX_NUKE_LOG") != nullptr;
		if (s_log)
			fprintf(stderr, "GX_NUKE at (%.1f,%.1f,%.1f) light %.2f k %.2f amount %.2f alive %d shake in %u frames\n", n.at.x, n.at.y, n.at.z, s_day, k, n.amount, alive, n.shakeAt - now);
		s_nukes.push_back(n);
		return TRUE;
	}

	/// light on everything around: a hard white one, then the ball's own as it burns. Each also pushes smoke, dust and trees about.
	/// Not in the frame of the detonation, and not both at once: relighting the ground costs some 5 ms each
	void light(const Nuke &n, Bool white)
	{
		if (TheDisplay == nullptr || (s_skip & 1))
			return;
		W3DDustTrails::claimRing(n.at);	// this one brings its own dust wall
		Coord3D up = n.at;
		up.z += (white ? 45.0f : 80.0f) * n.k;
		RGBColor c;
		c.red = 1.0f; c.green = white ? 0.93f : 0.50f; c.blue = white ? 0.80f : 0.18f;
		if (white)
			TheDisplay->createLightPulse(&up, &c, 95.0f * n.k, 235.0f * n.k, 1, (UnsignedInt)(26.0f * n.ts));
		else
			TheDisplay->createLightPulse(&up, &c, 75.0f * n.k, 215.0f * n.k, 4, (UnsignedInt)(95.0f * n.ts));
	}

	/// one logic frame of a cloud: new particles, then where all of them go next. FALSE = over
	Bool step(Nuke &n, UnsignedInt now)
	{
		static const Bool s_log = getenv("GX_NUKE_LOG") != nullptr;
		if (s_log && (now - n.start) % 100 == 60)
		{
			Int live[ROLE_COUNT] = {};
			for (Int i = 0; i < ROLE_COUNT; ++i)
				if (ParticleSystem *ps = n.sys[i] != INVALID_PARTICLE_SYSTEM_ID ? TheParticleSystemManager->findParticleSystem(n.sys[i]) : nullptr)
				{
					live[i] = (Int)ps->getParticleCount();
					if (Particle *p = i == ROLE_SHADOW ? ps->getFirstParticle() : nullptr)
						fprintf(stderr, "GX_NUKE shadow (%.0f,%.0f,%.0f) size %.0f alpha %.2f sun (%.2f,%.2f,%.2f)\n", p->m_pos.x, p->m_pos.y, p->m_pos.z, p->m_size, p->getAlpha(),
							TheGlobalData->m_terrainLightPos[0].x, TheGlobalData->m_terrainLightPos[0].y, TheGlobalData->m_terrainLightPos[0].z);
				}
			fprintf(stderr, "GX_NUKE frame %u", now - n.start);
			for (Int i = 0; i < ROLE_COUNT; ++i)
				fprintf(stderr, " %d", live[i]);
			fprintf(stderr, " (shadow surge skirt stem cap vapour smoulder ash fire stemfire ember)\n");
		}
		const Real t = (Real)(now - n.start) / n.ts;
		const Real am = n.amount;
		if (n.spawned < SPAWN_STEPS)
		{
			if (n.spawned == 2)
				light(n, TRUE);
			else if (n.spawned == 5 && n.lights > 1)
				light(n, FALSE);
			if (n.spawned == 0)
				for (Int role = 0; role < ROLE_COUNT; ++role)
					if (n.k > 0.55f || (role != ROLE_CONDENSE && role != ROLE_ASH))
						roleSystem(n, role);	// all now: they are drawn in this order, what lies behind first
			// some 700 particles in one frame were a hitch: the flash and the ball first, the rest during the next frames, behind the flash
			switch (n.spawned)
			{
				case 0: emit(n, ROLE_FLASH, 2); emit(n, ROLE_SHADOW, 1); emit(n, ROLE_FIRE, (Int)(70.0f * am)); break;
				case 1: case 2: emit(n, ROLE_SURGE, (Int)(160.0f * am)); emit(n, ROLE_SKIRT, (Int)(100.0f * am)); break;
				case 3: case 4: emit(n, ROLE_CAP, (Int)(230.0f * am)); break;
				default:
					if (n.k > 0.55f)
						emit(n, ROLE_CONDENSE, (Int)(60.0f * am));
					emit(n, ROLE_EMBER, (Int)(90.0f * am));
					break;
			}
			++n.spawned;
		}
		if (t > 2.0f && t < 800.0f)
		{
			n.stemOwed += am * n.ts * (t < 60.0f ? 3.4f : (t < 560.0f ? 2.5f : 1.6f));
			const Int c = (Int)n.stemOwed;
			if (c > 0) { emit(n, ROLE_STEM, c); n.stemOwed -= (Real)c; }
		}
		if (t > 3.0f && t < 100.0f)
		{
			n.stemFireOwed += am * n.ts * 0.55f;
			const Int c = (Int)n.stemFireOwed;
			if (c > 0) { emit(n, ROLE_STEMFIRE, c); n.stemFireOwed -= (Real)c; }
		}
		if (t > 40.0f && t < 520.0f && n.k > 0.38f)
		{
			n.smoulderOwed += am * n.ts * 0.32f;
			if (n.smoulderOwed >= 1.0f) { emit(n, ROLE_SMOULDER, 1); n.smoulderOwed -= 1.0f; }
		}
		if (t > 210.0f && !n.ashDone)
		{
			n.ashDone = TRUE;
			if (n.k > 0.55f)
				emit(n, ROLE_ASH, (Int)(110.0f * am));
		}
		if (n.shake >= 0 && now >= n.shakeAt)
		{
			if (TheTacticalView != nullptr)
				TheTacticalView->shake(&n.at, (View::CameraShakeType)n.shake);
			n.shake = -1;
		}

		Bool any = t < 800.0f;
		const Real dt = 1.0f / n.ts;
		for (Int role = 0; role < ROLE_COUNT; ++role)
		{
			ParticleSystem *sys = n.sys[role] != INVALID_PARTICLE_SYSTEM_ID ? TheParticleSystemManager->findParticleSystem(n.sys[role]) : nullptr;
			if (sys == nullptr)
				continue;
			for (Particle *p = sys->getFirstParticle(); p != nullptr; p = p->m_systemNext)
			{
				any = TRUE;
				const UnsignedInt age = p->getElapsedFrames();
				const UnsignedInt id = p->getPersonality() + (UnsignedInt)n.sys[role] * 977u;
				const Real a = (Real)age / n.ts;
				Pose here, next;
				pose(n, role, id, t, a, here);
				pose(n, role, id, t + dt, a + dt, next);
				const Real ex = here.pos.x - p->m_pos.x, ey = here.pos.y - p->m_pos.y, ez = here.pos.z - p->m_pos.z;
				Real pull = 0.35f;	// what the render interpolation left over
				if (age == 0 || ex * ex + ey * ey + ez * ez > 900.0f)
				{
					p->m_pos = here.pos;
					p->m_size = here.size;
					pull = 0.0f;
				}
				p->m_vel.x = next.pos.x - here.pos.x + ex * pull;
				p->m_vel.y = next.pos.y - here.pos.y + ey * pull;
				p->m_vel.z = next.pos.z - here.pos.z + ez * pull;
				p->m_sizeRate = next.size - here.size + (here.size - p->m_size) * pull;
				RGBColor c;
				c.red = clamp01(here.r); c.green = clamp01(here.g); c.blue = clamp01(here.b);
				if ((role == ROLE_EMBER && t < 26.0f) || (role == ROLE_STEMFIRE && age < 2))
					c.red = std::max(c.red, 0.012f);	// not lit yet, and not burnt out either
				p->setColor(&c);
			}
		}
		return any;
	}

	void drop(Nuke &n)
	{
		for (ParticleSystemID &id : n.sys)
		{
			if (id != INVALID_PARTICLE_SYSTEM_ID)
				if (ParticleSystem *sys = TheParticleSystemManager->findParticleSystem(id))
					sys->destroy();
			id = INVALID_PARTICLE_SYSTEM_ID;
		}
	}
}

void W3DNukeFX::reset()
{
	s_nukes.clear();
	s_flashPeak = 0.0f;
	s_warmed = FALSE;
	s_smokeT = s_fireT = nullptr;
	GameClient::s_nukeHook = nullptr;
}

float W3DNukeFX::flashEV()
{
	if (s_flashPeak <= 0.0f)
		return 0.0f;
	const UnsignedInt ms = WW3D::Get_Logic_Time_Milliseconds();
	if (ms < s_flashMs || ms - s_flashMs > 1500)
		return 0.0f;
	const Real t = (Real)(ms - s_flashMs);
	// up at once, held for two frames, then the eye recovers
	return s_flashPeak * (t < 40.0f ? 1.0f : expf(-(t - 40.0f) / 110.0f));
}

void W3DNukeFX::update(CameraClass *camera)
{
	if (camera == nullptr || TheGlobalData == nullptr || TheGlobalData->m_headless || TheGameClient == nullptr || TheParticleSystemManager == nullptr
		|| TheGameLogic == nullptr || !TheGameLogic->isInGame())
	{
		GameClient::s_nukeHook = nullptr;
		return;
	}
	const Bool on = TheGlobalData->isModernNuke() && TheGlobalData->m_useFX;
	GameClient::s_nukeHook = on ? &detonate : nullptr;
	if (!on)
		s_flashPeak = 0.0f;
	if (on && !s_warmed)
	{
		s_warmed = TRUE;
		s_smokeT = TheParticleSystemManager->findTemplate("TechnicalDust");
		if (s_smokeT == nullptr)
			s_smokeT = TheParticleSystemManager->findTemplate("RocketBuggyDust");
		s_fireT = TheParticleSystemManager->findTemplate("InfernoTrail");
		if (s_fireT == nullptr)
			s_fireT = s_smokeT;
		// load the sprites now, not in the frame of the first detonation
		static const char *const names[] = { "GXSmokeFB.tga", "GXFireFB.tga", "GXBlastFB.tga", "GXSparkFB.tga", "EXCloud01.tga" };
		for (const char *name : names)
			if (W3DDisplay::m_assetManager != nullptr)
				if (TextureClass *tex = W3DDisplay::m_assetManager->Get_Texture(name))
				{
					tex->Init();
					tex->Release_Ref();
				}
	}
	const UnsignedInt now = TheGameClient->getFrame();
	if (now == s_lastFrame)
		return;
	s_lastFrame = now;
	const RGBColor &amb = TheGlobalData->m_terrainAmbient[0], &sun = TheGlobalData->m_terrainDiffuse[0];
	s_day = smooth(0.45f, 1.0f, 0.30f * (amb.red + sun.red) + 0.59f * (amb.green + sun.green) + 0.11f * (amb.blue + sun.blue));
	for (size_t i = 0; i < s_nukes.size();)
	{
		if (step(s_nukes[i], now))
			{ ++i; continue; }
		drop(s_nukes[i]);
		s_nukes.erase(s_nukes.begin() + i);
	}
}
