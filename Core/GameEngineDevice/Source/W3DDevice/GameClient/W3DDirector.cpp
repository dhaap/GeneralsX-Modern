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

// FILE: W3DDirector.cpp //////////////////////////////////////////////////////
// GeneralsX @feature dhaap 09/12/2026 Showcase: see W3DDirector.h.
///////////////////////////////////////////////////////////////////////////////

#include "W3DDevice/GameClient/W3DDirector.h"

#include "Common/GameType.h"
#include "Common/ObjectStatusTypes.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Object.h"
#include "GameLogic/TerrainLogic.h"
#include "GameLogic/Module/BodyModule.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>

namespace
{
	const Real CELL = 100.0f;			// heat grid cell size (world units, 10 terrain tiles)
	const Real HEAT_TAU = 5.0f;			// heat decay time constant (s of game time)
	const UnsignedInt SCAN_FRAMES = 10;	// object scan interval (logic frames)
	const Real EDGE_MARGIN = 120.0f;

	enum ShotType { SHOT_ESTABLISH = 0, SHOT_ORBIT, SHOT_DOLLY, SHOT_PUSHIN, SHOT_CRANE, SHOT_TYPES };
	const char *const s_shotNames[SHOT_TYPES] = { "establish", "orbit", "dolly", "push-in", "crane" };

	struct Shot
	{
		ShotType type;
		Real cx, cy;						// framed point at the start of the shot
		Real yaw0, yaw1, pitch0, pitch1, dist0, dist1;
		Real panX, panY;					// pivot travel over the shot (dolly / establishing)
		Real length;						// s
	};

	int s_enabled = -1;
	bool s_haveGrid = false;
	Region3D s_ext;
	int s_nx = 0, s_ny = 0;
	std::vector<Real> s_heat, s_wx, s_wy;	// heat and heat-weighted position sums per cell
	UnsignedInt s_lastScan = 0;
	UnsignedInt s_lastDecay = 0;
	unsigned s_rng = 0x9E3779B9u;
	Shot s_shot;
	bool s_haveShot = false;
	Real s_t = 0.0f;
	int s_shotIndex = 0;
	ShotType s_lastType = SHOT_ESTABLISH;
	Real s_prevX[2] = { -1.0e9f, -1.0e9f }, s_prevY[2] = { -1.0e9f, -1.0e9f };
	Real s_trackX = 0.0f, s_trackY = 0.0f;	// smoothed drift toward the local action during a shot
	UnsignedInt s_matchFrameSeen = 0;
	Real s_pitchBump = 0.0f;			// extra pitch to clear hills (rad)
	double s_dirTime = -1.0;			// director clock (s of game time)

	Real frand()
	{
		s_rng = s_rng * 1664525u + 1013904223u;
		return (Real)((s_rng >> 8) & 0xFFFFFF) / (Real)0x1000000;
	}
	Real frange(Real a, Real b) { return a + (b - a) * frand(); }
	Real clampf(Real v, Real a, Real b) { return v < a ? a : (v > b ? b : v); }
	Real lerpf(Real a, Real b, Real t) { return a + (b - a) * t; }

	bool inMatch()
	{
		return TheGameLogic != nullptr && TheGameLogic->isInGame() && !TheGameLogic->isInShellGame() && !TheGameLogic->isLoadingMap()
			&& TheTerrainLogic != nullptr;
	}

	void resetAll()
	{
		s_haveGrid = false;
		s_haveShot = false;
		s_shotIndex = 0;
		s_dirTime = -1.0;
		s_heat.clear(); s_wx.clear(); s_wy.clear();
		s_prevX[0] = s_prevX[1] = s_prevY[0] = s_prevY[1] = -1.0e9f;
	}

	bool ensureGrid()
	{
		if (s_haveGrid)
			return true;
		TheTerrainLogic->getExtent(&s_ext);
		const Real w = s_ext.hi.x - s_ext.lo.x, h = s_ext.hi.y - s_ext.lo.y;
		if (w < 4 * CELL || h < 4 * CELL)
			return false;
		s_nx = (int)(w / CELL) + 1;
		s_ny = (int)(h / CELL) + 1;
		s_heat.assign(s_nx * s_ny, 0.0f);
		s_wx.assign(s_nx * s_ny, 0.0f);
		s_wy.assign(s_nx * s_ny, 0.0f);
		s_haveGrid = true;
		s_lastScan = s_lastDecay = TheGameLogic->getFrame();
		return true;
	}

	void addHeat(Real x, Real y, Real w)
	{
		if (!s_haveGrid)
			return;
		const int ix = (int)((x - s_ext.lo.x) / CELL), iy = (int)((y - s_ext.lo.y) / CELL);
		if (ix < 0 || iy < 0 || ix >= s_nx || iy >= s_ny)
			return;
		const int i = iy * s_nx + ix;
		s_heat[i] += w;
		s_wx[i] += w * x;
		s_wy[i] += w * y;
	}

