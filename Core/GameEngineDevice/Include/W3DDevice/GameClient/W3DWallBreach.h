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

// FILE: W3DWallBreach.h //////////////////////////////////////////////////////
// GeneralsX @feature dhaap 24/12/2026 ModernWallBreach: shell and artillery holes are cut through the wall.
// The wall's pixels inside the torn edge are clipped and its broken thickness is drawn by the MeshLitMatCut shaders; this module
// makes and draws what is behind: a dark room with floor slabs, rubble and bent rebar (the old models are hollow shells).
// W3DBuildingDamage owns the holes and calls build() when one appears or grows. Client visuals only.

#pragma once

#include <vector>
#include "WWMath/vector3.h"

class CameraClass;
class Matrix3D;

class W3DWallBreach
{
public:
	struct Vert { Vector3 pos, nrm; unsigned color; };	///< building-local
	typedef std::vector<Vert> Room;	///< triangle list; empty = nothing behind (a thin wall: seen through)
	/// pos / nrm: hole centre and outward normal in building space (z = 0 on the ground); depth: free space behind the wall
	static void build(Room &room, const Vector3 &pos, const Vector3 &nrm, float radius, float depth);
	static float thickness(float radius) { return 1.1f + 0.3f * radius; }	///< as MeshLitMatCommon HOLE_CUT
	/// this frame's rooms (cleared by beginFrame, drawn by the scene before the meshes)
	static void beginFrame();
	static void submit(const Room *room, const Matrix3D &tm, const Vector3 &worldPos, const Vector3 &worldNrm, float radius);
	static void render(CameraClass &camera);
};
