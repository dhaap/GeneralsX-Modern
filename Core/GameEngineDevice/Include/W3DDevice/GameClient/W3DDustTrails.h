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

// FILE: W3DDustTrails.h //////////////////////////////////////////////////////
// GeneralsX @feature dhaap 08/12/2026 ModernDustTrails.
// Ground vehicles moving over sand / dirt / grass leave a soft dust trail: one client-side particle system per moving
// vehicle (an instance of the stock TechnicalDust template with its per-instance parameters rewritten), attached to the
// drawable so it follows it and dies with it, emitting from a line across the vehicle's rear. Emission rate and puff
// size scale with speed (none when stopped), the amount with the terrain class under the vehicle (none on water,
// paved / urban / snow textures), the colour with the terrain tile colour. Alpha blended billboards, i.e. the soft +
// lit particle path (ModernSoftParticles / ModernLitParticles / ModernUnitReveal). Capped at MAX_EMITTERS systems and
// MAX_PARTICLES live dust particles, nearest the camera first. Client-side visuals only: reads drawables / physics /
// terrain, never writes game logic, systems are not saved.

#pragma once

class CameraClass;

struct Coord3D;

class W3DDustTrails
{
public:
	enum { MAX_EMITTERS = 20, MAX_PARTICLES = 520 };

	/// once per rendered frame (after the particle DRAW)
	static void update(CameraClass *camera);
	/// map unload: forget every emitter (the particle manager deletes the systems itself)
	static void reset();
	/// GeneralsX @feature dhaap 12/12/2026 ModernDustRing: a big blast at pos with the given push reach (the ModernBlastWaves
	/// reach of its shockwave / light pulse) raises a low, expanding, terrain-coloured dust ring; small blasts nothing
	static void addBlastRing(const Coord3D &pos, Real reach);
	static void claimRing(const Coord3D &pos);	///< GeneralsX @feature dhaap 25/12/2026 ModernNuke: this blast draws its own dust, start no ring
	/// GeneralsX @feature dhaap 17/12/2026 ModernProjectiles: the dust colour / amount lookup (false = no dust: water, grass, snow tarmac...)
	static Bool groundDust(Real x, Real y, Real &amount, Real &r, Real &g, Real &b);
};
