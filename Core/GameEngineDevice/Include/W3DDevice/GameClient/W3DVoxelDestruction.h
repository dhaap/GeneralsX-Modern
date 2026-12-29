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

// FILE: W3DVoxelDestruction.h ////////////////////////////////////////////////
// GeneralsX @feature dhaap 27/12/2026 ModernVoxelDestruction: buildings break apart where they are hit.
// Every hit building gets a coarse voxel grid in its own space, made from the meshes it shows: wall shell, and inside it a
// guessed structure of storey slabs and partitions (the old models are hollow). A hit carves a ragged volume out of the grid;
// material that is left without support falls. Drawing: the building's own meshes are clipped against the carve density
// (MeshLitMatCut* shaders, a texture of grid slices), and what the opening shows is real geometry made from the grid
// (VoxelCapPS): the inner side of the walls, broken slabs, sections, rubble, rebar, lit by a march through the grid.
// The inner side of the walls and roof is the back face of the building's own skin (the cut programs draw a carved building
// two-sided); the sun shadow map and the camera depth prepass clip the same volume (ShadowDepthCut*), so an opening lets
// light in. What goes flies as solid debris (blocks and slabs in the wall's colour). Support: load goes down, a wall arches
// over a narrow hole, and what would hang out too far comes down with the hit that undermined it, or the hit is made
// smaller: nothing is left floating.
// The voxels are the data, never the look. W3DBuildingDamage owns the hits (surface search, chunks, dust) and calls carve().
// Client visuals only: no game logic, health, pathing or CRC is touched; random numbers are hashes of grid positions.

#pragma once

#include <vector>
#include "Lib/BaseType.h"
#include "WWMath/vector3.h"

class CameraClass;
class Drawable;
class Object;

class W3DVoxelDestruction
{
public:
	enum { MAX_BUILDINGS = 24, MAX_X = 72, MAX_Y = 72, MAX_Z = 40 };
	struct Piece { Vector3 pos; float size; };	///< world: material that broke off (centre of a few cells)
	struct Stats { Int buildings, cells, quads, bytes; float lastBuildMs, lastVoxelMs; Int carves, fallen, debris; };

	static Bool enabled();	///< option on (the classic view only hides it)
	/// carve where a shot struck. worldNrm: the hit wall's outward normal, dir: the shot's direction. removed: pieces knocked out
	/// by the blast, fallen: pieces that lost their support. blast: 0 = a solid shot (a deep, clean hole), 1 = an explosive
	/// warhead (a wide, shallow crater, more soot around it, more debris thrown further). FALSE: this object has no grid (too small, no meshes, limits).
	static Bool carve(const Object *obj, Drawable *draw, const Vector3 &worldHit, const Vector3 &worldNrm, const Vector3 &dir,
		float radius, float scorch, float blast, std::vector<Piece> *removed, std::vector<Piece> *fallen);
	/// GeneralsX @feature dhaap 29/12/2026 ModernParticleCannon: a beam from straight above burns its way down. Takes what stands highest
	/// under the place, one bite a call. burnt: where it was. FALSE: nothing is left there above the ground (or no grid).
	static Bool burnDown(const Object *obj, Drawable *draw, const Vector3 &world, float radius, Vector3 &burnt);
	static Bool isCarved(const Object *obj, const Vector3 &world);	///< is the building already gone at this place?
	static void update(Bool hide);	///< once per rendered frame: model changes, repair, hand the carve to the render objects
	static void render(CameraClass &camera);	///< the insides, before the meshes
	static void clear();	///< forget every building (option switched off)
	static void reset();	///< map change
	static void getStats(Stats &out);
	/// where big pieces of debris hit the ground since the last call (size: the piece's), for a puff of dust each
	static Int takeImpacts(Piece *out, Int max);
};
