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

// FILE: W3DBuildingDamage.h //////////////////////////////////////////////////
// GeneralsX @feature dhaap 22/12/2026 ModernBuildingDamage: how a living structure takes heavy hits.
// Every heavy hit (a health drop of at least ~3 % or 40 hp in one logic frame, kinetic / explosive damage only) on a
// structure in view throws, at the hit point on the side facing the attacker:
//   - a spray of concrete chunks on ballistic paths that land, bounce once, settle and fade after a while,
//   - a plaster / concrete dust puff (animated sprite) that hangs and drifts with the breeze,
//   - fine grit trickling down the wall below the hole,
//   - small dust kicks where the bigger chunks land.
// Client-side visuals only: reads health / last damage from the body (never writes game logic), particle systems are
// not saved, nothing under the shroud / fog is shown. Dev: GX_BLDGDMG=chunks,dust,threshold (1,1,1), GX_BLDGDMG_LOG=1.

#pragma once

class CameraClass;

class W3DBuildingDamage
{
public:
	enum { MAX_CHUNKS = 320, MAX_HITS_PER_FRAME = 4 };
	static Bool s_devExactHit;	///< GX_DEV "hit <cls> <count> fx fy fz": the next reported hit strikes where it was reported, not at a random spot of that side
	static void update(CameraClass *camera);	///< once per rendered frame
	static void reset();	///< new map
};