	void decay(UnsignedInt frame)
	{
		if (frame <= s_lastDecay)
			return;
		const Real k = expf(-(Real)(frame - s_lastDecay) / ((Real)LOGICFRAMES_PER_SECOND * HEAT_TAU));
		s_lastDecay = frame;
		for (size_t i = 0; i < s_heat.size(); ++i)
		{
			s_heat[i] *= k; s_wx[i] *= k; s_wy[i] *= k;
		}
	}

	// Units in combat, burning objects and damaged structures (read only).
	void scanObjects()
	{
		for (Object *obj = TheGameLogic->getFirstObject(); obj != nullptr; obj = obj->getNextObject())
		{
			if (obj->isEffectivelyDead() || obj->isNeutralControlled())
				continue;
			const Coord3D *p = obj->getPosition();
			Real w = 0.0f;
			const Bool structure = obj->isKindOf(KINDOF_STRUCTURE);
			if (obj->testStatus(OBJECT_STATUS_IS_FIRING_WEAPON))
				w += structure ? 0.2f : 0.35f;
			else if (obj->testStatus(OBJECT_STATUS_IS_ATTACKING))
				w += 0.2f;
			if (obj->testStatus(OBJECT_STATUS_AFLAME))
				w += 0.25f;
			if (structure && obj->getBodyModule() != nullptr)
			{
				const BodyDamageType d = obj->getBodyModule()->getDamageState();
				if (d == BODY_REALLYDAMAGED)
					w += 0.08f;
				else if (d == BODY_DAMAGED)
					w += 0.03f;
			}
			if (w > 0.0f)
				addHeat(p->x, p->y, w);
		}
	}

	// Score of the 3x3 block around cell (ix, iy) and its heat-weighted centre.
	Real blockScore(int ix, int iy, Real &cx, Real &cy)
	{
		Real s = 0.0f, sx = 0.0f, sy = 0.0f;
		for (int y = iy - 1; y <= iy + 1; ++y)
			for (int x = ix - 1; x <= ix + 1; ++x)
			{
				if (x < 0 || y < 0 || x >= s_nx || y >= s_ny)
					continue;
				const int i = y * s_nx + x;
				s += s_heat[i]; sx += s_wx[i]; sy += s_wy[i];
			}
		if (s > 1.0e-4f)
		{
			cx = sx / s; cy = sy / s;
		}
		else
		{
			cx = s_ext.lo.x + (ix + 0.5f) * CELL; cy = s_ext.lo.y + (iy + 0.5f) * CELL;
		}
		return s;
	}

	void clampToMap(Real &x, Real &y)
	{
		x = clampf(x, s_ext.lo.x + EDGE_MARGIN, s_ext.hi.x - EDGE_MARGIN);
		y = clampf(y, s_ext.lo.y + EDGE_MARGIN, s_ext.hi.y - EDGE_MARGIN);
	}

	// View forward direction for a yaw (camera sits at target + (sin a, -cos a) * horizontal distance).
	void forward(Real yaw, Real &fx, Real &fy) { fx = -sinf(yaw); fy = cosf(yaw); }

	// Keep the view looking into the map near its edges (the void beyond the border is not worth showing).
	Real yawIntoMap(Real x, Real y, Real yaw)
	{
		Real fx, fy;
		forward(yaw, fx, fy);
		const Real lookX = x + fx * 700.0f, lookY = y + fy * 700.0f;
		const bool outside = lookX < s_ext.lo.x || lookX > s_ext.hi.x || lookY < s_ext.lo.y || lookY > s_ext.hi.y;
		if (!outside)
			return yaw;
		const Real cx = 0.5f * (s_ext.lo.x + s_ext.hi.x) - x, cy = 0.5f * (s_ext.lo.y + s_ext.hi.y) - y;
		return atan2f(-cx, cy) + DEG_TO_RADF(frange(-35.0f, 35.0f));
	}

