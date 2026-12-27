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


// FILE: W3DDestruction.h /////////////////////////////////////////////////////
// GeneralsX @feature dhaap 11/12/2026 ModernDestruction. When a structure starts to die
// (its object dead, or a civilian building turning to RUBBLE) its site gets
//   - a collapse dust surge: low dust billowing outward along the ground from the footprint for ~1.5 s, spreading to
//     about twice the building's size, lingering and drifting with the breeze,
//   - a long smoke column: dark soot rising from the ruins and leaning with the breeze for 1-3 minutes (by size),
//     thinning out at the end.
// Client-side visuals only (reads drawables, never writes game logic; systems are not saved). Buildings already in
// ruins when the map starts are ignored. Max MAX_COLUMNS columns run at once (the oldest stops first).
// Stage 2 (12/12/2026): player buildings lean about a base edge in two breaks while they sink (instance transform only),
// and leave persistent rubble: a scorch decal and 2-6 low rubble heaps (client drawables, DRAWABLE_STATUS_NO_SAVE).
// Dev: GX_DESTRUCTION=dustSize,dustAlpha,columnLife,columnSize,columnAlpha,lean,rubbleScale (1,...,1), GX_DESTRUCTION_LOG=1.

#pragma once

class W3DDestruction
{
public:
	enum { MAX_COLUMNS = 6, MAX_SITES = 32, MAX_RUBBLE = 120 };	// MAX_RUBBLE: client rubble heaps kept (oldest removed)
	static void update();	///< once per rendered frame
	static void reset();	///< new map
	static bool isRubble(unsigned int drawableID);	///< a client rubble heap of a destroyed building
};
