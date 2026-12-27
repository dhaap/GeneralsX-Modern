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

// FILE: W3DUnitContact.h /////////////////////////////////////////////////////
// GeneralsX @feature dhaap 30/11/2026 ModernUnitContact: soft contact occlusion under units.
// Mobile units (vehicles, infantry, aircraft) get a soft oval occlusion blob on the terrain, sized and oriented from
// the object's geometry footprint, so they sit on the ground instead of reading as stickers. Aircraft blobs grow and
// fade with altitude (a cheap height-scaled drop shadow). Terrain-conforming grids like W3DScorch / W3DLightSplat,
// fixed-function only (dest * (1 - alpha)), capped at MAX_UNIT_CONTACTS per frame. Client-side visuals only.

#pragma once

class WorldHeightMap;

class W3DUnitContacts
{
public:
	enum
	{
		MAX_UNIT_CONTACTS = 384,	///< first units (drawable list order) kept per frame
	};

	/// Draws the blobs for the visible units. Call from the terrain render right after the scorch marks (world
	/// transform = identity). No-op when no unit is visible.
	static void drawUnitContacts(WorldHeightMap &map);

	/// Releases the blob texture (recreated on demand).
	static void releaseResources();
};