	void planShot()
	{
		// best block, with a penalty for the last two framed places so the film moves around the battle
		Real best = -1.0f, bestRaw = 0.0f, bx = 0.0f, by = 0.0f;
		Real total = 0.0f, tx = 0.0f, ty = 0.0f;
		for (int iy = 0; iy < s_ny; ++iy)
			for (int ix = 0; ix < s_nx; ++ix)
			{
				const int i = iy * s_nx + ix;
				total += s_heat[i]; tx += s_wx[i]; ty += s_wy[i];
				if (s_heat[i] < 0.05f)
					continue;
				Real cx, cy;
				const Real raw = blockScore(ix, iy, cx, cy);
				Real score = raw;
				for (int k = 0; k < 2; ++k)
				{
					const Real dx = cx - s_prevX[k], dy = cy - s_prevY[k];
					if (dx * dx + dy * dy < 300.0f * 300.0f)
						score *= (k == 0) ? 0.45f : 0.7f;
				}
				if (score > best)
				{
					best = score; bestRaw = raw; bx = cx; by = cy;
				}
			}

		const bool quiet = bestRaw < 6.0f;	// less than about one unit firing steadily
		ShotType type;
		if (quiet || s_shotIndex % 4 == 3)
			type = SHOT_ESTABLISH;
		else
		{
			do { type = (ShotType)(1 + (int)(frand() * (SHOT_TYPES - 1))); } while (type == s_lastType || type >= SHOT_TYPES);
		}
		if (quiet)
		{
			if (total > 0.05f)
			{
				bx = tx / total; by = ty / total;	// centre of whatever is going on
			}
			else if (best < 0.0f)
			{
				bx = 0.5f * (s_ext.lo.x + s_ext.hi.x); by = 0.5f * (s_ext.lo.y + s_ext.hi.y);
			}
		}
		clampToMap(bx, by);

		Shot &s = s_shot;
		s.type = type;
		s.cx = bx; s.cy = by;
		s.length = frange(6.0f, 10.0f);
		s.panX = s.panY = 0.0f;
		Real yaw = yawIntoMap(bx, by, DEG_TO_RADF(frange(-180.0f, 180.0f)));
		const Real dir = frand() < 0.5f ? -1.0f : 1.0f;
		switch (type)
		{
		case SHOT_ESTABLISH:
		{
			s.length = frange(7.0f, 9.0f);
			s.dist0 = frange(680.0f, 760.0f); s.dist1 = s.dist0 * 0.94f;
			s.pitch0 = DEG_TO_RADF(frange(40.0f, 45.0f)); s.pitch1 = s.pitch0 - DEG_TO_RADF(2.0f);
			s.yaw0 = yaw; s.yaw1 = yaw + dir * DEG_TO_RADF(12.0f);
			Real fx, fy; forward(yaw, fx, fy);
			s.panX = -fy * dir * 160.0f; s.panY = fx * dir * 160.0f;	// slow sideways pan
			break;
		}
		case SHOT_ORBIT:
			s.dist0 = frange(200.0f, 240.0f); s.dist1 = s.dist0;
			s.pitch0 = DEG_TO_RADF(frange(24.0f, 28.0f)); s.pitch1 = s.pitch0;
			s.yaw0 = yaw; s.yaw1 = yaw + dir * DEG_TO_RADF(frange(28.0f, 40.0f));
			break;
		case SHOT_DOLLY:
		{
			s.dist0 = frange(220.0f, 260.0f); s.dist1 = s.dist0;
			s.pitch0 = DEG_TO_RADF(frange(25.0f, 29.0f)); s.pitch1 = s.pitch0;
			s.yaw0 = yaw; s.yaw1 = yaw + dir * DEG_TO_RADF(4.0f);
			Real fx, fy; forward(yaw, fx, fy);
			const Real travel = frange(140.0f, 200.0f);
			s.cx -= -fy * dir * travel * 0.5f; s.cy -= fx * dir * travel * 0.5f;	// start on one side, end on the other
			s.panX = -fy * dir * travel; s.panY = fx * dir * travel;
			break;
		}
		case SHOT_PUSHIN:
			s.dist0 = frange(400.0f, 440.0f); s.dist1 = frange(200.0f, 230.0f);
			s.pitch0 = DEG_TO_RADF(frange(34.0f, 37.0f)); s.pitch1 = DEG_TO_RADF(frange(25.0f, 28.0f));
			s.yaw0 = yaw; s.yaw1 = yaw + dir * DEG_TO_RADF(8.0f);
			break;
		case SHOT_CRANE:
		default:
			s.dist0 = frange(320.0f, 360.0f); s.dist1 = frange(220.0f, 250.0f);
			s.pitch0 = DEG_TO_RADF(frange(46.0f, 52.0f)); s.pitch1 = DEG_TO_RADF(frange(26.0f, 29.0f));
			s.yaw0 = yaw; s.yaw1 = yaw + dir * DEG_TO_RADF(15.0f);
			break;
		}

		s_prevX[1] = s_prevX[0]; s_prevY[1] = s_prevY[0];
		s_prevX[0] = bx; s_prevY[0] = by;
		s_lastType = type;
		s_trackX = s_trackY = 0.0f;
		s_t = 0.0f;
		s_haveShot = true;
		fprintf(stderr, "[GX_DIRECTOR] shot %d: %s at %.0f,%.0f heat %.1f, %.1f s (frame %u)\n", s_shotIndex, s_shotNames[type],
			bx, by, bestRaw, s.length, TheGameLogic->getFrame());
		fflush(stderr);
		++s_shotIndex;
	}

