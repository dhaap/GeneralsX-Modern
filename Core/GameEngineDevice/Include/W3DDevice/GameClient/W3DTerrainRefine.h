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

// GeneralsX @feature dhaap 10/12/2026 ModernTerrainMesh (roadmap G5): smooth terrain silhouettes.
// Every height-map cell of the render mesh is split 2x2 (9 vertices, 8 triangles). The new vertices take every
// attribute (uv, blend uv, baked light + blend alpha) from the coarse cell exactly as the coarse triangles interpolate it,
// and only the height comes from a Catmull-Rom curve through the height-map vertices, limited to the range of the
// segment's own vertices (no overshoot at cliff feet / tops). Edge midpoints use only the 4 vertices along their edge, so
// neighbouring cells agree: no cracks. Render mesh only; logic heights are unchanged.
//
// Vertex layout of a refined cell, in the cell's stored corner order c0..c3 (the coarse cell's vertex order, which
// FLIP_TRIANGLES rotates so that the coarse diagonal is always c0-c2): s[b][a] = vertex 3b+a with
// s[0][0]=c0, s[0][2]=c1, s[2][2]=c2, s[2][0]=c3; each sub-quad is split along the same diagonal direction.

#pragma once

#include "W3DDevice/GameClient/WorldHeightMap.h"
#include "WW3D2/dx8fvf.h"
#include <math.h>

