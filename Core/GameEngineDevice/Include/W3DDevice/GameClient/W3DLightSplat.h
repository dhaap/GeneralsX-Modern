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

// FILE: W3DLightSplat.h //////////////////////////////////////////////////////
// GeneralsX @feature dhaap 27/11/2026 Explosion light splats (Phase 3A-1).
// Additive, terrain-conforming ground glow (warm radial gradient, no depth write) drawn under every active
// modern explosion light pulse (W3DDynamicLight::isModernPulse, TheGlobalData->m_modernExplosionLights).
// Its brightness follows the light's current envelope. Built like W3DScorch (one quad per heightmap cell,
// same triangle split as the terrain), fixed-function only, capped at MAX_LIGHT_SPLATS per frame.

#pragma once

#include "WW3D2/robjlist.h"

class WorldHeightMap;

class W3DLightSplats
{
public:
	enum
	{
		MAX_LIGHT_SPLATS = 32,	///< brightest splats kept per frame
	};

	/// Draws the splats for the enabled modern pulses in dynamicLights. Call from the terrain render right after
	/// the scorch marks (world transform = identity, no SM3 program bound). No-op when nothing is lit.
	static void drawLightSplats(WorldHeightMap &map, RefRenderObjListClass *dynamicLights);

	/// Releases the splat texture (recreated on demand).
	static void releaseResources();
};