	// mostly linear progress with soft starts / ends (a dead start after a cut looks static)
	Real ease(Real t)
	{
		t = clampf(t, 0.0f, 1.0f);
		const Real smooth = t * t * (3.0f - 2.0f * t);
		return lerpf(t, smooth, 0.5f);
	}
}

Bool W3DDirector_Enabled()
{
	if (s_enabled < 0)
	{
		const char *v = getenv("GX_DIRECTOR");
		s_enabled = (v != nullptr && *v != 0 && *v != '0') ? 1 : 0;
		if (const char *seed = getenv("GX_DIRECTOR_SEED"))
			s_rng ^= (unsigned)atoi(seed) * 2654435761u;
	}
	return s_enabled != 0;
}

void W3DDirector_NoteExplosion(const Coord3D &pos, Real radius)
{
	if (!W3DDirector_Enabled() || !inMatch() || !ensureGrid())
		return;
	addHeat(pos.x, pos.y, clampf(radius / 80.0f, 0.3f, 3.0f));	// short-lived: the units fighting count more
}

Bool W3DDirector_Update(Real dt, W3DDirectorShot &out)
{
	if (!W3DDirector_Enabled())
		return FALSE;
	if (!inMatch())
	{
		if (s_haveGrid)
			resetAll();
		return FALSE;
	}
	const UnsignedInt frame = TheGameLogic->getFrame();
	if (frame < s_matchFrameSeen)	// a new match (replay restarted)
		resetAll();
	s_matchFrameSeen = frame;
	if (!ensureGrid())
		return FALSE;

	if (frame >= s_lastScan + SCAN_FRAMES)
	{
		s_lastScan = frame;
		decay(frame);
		scanObjects();
	}

	// Shot time follows the game clock but advances smoothly per render frame: wall-clock steps, held within
	// -0.25 .. +0.05 s of the logic time (stops while paused / held by the peer lock, catches up in fast-forward).
	const double logicTime = (double)frame / (double)LOGICFRAMES_PER_SECOND;
	if (s_dirTime < 0.0)
		s_dirTime = logicTime;
	const double prev = s_dirTime;
	s_dirTime += dt;
	if (s_dirTime > logicTime + 0.05) s_dirTime = logicTime + 0.05;
	if (s_dirTime < logicTime - 0.25) s_dirTime = logicTime - 0.25;
	dt = s_dirTime > prev ? (Real)(s_dirTime - prev) : 0.0f;

	s_t += dt;
	if (!s_haveShot || s_t >= s_shot.length)
		planShot();

	const Shot &s = s_shot;
	const Real u = ease(s_t / s.length);
	Real x = s.cx + s.panX * u;
	Real y = s.cy + s.panY * u;

	// follow the local action a little (fights move), smoothly and never more than 90 units
	if (s.type != SHOT_ESTABLISH)
	{
		const int ix = (int)((x - s_ext.lo.x) / CELL), iy = (int)((y - s_ext.lo.y) / CELL);
		Real cx, cy;
		if (blockScore(ix, iy, cx, cy) > 0.5f)
		{
			const Real k = 1.0f - expf(-dt * 0.35f);
			s_trackX += (clampf(cx - x, -90.0f, 90.0f) - s_trackX) * k;
			s_trackY += (clampf(cy - y, -90.0f, 90.0f) - s_trackY) * k;
		}
		x += s_trackX; y += s_trackY;
	}
	clampToMap(x, y);

	out.x = x;
	out.y = y;
	out.yawRad = lerpf(s.yaw0, s.yaw1, u);
	out.pitchRad = lerpf(s.pitch0, s.pitch1, u);
	out.distance = lerpf(s.dist0, s.dist1, u);

	// keep the camera clear of the terrain (hills between the camera and the target): steepen the view, smoothly
	// (rises quickly, relaxes slowly, so a hill passing under a moving camera does not make it twitch)
	const Real groundAtTarget = TheTerrainLogic->getGroundHeight(x, y);
	Real need = 0.0f;
	for (int i = 0; i < 10; ++i, need += DEG_TO_RADF(3.0f))
	{
		const Real p = out.pitchRad + need;
		const Real hd = out.distance * cosf(p);
		const Real camX = x + sinf(out.yawRad) * hd, camY = y - cosf(out.yawRad) * hd;
		const Real camZ = groundAtTarget + out.distance * sinf(p);
		if (camZ > TheTerrainLogic->getGroundHeight(camX, camY) + 45.0f)
			break;
	}
	if (s_t <= dt)
		s_pitchBump = need;	// first frame of a shot: no easing across the cut
	else
		s_pitchBump += (need - s_pitchBump) * clampf(dt * (need > s_pitchBump ? 3.0f : 0.5f), 0.0f, 1.0f);
	out.pitchRad += s_pitchBump;
	return TRUE;
}
