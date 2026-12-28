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
// GeneralsX @feature dhaap 27/12/2026 ModernFireballs: the fuel-air bomb (MOAB) is drawn the same way with roles of its own
// (FA_*): a low fireball that spreads along the ground, a dust wall racing out, black-brown smoke that rises slowly in a
// few separate billows, fires left on the ground, flying debris.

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
#include "W3DDevice/GameClient/BaseHeightMap.h"
#include "W3DDevice/GameClient/W3DDustTrails.h"
#include "W3DDevice/GameClient/W3DScorch.h"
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

	/// roles of a fuel-air blast (Nuke::kind 1), in drawing order; they share the slots of the nuclear ones
	enum FuelAirRole
	{
		FA_SHADOW,		///< soot and shadow on the ground under the smoke
		FA_HAZE,		///< thin dust left hanging behind the front
		FA_WALL,		///< dust wall driven out by the pressure wave
		FA_CLOD,		///< earth and debris thrown out (free flight)
		FA_TRAIL,		///< smoke left behind burning pieces (free)
		FA_SMOKE,		///< the black-brown smoke of the burnt fuel
		FA_FIRE,		///< the fireball, then the glow inside the smoke
		FA_SMOULDER,	///< smoke of the fires left on the ground
		FA_EMBER,		///< those fires
		FA_SPARK,		///< burning fragments (free flight)
		FA_FLASH,		///< the first frames
		FA_COUNT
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
		Int kind;				///< 0 = nuclear, 1 = fuel-air bomb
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

	const Int s_skip = getenv("GX_NUKE_SKIP") ? atoi(getenv("GX_NUKE_SKIP")) : 0;	// dev: 1 no light, 2 no refraction, 4 no particles, 8 no flash, 16 no burnt ground (fuel-air)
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

	// ---- fuel-air blast (MOAB): t = scaled frames since the detonation, lengths for k = 1 ----
	// The fuel burns in a wide low dome that flattens while it spreads, not in a ball that lifts off; the pressure wave runs
	// far ahead of it over the ground. What is left is soot: it rises slowly in a few separate billows (no stem, no ring).
	Real faFront(Real t) { return 24.0f + 215.0f * (1.0f - expf(-t / 20.0f)) + 0.07f * t; }
	Real faFireR(Real t) { return 18.0f + 84.0f * (1.0f - expf(-t / 7.0f)); }
	Real faFireH(Real t) { return 36.0f * (1.0f - expf(-t / 4.0f)) * (1.0f - 0.40f * smooth(5.0f, 26.0f, t)); }
	const Int FA_THERMALS = 9;
	struct Thermal { Real x, y, z, T; };	///< centre of a billow from the detonation point, its radius

	void faThermal(const Nuke &n, Int q, Real t, Thermal &o)
	{
		const Real a = 6.2832f * nest(n, q, 0) + 0.9f * (Real)q;
		const Real d = q == 0 ? 5.0f : 30.0f + 55.0f * nest(n, q, 1);
		const Real speed = q == 0 ? 1.15f : 0.42f + 0.6f * nest(n, q, 2);	// the middle is hottest and goes up first
		const Real out = faFireR(t) / 102.0f * (1.0f + 0.0006f * t);	// carried out with the fire, then they stay where they are
		const Real late = std::max(0.0f, t - 8.0f);
		o.T = (q == 0 ? 1.1f : 0.72f + 0.33f * nest(n, q, 3)) * (15.0f + 9.0f * smooth(0.0f, 10.0f, t) + 20.0f * (1.0f - expf(-t / 110.0f)) + 0.016f * t);
		o.x = cosf(a) * d * out; o.y = sinf(a) * d * out;
		o.z = 0.55f * o.T + speed * (70.0f * (1.0f - expf(-late / 125.0f)) + 0.03f * late);
	}

	void poseFuelAir(const Nuke &n, Int role, UnsignedInt id, Real t, Real a, Pose &o)
	{
		const Real u0 = rnd(id, 0), u1 = rnd(id, 1), u2 = rnd(id, 2), u3 = rnd(id, 3), u4 = rnd(id, 4), u5 = rnd(id, 5);
		const Real phi = 6.2832f * u0;
		const Real k = n.k;
		Real x = 0.0f, y = 0.0f, z = 0.0f;	// from the detonation point, k = 1
		Bool onGround = FALSE;
		o.r = o.g = o.b = 0.0f;
		o.size = 1.0f;
		switch (role)
		{
			case FA_SMOKE:
			{
				const Int q = (Int)(id % (UnsignedInt)FA_THERMALS);
				Thermal th;
				faThermal(n, q, t, th);
				Real nx, ny, nz, lb, inner = 0.0f;
				if (u4 < 0.60f)
				{
					// the billow turns: up through its middle, out over the top, down its outside
					const Real at = 6.2832f * u2, turn = at - (2.4f * (1.0f - expf(-t / 75.0f)) + 0.004f * t) * (0.8f + 0.4f * u3);
					lb = clamp01(billow(phi + (Real)q, at, n.seed) + 0.25f * lobe(phi, 0.4f * sinf(at), n.seed + (Real)q));
					const Real rho = th.T * (0.52f + 0.26f * lb) * (0.85f + 0.15f * u1);
					const Real nh = cosf(turn);
					nz = sinf(turn);
					const Real rad = std::max(0.0f, 0.42f * th.T + rho * nh);
					x = th.x + cosf(phi) * rad; y = th.y + sinf(phi) * rad;
					z = th.z + rho * nz * (nz < 0.0f ? 0.7f : 1.0f);
					nx = cosf(phi) * nh; ny = sinf(phi) * nh;
					inner = std::max(0.0f, -nh);
					o.size = th.T * (1.15f + 0.6f * u3 + (u5 > 0.75f ? 0.4f : 0.0f));
				}
				else
				{
					// under it: the smoke still coming off the burning ground, wide at the bottom
					const Real f = powf(u2, 0.8f);
					const Real ang = phi + 0.003f * t * (u3 - 0.5f);
					lb = 0.5f + 0.5f * sinf(5.0f * phi + 9.0f * f - 0.03f * t + n.seed) * sinf(13.0f * f + 2.0f * phi - 0.04f * t);
					const Real rad = th.T * (1.15f - 0.45f * f) * sqrtf(u1) * (0.85f + 0.3f * lb);
					x = th.x * (0.80f + 0.20f * f) + cosf(ang) * rad; y = th.y * (0.80f + 0.20f * f) + sinf(ang) * rad;
					z = 5.0f + f * std::max(0.0f, th.z - 0.35f * th.T);
					nx = 0.85f * cosf(ang); ny = 0.85f * sinf(ang); nz = 0.25f;
					inner = 0.35f * (1.0f - sqrtf(u1));
					o.size = th.T * (1.05f + 0.55f * u3) * (1.0f - 0.2f * f);
				}
				const Real under = std::max(0.0f, -nz);
				const Real lit = shapeLight(nx, ny, nz, (1.0f - 0.75f * under) * (1.0f - 0.8f * inner) * (0.45f + 0.75f * lb)) * (0.92f + 0.16f * u3) * (0.66f + 0.64f * lb);
				// the fire is inside: it shows through the folds while it burns, the crests are soot at once
				const Real deep = 0.55f * clamp01(1.15f - 1.25f * lb) + 0.75f * inner + 0.45f * under;
				const Real heat = std::min(0.82f, expf(-t / 34.0f) * (0.75f + 1.1f * deep - 0.3f * lb) + 0.34f * expf(-t / 95.0f) * deep * deep);
				Real gr, gg, gb;
				glow(heat, gr, gg, gb);
				const Real e = 0.6f * smooth(0.16f, 0.46f, heat), pale = smooth(140.0f, 560.0f, t) * (0.65f + 0.35f * u5), tone = 0.70f + 0.7f * u5;
				o.r = mix(mix(0.33f * tone, 0.47f + 0.06f * n.dust[0], pale) * lit, gr, e);
				o.g = mix(mix(0.27f * tone, 0.445f + 0.06f * n.dust[1], pale) * lit, gg, e);
				o.b = mix(mix(0.22f * tone, 0.42f + 0.06f * n.dust[2], pale) * lit, gb, e);
				break;
			}
			case FA_FIRE:
			{
				const Real R = faFireR(t), H = faFireH(t);
				const Int q = (Int)(id % (UnsignedInt)FA_THERMALS);
				Thermal th;
				faThermal(n, q, t, th);
				Real heat, power;
				if (u4 < 0.24f)
				{
					// the burning edge running out over the ground
					const Real torn = 1.0f + 0.12f * sinf(3.0f * phi + n.seed) + 0.08f * sinf(7.0f * phi - 2.0f * n.seed);
					const Real rad = R * (0.80f + 0.26f * u1) * torn;
					x = cosf(phi) * rad; y = sinf(phi) * rad;
					o.size = 14.0f + (26.0f + 16.0f * u3) * smooth(0.0f, 7.0f, t);
					z = 0.34f * o.size + 5.0f * u2 + 0.08f * H;	// standing on the ground, not cut off by it
					heat = (0.92f + 0.2f * u3) * expf(-t / 17.0f);
					power = 1.0f - smooth(18.0f, 36.0f + 10.0f * u5, t);
				}
				else if (u4 < 0.62f)
				{
					// the dome; what still burns of it goes up with the smoke
					const Real rr = 0.85f * sqrtf(u1), up = smooth(14.0f, 60.0f, t);
					const Real dir = 6.2832f * u5, off = 0.45f * th.T * u3;
					x = mix(cosf(phi) * R * rr, th.x + cosf(dir) * off, up);
					y = mix(sinf(phi) * R * rr, th.y + sinf(dir) * off, up);
					o.size = mix(R * (0.85f + 0.4f * u3), th.T * (1.3f + 0.6f * u3), up);
					z = std::max(0.34f * o.size, mix(3.0f + H * (0.30f + 0.85f * u2) * (1.0f - 0.55f * rr * rr), th.z - 0.1f * th.T + (u2 - 0.5f) * 0.5f * th.T, up));
					heat = (0.95f + 0.25f * u3) * expf(-t / 42.0f);
					power = mix(1.0f, 0.8f, smooth(4.0f, 30.0f, t)) * (1.0f - smooth(50.0f, 95.0f + 20.0f * u5, t));
				}
				else
				{
					// the glow deep inside a billow, long after the flames are gone
					const Real dir = 6.2832f * u5, off = 0.5f * th.T * powf(u1, 0.33f), el = 3.1416f * (u2 - 0.5f);
					x = th.x + cosf(dir) * cosf(el) * off; y = th.y + sinf(dir) * cosf(el) * off;
					z = std::max(4.0f, th.z - 0.2f * th.T + 0.7f * sinf(el) * off);
					o.size = th.T * (1.1f + 0.6f * u3);
					heat = (0.60f + 0.2f * u2) * expf(-t / 140.0f) + 0.08f;
					power = 0.7f * smooth(8.0f, 34.0f, t) * (1.0f - smooth(100.0f + 60.0f * u5, 215.0f, t)) * (0.85f + 0.15f * sinf(0.35f * t + 40.0f * u3));
				}
				glow(heat, o.r, o.g, o.b);
				o.r *= power; o.g *= power; o.b *= power;
				if (t < 120.0f)
					o.r = std::max(o.r, 0.012f);	// not lit yet is not burnt out
				break;
			}
			case FA_WALL:
			case FA_HAZE:
			{
				const Bool wall = role == FA_WALL;
				const Real ang = 6.2832f * (0.618034f * (Real)(id % 4096u) + 0.02f * u0);	// evenly round, or gaps open in the wall as it spreads
				const Real torn = 1.0f + 0.10f * sinf(4.0f * ang + 1.7f * n.seed) + 0.07f * sinf(9.0f * ang - n.seed);
				const Real lb = 0.5f + 0.5f * sinf(13.0f * ang + n.seed) * sinf(5.0f * ang - 2.0f * n.seed);
				const Real f = wall ? 0.60f + 0.40f * powf(u2, 0.6f) : 0.14f + 0.62f * u2;
				const Real rad = faFront(t) * f * torn;
				x = cosf(ang) * rad; y = sinf(ang) * rad;
				o.size = (wall ? 44.0f + 22.0f * u3 : 44.0f + 22.0f * u3) * (0.55f + 0.45f * smooth(0.0f, 14.0f, t)) + (wall ? 44.0f : 50.0f) * (1.0f - expf(-t / 70.0f)) * (0.35f + 0.95f * u4);
				z = o.size * 0.16f + u4 * u4 * (wall ? 15.0f + 15.0f * lb : 6.0f) * smooth(0.0f, 22.0f, t);
				onGround = TRUE;
				const Real tilt = wall ? 0.30f : 0.15f;
				const Real shade = 1.12f * shapeLight(cosf(ang) * tilt, sinf(ang) * tilt, 0.6f + 0.3f * u4, 0.6f + 0.5f * lb) * (0.92f + 0.14f * u3);
				const Real lit = expf(-t / 11.0f) * (wall ? 1.0f : 0.6f);	// the fireball lights the dust from behind
				o.r = n.dust[0] * shade + 0.42f * lit; o.g = n.dust[1] * 0.93f * shade + 0.25f * lit; o.b = n.dust[2] * 0.84f * shade + 0.09f * lit;
				break;
			}
			case FA_EMBER:
			{
				const Int q = (Int)(u1 * (Real)NESTS);
				const Real wide = nest(n, q, 4), hot = nest(n, q, 3);
				const Real ang = 6.2832f * nest(n, q, 0) + (u0 - 0.5f) * 0.5f * (1.0f + wide);
				const Real rad = 12.0f + 100.0f * powf(nest(n, q, 1), 0.8f) + (u2 - 0.5f) * 16.0f * (0.4f + nest(n, q, 2));
				x = cosf(ang) * rad; y = sinf(ang) * rad;
				o.size = (3.5f + 22.0f * hot * hot * u3 + 6.0f * u3 * u3 * u3) * (0.85f + 0.15f * sinf(t * 0.4f + 40.0f * u5));
				z = 0.40f * o.size;
				onGround = TRUE;
				glow(0.48f + 0.26f * nest(n, q, 2) + 0.08f * u4, o.r, o.g, o.b);
				const Real life = 150.0f + 430.0f * nest(n, q, 5) * (0.6f + 0.4f * u4);
				const Real power = smooth(10.0f, 30.0f, t) * (1.0f - smooth(0.5f * life, life, t)) * (0.85f + 0.15f * sinf(t * 0.9f + 60.0f * u2));
				o.r *= power; o.g *= power; o.b *= power;
				if (t < 30.0f)
					o.r = std::max(o.r, 0.012f);
				break;
			}
			case FA_SMOULDER:
			{
				Int q = (Int)(u1 * (Real)NESTS);
				if (nest(n, q, 3) < 0.35f)
					q = (q + 3) % NESTS;	// mostly from the bigger fires
				const Real ang = 6.2832f * nest(n, q, 0) + 0.05f * (u0 - 0.5f);
				const Real rad = 12.0f + 100.0f * powf(nest(n, q, 1), 0.8f) + 5.0f * (u2 - 0.5f);
				x = cosf(ang) * rad + n.wx * 0.7f * a * n.ts / k; y = sinf(ang) * rad + n.wy * 0.7f * a * n.ts / k;
				o.size = 6.0f + 0.15f * a + 6.0f * u3;
				z = 3.0f + 0.30f * a;
				onGround = TRUE;
				o.r = (0.15f + 0.08f * u3) * mix(0.5f, 1.0f, s_day); o.g = 0.91f * o.r; o.b = 0.82f * o.r;
				break;
			}
			case FA_FLASH:
			{
				z = 16.0f;
				o.size = 230.0f * (0.75f + 0.45f * smooth(0.0f, 6.0f, t));
				const Real power = 1.7f * expf(-t / 3.2f) - 0.05f;
				o.r = clamp01(power); o.g = 0.93f * o.r; o.b = 0.80f * o.r;
				break;
			}
			default: break;	// FA_SHADOW below; the free roles are not posed
		}
		// the breeze takes the top first
		const Real lean = 0.55f * t * powf(clamp01(z / 120.0f), 1.3f) * smooth(50.0f, 420.0f, t) + (role == FA_WALL || role == FA_HAZE ? 0.35f * t : 0.0f);
		o.pos.x = n.at.x + x * k + n.wx * lean * n.ts;
		o.pos.y = n.at.y + y * k + n.wy * lean * n.ts;
		o.pos.z = (onGround ? groundAt(o.pos.x, o.pos.y) : n.at.z) + z * k;
		o.size *= k * (role == FA_SMOKE || role == FA_WALL || role == FA_HAZE ? 1.20f : 1.0f);	// the finer smoke sprites fill less of their cell
		if (role == FA_SHADOW)
		{
			Thermal th;
			faThermal(n, 0, t, th);
			const Coord3D &l = TheGlobalData->m_terrainLightPos[0];	// the way the sun light travels
			const Real down = std::max(0.35f, (Real)fabs(l.z));
			const Real drift = 0.3f * t * n.ts * smooth(50.0f, 420.0f, t);
			o.pos.x = n.at.x + n.wx * drift + l.x / down * 0.6f * th.z * k;
			o.pos.y = n.at.y + n.wy * drift + l.y / down * 0.6f * th.z * k;
			o.pos.z = groundAt(o.pos.x, o.pos.y) + 0.5f;
			o.size = 2.5f * (66.0f + th.T) * k * (0.5f + 0.5f * smooth(0.0f, 30.0f, t));
		}
	}


	/// where particle `id` of a role is at time t (scaled frames), a = its own age
	void pose(const Nuke &n, Int role, UnsignedInt id, Real t, Real a, Pose &o)
	{
		if (n.kind == 1)
		{
			poseFuelAir(n, role, id, t, a, o);
			return;
		}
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

	/// keys and sprite of a fuel-air role (see roleSystem)
	void fuelAirSystem(ParticleSystem *sys, Int role, Real ts, Real &life)
	{
		switch (role)
		{
			case FA_SMOKE:
				sys->setFlipbook(4, 4, 0.0f, 0.55f);
				life = 700.0f;
				key(sys, 0, 0.0f, 0.0f); key(sys, 1, 0.22f, 8.0f * ts); key(sys, 2, 0.60f, 40.0f * ts); key(sys, 3, 0.92f, 85.0f * ts); key(sys, 4, 0.90f, 330.0f * ts);
				key(sys, 5, 0.50f, 520.0f * ts); key(sys, 6, 0.0f, 700.0f * ts);
				break;
			case FA_WALL:
				sys->setFlipbook(4, 4, 0.05f, 0.55f);
				life = 260.0f;
				key(sys, 0, 0.20f, 0.0f); key(sys, 1, 0.52f, 5.0f * ts); key(sys, 2, 0.44f, 40.0f * ts); key(sys, 3, 0.20f, 120.0f * ts); key(sys, 4, 0.0f, 240.0f * ts);
				break;
			case FA_HAZE:
				sys->setFlipbook(4, 4, 0.0f, 0.40f);
				life = 700.0f;
				key(sys, 0, 0.0f, 0.0f); key(sys, 1, 0.08f, 10.0f * ts); key(sys, 2, 0.30f, 50.0f * ts); key(sys, 3, 0.26f, 300.0f * ts); key(sys, 4, 0.14f, 520.0f * ts); key(sys, 5, 0.0f, 700.0f * ts);
				break;
			case FA_SMOULDER:
				sys->setFlipbook(4, 4, 0.0f, 0.80f);
				life = 150.0f;
				key(sys, 0, 0.0f, 0.0f); key(sys, 1, 0.70f, 14.0f * ts); key(sys, 2, 0.0f, 150.0f * ts);
				break;
			case FA_SHADOW:
				sys->m_particleTypeName = "EXCloud01.tga";
				sys->m_particleAlignment = ParticleSystemInfo::PARTICLE_ALIGNMENT_CONFORMING;
				life = 700.0f;
				key(sys, 0, 0.0f, 0.0f); key(sys, 1, 0.30f, 12.0f * ts); key(sys, 2, 0.55f, 90.0f * ts); key(sys, 3, 0.45f, 400.0f * ts); key(sys, 4, 0.0f, 680.0f * ts);
				break;
			case FA_FIRE:
				sys->setFlipbook(3, 4, 0.08f, 1.0f);
				life = 235.0f;
				break;
			case FA_EMBER:
				sys->setFlipbook(3, 4, 0.0f, 0.75f);
				sys->setFlipbookPeriod(36.0f);	// they lick and flicker
				life = 620.0f;
				break;
			case FA_FLASH:
				sys->setGlowOnly(TRUE);
				sys->setFlipbook(3, 4, 0.0f, 0.02f);
				life = 14.0f;
				break;
			case FA_SPARK:
				// burning fragments: thin, pointed, along their own flight
				sys->m_particleTypeName = "GXSparkFB.tga";
				sys->setFlipbook(2, 4);
				sys->setMotionSprite(TRUE);
				sys->m_sizeRate.setRange(-0.02f, -0.01f);
				sys->m_velDamping.setRange(0.968f, 0.976f);
				sys->m_gravity = -0.12f;
				sys->m_angularRateZ.setRange(0.0f, 0.0f);
				break;
			case FA_CLOD:
				// earth and broken pieces: dark crumbs on arcs
				sys->m_particleTypeName = "EXCloud01.tga";
				sys->m_velDamping.setRange(0.978f, 0.988f);
				sys->m_gravity = -0.11f;
				break;
			case FA_TRAIL:
				sys->setFlipbook(4, 4, 0.1f, 0.8f);
				sys->m_sizeRate.setRange(0.06f, 0.1f);
				sys->m_sizeRateDamping.setRange(0.98f, 0.99f);
				sys->m_velDamping.setRange(0.9f, 0.9f);
				sys->m_driftVelocity.z = 0.03f;
				break;
			default: break;
		}
	}

	ParticleSystem *roleSystem(Nuke &n, Int role)
	{
		if (n.sys[role] != INVALID_PARTICLE_SYSTEM_ID)
			return TheParticleSystemManager->findParticleSystem(n.sys[role]);
		const Bool fire = n.kind == 1 ? (role == FA_FIRE || role == FA_EMBER || role == FA_FLASH || role == FA_SPARK)
			: (role == ROLE_FIRE || role == ROLE_STEMFIRE || role == ROLE_EMBER || role == ROLE_FLASH);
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
		if (n.kind == 1)
		{
			fuelAirSystem(sys, role, ts, life);
			if (role == FA_CLOD || role == FA_TRAIL || role == FA_SPARK)
				return sys;	// free flight: keys and life per throw
		}
		else switch (role)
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
		if (n.kind == 0 && (role == ROLE_CAP || role == ROLE_SURGE || role == ROLE_SKIRT))
			count = std::max(1, (Int)(0.58f * (Real)count + 0.5f));
		if (ParticleSystem *sys = (s_skip & 4) ? nullptr : roleSystem(n, role))
			sys->emitModern(n.at, n.at, count);
	}

	/// starts a cloud (kind 0: nuclear, 1: fuel-air)
	Bool begin(const Coord3D *pos, Real k, Int shake, Int kind)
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
		n.kind = kind;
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
			s_flashPeak = (kind == 1 ? 3.0f * std::min(1.0f, k) : (k > 0.8f ? 5.5f : 2.6f * k)) * seen;
		}

		n.lights = alive > 1 ? 1 : 2;	// see step(): one of many needs no long light of its own
		// the front bends the light
		if (kind == 0 && TheSmudgeManager != nullptr && !(s_skip & 2) && TheSmudgeManager->getHardwareSupport())	// (the fuel-air list brings its own ring)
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
		// GeneralsX @feature dhaap 27/12/2026 fuel-air: the pressure wave runs out ahead of the dust it lifts
		if (kind == 1)
			W3DDustTrails::claimRing(n.at);	// this one brings its own dust wall (the ring below would start the stock one)
		if (kind == 1 && TheSmudgeManager != nullptr && !(s_skip & 2) && TheSmudgeManager->getHardwareSupport() && TheGlobalData->m_shockwaveDistortion)
		{
			ScreenDistortionInfo info;
			info.m_radius = 330.0f * k;
			info.m_pullTimeMs = 0;
			info.m_waveTimeMs = (UnsignedInt)(720.0f * n.ts);
			info.m_pullStrength = 0.0f;
			info.m_waveStrength = 0.10f;
			info.m_waveWidth = 0.10f;
			TheSmudgeManager->addScreenDistortion(Vector3(n.at.x, n.at.y, n.at.z + 4.0f * k), info);
		}
		static const Bool s_log = getenv("GX_NUKE_LOG") != nullptr;
		if (s_log)
			fprintf(stderr, "GX_NUKE at (%.1f,%.1f,%.1f) light %.2f k %.2f amount %.2f alive %d shake in %u frames\n", n.at.x, n.at.y, n.at.z, s_day, k, n.amount, alive, n.shakeAt - now);
		s_nukes.push_back(n);
		return TRUE;
	}

	/// GameClient::s_nukeHook
	Bool detonate(const Coord3D *pos, Real k, Int shake) { return begin(pos, k, shake, 0); }
	/// GameClient::s_fuelAirHook (the list's own camera shake is played by the list)
	Bool detonateFuelAir(const Coord3D *pos, Real k) { return begin(pos, k, -1, 1); }

	/// light on everything around: a hard white one, then the ball's own as it burns. Each also pushes smoke, dust and trees about.
	/// Not in the frame of the detonation, and not both at once: relighting the ground costs some 5 ms each
	void light(const Nuke &n, Bool white)
	{
		if (TheDisplay == nullptr || (s_skip & 1))
			return;
		if (n.kind == 1 && !TheGlobalData->isExplosionDynamicLights())
			return;	// as the LightPulse of its FX list, which this replaces
		W3DDustTrails::claimRing(n.at);	// this one brings its own dust wall
		Coord3D up = n.at;
		up.z += (n.kind == 1 ? (white ? 30.0f : 26.0f) : (white ? 45.0f : 80.0f)) * n.k;
		RGBColor c;
		c.red = 1.0f; c.green = white ? 0.93f : 0.50f; c.blue = white ? 0.80f : 0.18f;
		if (n.kind == 1)
		{
			// a short hard flash, then the fire lights the ground while it burns and its glow dies slowly
			if (white)
				TheDisplay->createLightPulse(&up, &c, 60.0f * n.k, 230.0f * n.k, 1, (UnsignedInt)(11.0f * n.ts));
			else
				TheDisplay->createLightPulse(&up, &c, 50.0f * n.k, 185.0f * n.k, 3, (UnsignedInt)(105.0f * n.ts));
		}
		else if (white)
			TheDisplay->createLightPulse(&up, &c, 95.0f * n.k, 235.0f * n.k, 1, (UnsignedInt)(26.0f * n.ts));
		else
			TheDisplay->createLightPulse(&up, &c, 75.0f * n.k, 215.0f * n.k, 4, (UnsignedInt)(95.0f * n.ts));
	}

	void setOrtho(ParticleSystem *sys, Real vx, Real vy, Real vz)
	{
		sys->m_emissionVelocity.ortho.x.setRange(vx, vx);
		sys->m_emissionVelocity.ortho.y.setRange(vy, vy);
		sys->m_emissionVelocity.ortho.z.setRange(vz, vz);
	}

	/// what the blast throws out: burning fragments, a few bigger pieces that trail smoke, earth
	void throwDebris(Nuke &n)
	{
		const Real k = n.k, sk = sqrtf(n.k), am = n.amount;
		const Coord3D from = { n.at.x, n.at.y, n.at.z + 5.0f * k };
		ParticleSystem *sp = roleSystem(n, FA_SPARK), *tr = roleSystem(n, FA_TRAIL), *cl = roleSystem(n, FA_CLOD);
		const Int sparks = (Int)(84.0f * am), pieces = (Int)(9.0f * am);
		for (Int i = 0; sp != nullptr && i < sparks; ++i)
		{
			const Bool piece = i < pieces;
			const Real a = GameClientRandomValueReal(0.0f, 6.2832f), tilt = GameClientRandomValueReal(0.3f, 1.38f), big = GameClientRandomValueReal(0.0f, 1.0f);
			const Real v = (piece ? GameClientRandomValueReal(3.4f, 6.2f) : GameClientRandomValueReal(3.5f, 10.5f)) * sk;
			const Real vx = cosf(a) * sinf(tilt) * v, vy = sinf(a) * sinf(tilt) * v, vz = cosf(tilt) * v;
			const Real fl = (piece ? GameClientRandomValueReal(48.0f, 78.0f) : GameClientRandomValueReal(14.0f, 52.0f)) * sk;
			const Real fz = (piece ? 13.0f + 7.0f * big : 8.0f + 10.0f * big * big) * sk;	// sprite size; the splinter in it is a tenth as thick
			sp->m_lifetime.setRange(fl, fl);
			sp->m_startSize.setRange(fz, fz);
			sp->m_colorKey[0].color.red = 1.0f; sp->m_colorKey[0].color.green = 0.74f; sp->m_colorKey[0].color.blue = 0.42f; sp->m_colorKey[0].frame = 0;
			sp->m_colorKey[1].color.red = 0.9f; sp->m_colorKey[1].color.green = 0.42f; sp->m_colorKey[1].color.blue = 0.14f; sp->m_colorKey[1].frame = (UnsignedInt)(0.6f * fl);
			sp->m_colorKey[2].color.red = sp->m_colorKey[2].color.green = sp->m_colorKey[2].color.blue = 0.0f; sp->m_colorKey[2].frame = (UnsignedInt)fl;	// cools to nothing
			key(sp, 0, 1.0f, 0.0f); key(sp, 1, 0.85f, 0.7f * fl); key(sp, 2, 0.0f, fl);
			setOrtho(sp, vx, vy, vz);
			sp->emitModern(from, from, 1);
			if (tr == nullptr || !piece)
				continue;
			// its path, frame by frame as the particle will fly (damping, then gravity); a puff where it has been, shown when it gets there
			const Real pz0 = 0.42f * fz;
			Real gone = 0.0f, px = from.x, py = from.y, pz = from.z, ux = vx, uy = vy, uz = vz;
			Int puffs = 0;
			for (Int f = 1; f < (Int)fl && puffs < 26; ++f)
			{
				ux *= 0.972f; uy *= 0.972f; uz = uz * 0.972f - 0.12f;
				px += ux; py += uy; pz += uz;
				if (pz < groundAt(px, py))
					break;
				gone += sqrtf(ux * ux + uy * uy + uz * uz);
				if (gone < 0.8f * pz0)
					continue;
				gone = 0.0f;
				++puffs;
				const Real left = 1.0f - (Real)f / fl;
				tr->m_lifetime.setRange((Real)f + 60.0f, (Real)f + 75.0f);
				tr->m_startSize.setRange(pz0 * (0.6f + 0.5f * left), pz0 * (0.85f + 0.5f * left));
				key(tr, 0, 0.0f, 0.0f); key(tr, 1, 0.0f, (Real)f);
				tr->m_alphaKey[2].var.setRange(0.16f + 0.28f * left, 0.22f + 0.36f * left); tr->m_alphaKey[2].frame = (UnsignedInt)f + 2;
				key(tr, 3, 0.0f, (Real)f + 60.0f);
				for (Int c = 0; c < 2; ++c)
					tr->m_colorKey[c].color.red = tr->m_colorKey[c].color.green = tr->m_colorKey[c].color.blue = 0.15f;
				const Coord3D q = { px, py, pz };
				setOrtho(tr, 0.0f, 0.0f, 0.0f);
				tr->emitModern(q, q, 1);
			}
		}
		const Int clods = (Int)(64.0f * am);
		for (Int i = 0; cl != nullptr && i < clods; ++i)
		{
			const Real a = GameClientRandomValueReal(0.0f, 6.2832f), tilt = GameClientRandomValueReal(0.25f, 1.25f);
			const Real v = GameClientRandomValueReal(2.6f, 7.5f) * sk, fl = GameClientRandomValueReal(34.0f, 70.0f) * sk;
			const Real tone = GameClientRandomValueReal(0.22f, 0.5f);
			cl->m_lifetime.setRange(fl, fl);
			cl->m_startSize.setRange(1.0f * k, 2.8f * k);
			for (Int c = 0; c < 2; ++c)
			{
				cl->m_colorKey[c].color.red = n.dust[0] * tone; cl->m_colorKey[c].color.green = n.dust[1] * tone * 0.93f; cl->m_colorKey[c].color.blue = n.dust[2] * tone * 0.85f;
			}
			key(cl, 0, 1.0f, 0.0f); key(cl, 1, 1.0f, 0.75f * fl); key(cl, 2, 0.0f, fl);
			setOrtho(cl, cosf(a) * sinf(tilt) * v, sinf(a) * sinf(tilt) * v, cosf(tilt) * v);
			const Coord3D p = { from.x + cosf(a) * 12.0f * k, from.y + sinf(a) * 12.0f * k, from.z };
			cl->emitModern(p, p, 1);
		}
	}

	/// the ground the fire ran over is burnt black, unevenly; the bomb goes off above the ground and digs no crater to speak of
	void burn(const Nuke &n)
	{
		if (TheTerrainRenderObject == nullptr || (s_skip & 16))
			return;
		W3DScorch::setBurnOnly(250.0f);	// (the classic view draws the stock mark)
		TheTerrainRenderObject->addScorch(Vector3(n.at.x, n.at.y, n.at.z), 78.0f * n.k, SCORCH_1);
		W3DScorch::setBurnOnly(0.0f);
		for (Int i = 0; i < 7; ++i)
		{
			const Real a = 6.2832f * ((Real)i + nest(n, i, 6)) / 7.0f, d = (38.0f + 46.0f * nest(n, i, 7)) * n.k;
			TheTerrainRenderObject->addScorch(Vector3(n.at.x + cosf(a) * d, n.at.y + sinf(a) * d, n.at.z), (30.0f + 34.0f * nest(n, i, 8)) * n.k, (Scorches)(SCORCH_1 + (i & 3)));
		}
		W3DScorch::setBurnOnly(-1.0f);
	}

	/// new particles of a fuel-air blast this frame. Not all in the frame of the detonation: the flash and the fire first,
	/// the rest behind the flash during the next frames
	void spawnFuelAir(Nuke &n, Real t)
	{
		const Real am = n.amount;
		if (n.spawned < SPAWN_STEPS)
		{
			if (n.spawned == 0)
				for (Int role = 0; role < FA_COUNT; ++role)
					roleSystem(n, role);	// all now: they are drawn in this order, what lies behind first
			switch (n.spawned)
			{
				case 0: emit(n, FA_FLASH, 2); emit(n, FA_FIRE, (Int)(76.0f * am)); break;
				case 1: light(n, TRUE); emit(n, FA_WALL, (Int)(150.0f * am)); emit(n, FA_SHADOW, 1); break;
				case 2: emit(n, FA_SMOKE, (Int)(207.0f * am)); break;
				case 3: throwDebris(n); break;
				case 4: light(n, FALSE); emit(n, FA_HAZE, (Int)(60.0f * am)); break;
				default: emit(n, FA_EMBER, (Int)(56.0f * am)); break;
			}
			++n.spawned;
		}
		if (t >= 14.0f && !n.ashDone)
		{
			n.ashDone = TRUE;	// (here: the ground is burnt, once the fire and the dust hide it)
			burn(n);
		}
		if (t > 30.0f && t < 430.0f)
		{
			n.smoulderOwed += am * n.ts * 0.30f;
			if (n.smoulderOwed >= 1.0f) { emit(n, FA_SMOULDER, 1); n.smoulderOwed -= 1.0f; }
		}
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
		if (n.kind == 1)
			spawnFuelAir(n, t);
		else if (n.spawned < SPAWN_STEPS)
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
		if (n.kind == 0 && t > 2.0f && t < 800.0f)
		{
			n.stemOwed += am * n.ts * (t < 60.0f ? 3.4f : (t < 560.0f ? 2.5f : 1.6f));
			const Int c = (Int)n.stemOwed;
			if (c > 0) { emit(n, ROLE_STEM, c); n.stemOwed -= (Real)c; }
		}
		if (n.kind == 0 && t > 3.0f && t < 100.0f)
		{
			n.stemFireOwed += am * n.ts * 0.55f;
			const Int c = (Int)n.stemFireOwed;
			if (c > 0) { emit(n, ROLE_STEMFIRE, c); n.stemFireOwed -= (Real)c; }
		}
		if (n.kind == 0 && t > 40.0f && t < 520.0f && n.k > 0.38f)
		{
			n.smoulderOwed += am * n.ts * 0.32f;
			if (n.smoulderOwed >= 1.0f) { emit(n, ROLE_SMOULDER, 1); n.smoulderOwed -= 1.0f; }
		}
		if (n.kind == 0 && t > 210.0f && !n.ashDone)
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

		Bool any = t < (n.kind == 1 ? 700.0f : 800.0f);
		const Real dt = 1.0f / n.ts;
		for (Int role = 0; role < ROLE_COUNT; ++role)
		{
			ParticleSystem *sys = n.sys[role] != INVALID_PARTICLE_SYSTEM_ID ? TheParticleSystemManager->findParticleSystem(n.sys[role]) : nullptr;
			if (sys == nullptr)
				continue;
			if (n.kind == 1 && (role == FA_CLOD || role == FA_TRAIL || role == FA_SPARK))
			{
				any = any || sys->getFirstParticle() != nullptr;
				continue;	// free flight
			}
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
				if (n.kind == 0 && ((role == ROLE_EMBER && t < 26.0f) || (role == ROLE_STEMFIRE && age < 2)))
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
	GameClient::s_fuelAirHook = nullptr;
}

// GeneralsX @perf dhaap 27/12/2026 one particle of every role is drawn once behind the loading screen (W3DProjectileFX::beginWarmPass,
// which also deletes the systems made here): the first detonation of a match builds no Vulkan pipelines
void W3DNukeFX::warm()
{
	if (s_smokeT == nullptr || s_fireT == nullptr || TheTacticalView == nullptr || TheParticleSystemManager == nullptr)
		return;
	const Coord2D look = TheTacticalView->getPosition2D();
	Nuke n = {};
	n.at.x = look.x; n.at.y = look.y; n.at.z = groundAt(look.x, look.y) + 10.0f;
	n.k = n.ts = n.amount = 1.0f;
	for (Int kind = 0; kind < 2; ++kind)
	{
		n.kind = kind;
		for (ParticleSystemID &id : n.sys)
			id = INVALID_PARTICLE_SYSTEM_ID;
		for (Int role = 0; role < (kind == 1 ? (Int)FA_COUNT : (Int)ROLE_COUNT); ++role)
			if (ParticleSystem *sys = roleSystem(n, role))
			{
				key(sys, 0, 0.5f, 0.0f); key(sys, 1, 0.5f, 30.0f);
				sys->m_lifetime.setRange(30.0f, 30.0f);
				sys->m_startSize.setRange(20.0f, 20.0f);
				sys->emitModern(n.at, n.at, 1);
			}
	}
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
		GameClient::s_fuelAirHook = nullptr;
		return;
	}
	const Bool nukeOn = TheGlobalData->isModernNuke() && TheGlobalData->m_useFX;
	// GeneralsX @feature dhaap 27/12/2026 the fuel-air bomb goes with the other fire explosions (dev: GX_FUELAIR=0 draws it as the plain big fireball)
	static const Bool s_fuelAirDev = !(getenv("GX_FUELAIR") && atoi(getenv("GX_FUELAIR")) == 0);
	const Bool fuelAirOn = s_fuelAirDev && TheGlobalData->isModernFireballs() && TheGlobalData->m_useFX;
	const Bool on = nukeOn || fuelAirOn;
	GameClient::s_nukeHook = nukeOn ? &detonate : nullptr;
	GameClient::s_fuelAirHook = fuelAirOn ? &detonateFuelAir : nullptr;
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