namespace TerrainRefine
{
enum { VERTS_PER_CELL = 9, INDICES_PER_CELL = 24, TRIS_PER_CELL = 8 };

float strength();	// GX_TERRAINMESH=strength[,threshold] (0..1.5, default 1), defined in HeightMap.cpp
float threshold();	// smaller height changes than this (world units) are dropped: flat cells stay 2 triangles

inline float rawHeight(WorldHeightMap *map, int x, int y)
{
	const int w = map->getXExtent(), h = map->getYExtent();
	x = x < 0 ? 0 : (x > w - 1 ? w - 1 : x);
	y = y < 0 ? 0 : (y > h - 1 ? h - 1 : y);
	return (float)map->getHeight(x, y) * MAP_HEIGHT_SCALE;
}

inline void crWeights(float t, float w[4])
{
	const float t2 = t * t, t3 = t2 * t;
	w[0] = 0.5f * (-t3 + 2.0f * t2 - t);
	w[1] = 0.5f * (3.0f * t3 - 5.0f * t2 + 2.0f);
	w[2] = 0.5f * (-3.0f * t3 + 4.0f * t2 + t);
	w[3] = 0.5f * (t3 - t2);
}

// Smooth height at data-index coordinates (kx, ky) (map data index space, border included), world units.
// On a grid line (fx or fy == 0) only the vertices on that line count: edge midpoints match between cells.
inline float smoothHeight(WorldHeightMap *map, float kx, float ky)
{
	const float maxX = (float)(map->getXExtent() - 1), maxY = (float)(map->getYExtent() - 1);
	if (!(kx >= 0.0f)) kx = 0.0f;
	if (!(ky >= 0.0f)) ky = 0.0f;
	if (kx > maxX) kx = maxX;
	if (ky > maxY) ky = maxY;
	const int ix = (int)floorf(kx), iy = (int)floorf(ky);
	float fx = kx - (float)ix, fy = ky - (float)iy;
	if (fx < 1e-4f) fx = 0.0f;
	if (fy < 1e-4f) fy = 0.0f;
	float wx[4], wy[4];
	crWeights(fx, wx);
	crWeights(fy, wy);
	float sum = 0.0f;
	float lo = 1e30f, hi = -1e30f;
	for (int b = 0; b < 4; ++b)
	{
		float row = 0.0f;
		for (int a = 0; a < 4; ++a)
		{
			const float hv = rawHeight(map, ix - 1 + a, iy - 1 + b);
			row += wx[a] * hv;
			// limiter range: the vertices of the segment / cell this point lies in
			const bool inX = (a == 1) || (a == 2 && fx > 0.0f);
			const bool inY = (b == 1) || (b == 2 && fy > 0.0f);
			if (inX && inY)
			{
				lo = hv < lo ? hv : lo;
				hi = hv > hi ? hv : hi;
			}
		}
		sum += wy[b] * row;
	}
	return sum < lo ? lo : (sum > hi ? hi : sum);
}

inline unsigned avgColor(unsigned a, unsigned b)
{
	return ((a >> 1) & 0x7f7f7f7fu) + ((b >> 1) & 0x7f7f7f7fu) + (a & b & 0x01010101u);
}

inline void avgVertex(const VertexFormatXYZDUV2 &a, const VertexFormatXYZDUV2 &b, VertexFormatXYZDUV2 &o)
{
	o.x = 0.5f * (a.x + b.x); o.y = 0.5f * (a.y + b.y); o.z = 0.5f * (a.z + b.z);
	o.diffuse = avgColor(a.diffuse, b.diffuse);
	o.u1 = 0.5f * (a.u1 + b.u1); o.v1 = 0.5f * (a.v1 + b.v1);
	o.u2 = 0.5f * (a.u2 + b.u2); o.v2 = 0.5f * (a.v2 + b.v2);
}

inline void avgVertex(const VertexFormatXYZNDUV2 &a, const VertexFormatXYZNDUV2 &b, VertexFormatXYZNDUV2 &o)
{
	o.x = 0.5f * (a.x + b.x); o.y = 0.5f * (a.y + b.y); o.z = 0.5f * (a.z + b.z);
	o.nx = 0.5f * (a.nx + b.nx); o.ny = 0.5f * (a.ny + b.ny); o.nz = 0.5f * (a.nz + b.nz);
	o.diffuse = avgColor(a.diffuse, b.diffuse);
	o.u1 = 0.5f * (a.u1 + b.u1); o.v1 = 0.5f * (a.v1 + b.v1);
	o.u2 = 0.5f * (a.u2 + b.u2); o.v2 = 0.5f * (a.v2 + b.v2);
}

// c[4]: the coarse cell in stored order (diagonal c0-c2). out[9]: the refined cell.
// Returns true when any new vertex left the coarse surface (the cell needs its 8 triangles). A height change smaller
// than the threshold is dropped per vertex; edge midpoints depend only on their edge, so neighbours drop the same ones.
template <class V>
inline bool refineCell(const V *c, WorldHeightMap *map, float s, float thr, V *out)
{
	out[0] = c[0]; out[2] = c[1]; out[8] = c[2]; out[6] = c[3];
	avgVertex(c[0], c[1], out[1]);
	avgVertex(c[1], c[2], out[5]);
	avgVertex(c[2], c[3], out[7]);
	avgVertex(c[3], c[0], out[3]);
	avgVertex(c[0], c[2], out[4]);
	if (s <= 0.0f)
		return false;
	bool curved = false;
	const float border = (float)map->getBorderSizeInline();
	const float inv = 1.0f / MAP_XY_FACTOR;
	static const int mids[5] = { 1, 3, 4, 5, 7 };
	for (int k = 0; k < 5; ++k)
	{
		V &v = out[mids[k]];
		const float hs = smoothHeight(map, v.x * inv + border, v.y * inv + border);
		const float dz = s * (hs - v.z);
		if (dz > thr || dz < -thr)
		{
			v.z += dz;
			curved = true;
		}
	}
	return curved;
}

// The coarse 2 triangles of a cell from its refined vertices (same diagonal and winding).
inline void flatCellIndices(unsigned short *ib, int base)
{
	ib[0] = (unsigned short)base; ib[1] = (unsigned short)(base + 8); ib[2] = (unsigned short)(base + 6);
	ib[3] = (unsigned short)base; ib[4] = (unsigned short)(base + 2); ib[5] = (unsigned short)(base + 8);
}

// 24 indices of one refined cell whose 9 vertices start at base (same winding as the coarse (0,2,3),(0,1,2)).
inline void cellIndices(unsigned short *ib, int base)
{
	for (int b = 0; b < 2; ++b)
		for (int a = 0; a < 2; ++a)
		{
			const int q0 = base + 3 * b + a, q1 = q0 + 1, q2 = q0 + 4, q3 = q0 + 3;
			ib[0] = (unsigned short)q0; ib[1] = (unsigned short)q2; ib[2] = (unsigned short)q3;
			ib[3] = (unsigned short)q0; ib[4] = (unsigned short)q1; ib[5] = (unsigned short)q2;
			ib += 6;
		}
}
}
