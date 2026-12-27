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


// FILE: W3DLightCones.h //////////////////////////////////////////////////////
// GeneralsX @feature dhaap 11/12/2026 ModernLightCones: volumetric light cones for vehicle headlights
// (the ModernTimeOfDay headlight slots: moving ground vehicles near the camera at night / dusk) and searchlights (visible
// SEARCHLIGHTBEAM sub-objects, e.g. the SearchLight prop at night). Sources add their cones every frame; W3DPostProcess
// draws them in one post pass (LightConesPS: light scattered in the air + a light pool on the ground) and clears the list.
// Dev: GX_LIGHTCONES=scatter,pool,headIntensity,searchIntensity (defaults below), GX_LIGHTCONES_DEBUG=1 (air term only),
// GX_LIGHTCONES_LOG=1 (cone count every 2 s).

#pragma once

class Vector3;

class W3DLightCones
{
public:
	enum { MAX_CONES = 16 };
	enum Kind { KIND_HEADLIGHT, KIND_SEARCHLIGHT };
	/// apex, unit axis, range (world), tan of the half angle, lamp radius at the apex, colour x intensity
	static void add(Kind kind, const Vector3 &apex, const Vector3 &axis, float range, float tanHalf, float lampRadius,
		const Vector3 &colour);
	static int count();
	static void clear();
	static float headIntensity();
	static float searchIntensity();
};
