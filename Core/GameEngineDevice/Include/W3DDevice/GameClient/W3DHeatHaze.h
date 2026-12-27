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
// FILE: W3DHeatHaze.h ////////////////////////////////////////////////////////
// GeneralsX @feature dhaap 08/12/2026 ModernHeatHaze.
// World-space heat sources for the screen-space heat shimmer pass (W3DPostProcess::applyHeatHaze):
// - lasting fires (the W3DFireLights fire classification, clustered, faded in / out so they never pop),
// - vehicle / jet exhausts (small, always on while the exhaust system emits),
// - explosions (every explosion light pulse with a big enough radius: a short rising column of hot air),
// - shockwave rings (W3DSmudgeManager::addScreenDistortion: a thin turbulent refraction band just inside the
//   pressure front, during the first part of the wave).
// Client-side visuals only (reads particle systems, never game logic). The post pass projects the sources with the
// camera of the depth prepass and writes a half-res distortion mask.
#pragma once

#include "WWMath/vector3.h"

class CameraClass;

class W3DHeatHaze
{
public:
	enum { MAX_HAZE = 16, MAX_RINGS = 4 };

	struct Haze
	{
		Vector3 base;		///< world position of the bottom of the hot column
		float radius;		///< column half width (world units)
		float height;		///< column height (world units, rises along +Z)
		float amp;			///< peak UV offset in world units at the source (projected by the pass)
	};

	struct Ring
	{
		Vector3 centre;
		float radius;		///< current band radius (world units, camera facing)
		float width;		///< band half width (world units)
		float amp;			///< radial offset (world units)
	};

	/// once per rendered frame, before the views are drawn
	static void update(CameraClass *camera);
	/// an explosion light pulse started here (radius = light outer radius)
	static void addBurst(const Vector3 &pos, float lightRadius);
	/// a shockwave ring started here (same timing as the W3DSmudgeManager ring)
	static void addRing(const Vector3 &pos, float radius, unsigned int pullMs, unsigned int waveMs, float waveStrength);
	/// map unload
	static void reset();

	static int getHaze(const Haze *&out);
	static int getRings(const Ring *&out);
	/// seconds, wrapped (noise animation)
	static float getTime();
};
