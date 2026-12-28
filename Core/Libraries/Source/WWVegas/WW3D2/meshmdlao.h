/*
**	Command & Conquer Generals Zero Hour(tm)
**	Copyright 2025 TheSuperHackers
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

// GeneralsX @feature dhaap 27/12/2026 ModernMeshAO: ray tracer shared by the occlusion bake (meshmdlao.cpp) and the
// occlusion-driven refinement of coarse faces (meshmdlio.cpp). Internal to WW3D2.
#pragma once

#include "WWMath/vector3.h"

#include <vector>
#include <algorithm>
#include <cmath>

namespace ModernAO
{
	struct AOTri
	{
		Vector3	A;
		Vector3	E1;
		Vector3	E2;
		int		Mesh;
	};

	struct AONode
	{
		float		Min[3];
		float		Max[3];
		int		Left;		// inner: index of the left child (right = Left + 1); leaf: first triangle
		int		Count;	// 0 = inner node
	};

	struct AOBvh
	{
		std::vector<AOTri>	Tris;
		std::vector<AONode>	Nodes;

		void Bounds(int first, int count, float * mn, float * mx) const
		{
			for (int a = 0; a < 3; a++) { mn[a] = 1.0e30f; mx[a] = -1.0e30f; }
			for (int i = first; i < first + count; i++) {
				const AOTri & t = Tris[i];
				const Vector3 p[3] = { t.A, t.A + t.E1, t.A + t.E2 };
				for (int k = 0; k < 3; k++) {
					for (int a = 0; a < 3; a++) {
						if (p[k][a] < mn[a]) mn[a] = p[k][a];
						if (p[k][a] > mx[a]) mx[a] = p[k][a];
					}
				}
			}
		}

		void Build()
		{
			Nodes.clear();
			if (Tris.empty()) return;
			Nodes.reserve(Tris.size());
			AONode root;
			root.Left = 0;
			root.Count = (int)Tris.size();
			Bounds(0, root.Count, root.Min, root.Max);
			Nodes.push_back(root);
			Split(0);
		}

		void Split(int nodeIndex)
		{
			const int first = Nodes[nodeIndex].Left;
			const int count = Nodes[nodeIndex].Count;
			if (count <= 4) return;
			int axis = 0;
			float ext = -1.0f;
			for (int a = 0; a < 3; a++) {
				const float e = Nodes[nodeIndex].Max[a] - Nodes[nodeIndex].Min[a];
				if (e > ext) { ext = e; axis = a; }
			}
			const int mid = first + count / 2;
			// centroid order, ties by the remaining coordinates: the same triangles always give the same tree
			std::nth_element(Tris.begin() + first, Tris.begin() + mid, Tris.begin() + first + count,
				[axis](const AOTri & x, const AOTri & y) {
					const float cx = x.A[axis] * 3.0f + x.E1[axis] + x.E2[axis];
					const float cy = y.A[axis] * 3.0f + y.E1[axis] + y.E2[axis];
					if (cx != cy) return cx < cy;
					if (x.A.X != y.A.X) return x.A.X < y.A.X;
					if (x.A.Y != y.A.Y) return x.A.Y < y.A.Y;
					if (x.A.Z != y.A.Z) return x.A.Z < y.A.Z;
					return x.Mesh < y.Mesh;
				});
			AONode l, r;
			l.Left = first;
			l.Count = mid - first;
			r.Left = mid;
			r.Count = first + count - mid;
			Bounds(l.Left, l.Count, l.Min, l.Max);
			Bounds(r.Left, r.Count, r.Min, r.Max);
			const int li = (int)Nodes.size();
			Nodes.push_back(l);
			Nodes.push_back(r);
			Nodes[nodeIndex].Left = li;
			Nodes[nodeIndex].Count = 0;
			Split(li);
			Split(li + 1);
		}

		// nearest hit in (tmin, tmax) by a triangle of mesh 'self' or of a mesh with cross[mesh] set; tmax when none
		float Trace(const Vector3 & o, const Vector3 & d, float tmax, int self, const unsigned char * cross) const
		{
			if (Nodes.empty()) return tmax;
			float inv[3];
			for (int a = 0; a < 3; a++) inv[a] = 1.0f / ((fabsf(d[a]) > 1.0e-12f) ? d[a] : ((d[a] < 0.0f) ? -1.0e-12f : 1.0e-12f));
			int stack[64];
			int sp = 0;
			stack[sp++] = 0;
			float best = tmax;
			while (sp > 0) {
				const AONode & n = Nodes[stack[--sp]];
				float t0 = 0.0f, t1 = best;
				bool miss = false;
				for (int a = 0; a < 3; a++) {
					float ta = (n.Min[a] - o[a]) * inv[a];
					float tb = (n.Max[a] - o[a]) * inv[a];
					if (ta > tb) { const float s = ta; ta = tb; tb = s; }
					if (ta > t0) t0 = ta;
					if (tb < t1) t1 = tb;
					if (t0 > t1) { miss = true; break; }
				}
				if (miss) continue;
				if (n.Count == 0) {
					if (sp < 62) {
						// the child whose box centre lies further along the ray goes on the stack first (looked at last)
						const AONode & l = Nodes[n.Left];
						const AONode & r = Nodes[n.Left + 1];
						float dl = 0.0f, dr = 0.0f;
						for (int a = 0; a < 3; a++) {
							dl += (l.Min[a] + l.Max[a]) * d[a];
							dr += (r.Min[a] + r.Max[a]) * d[a];
						}
						if (dl < dr) { stack[sp++] = n.Left + 1; stack[sp++] = n.Left; }
						else { stack[sp++] = n.Left; stack[sp++] = n.Left + 1; }
					}
					continue;
				}
				for (int i = n.Left; i < n.Left + n.Count; i++) {
					const AOTri & t = Tris[i];
					if (t.Mesh != self && !cross[t.Mesh]) continue;
					Vector3 p;
					Vector3::Cross_Product(d, t.E2, &p);
					const float det = Vector3::Dot_Product(t.E1, p);
					if (fabsf(det) < 1.0e-12f) continue;
					const float idet = 1.0f / det;
					const Vector3 s = o - t.A;
					const float u = Vector3::Dot_Product(s, p) * idet;
					if (u < 0.0f || u > 1.0f) continue;
					Vector3 q;
					Vector3::Cross_Product(s, t.E1, &q);
					const float v = Vector3::Dot_Product(d, q) * idet;
					if (v < 0.0f || u + v > 1.0f) continue;
					const float tt = Vector3::Dot_Product(t.E2, q) * idet;
					if (tt > 1.0e-4f && tt < best) best = tt;
				}
			}
			return best;
		}
	};

	const int AO_DIRS = 16;

	// cosine-weighted directions around +z, a fixed pattern (two rings + a jittered spiral, no random numbers)
	inline const Vector3 * ao_dirs()
	{
		static Vector3 dirs[AO_DIRS];
		static bool init = false;
		if (!init) {
			for (int i = 0; i < AO_DIRS; i++) {
				// radical inverse base 2 of i for the radius, golden angle for the turn
				unsigned b = (unsigned)i;
				float ri = 0.0f, f = 0.5f;
				while (b) { if (b & 1u) ri += f; b >>= 1; f *= 0.5f; }
				const float u = (ri * (float)AO_DIRS + 0.5f) / (float)AO_DIRS;
				const float r = sqrtf(u);
				const float phi = 2.39996323f * (float)i;
				dirs[i].Set(r * cosf(phi), r * sinf(phi), sqrtf(1.0f - u < 0.0f ? 0.0f : 1.0f - u));
			}
			init = true;
		}
		return dirs;
	}


	// Occlusion (0 = open .. 1 = closed) of the hemisphere around n at o: rays first, first + step, ... of the fixed
	// pattern. ground: the plane z = 0 also occludes (weight groundWeight) when o is on or above it.
	inline float Occlusion(const AOBvh & bvh, const Vector3 & o, const Vector3 & n, float maxDist, int self, const unsigned char * cross,
		bool ground, float groundWeight, int first, int step, float * weightOut)
	{
		Vector3 tx;
		if (fabsf(n.Z) < 0.9f) Vector3::Cross_Product(Vector3(0.0f, 0.0f, 1.0f), n, &tx);
		else Vector3::Cross_Product(Vector3(1.0f, 0.0f, 0.0f), n, &tx);
		tx.Normalize();
		Vector3 ty;
		Vector3::Cross_Product(n, tx, &ty);
		const Vector3 * dirs = ao_dirs();
		const float eps = 0.004f * maxDist;
		float occ = 0.0f;
		float w = 0.0f;
		for (int k = first; k < AO_DIRS; k += step) {
			const Vector3 d = tx * dirs[k].X + ty * dirs[k].Y + n * dirs[k].Z;
			float hit = bvh.Trace(o, d, maxDist, self, cross);
			float wgt = 1.0f;
			if (ground && d.Z < -1.0e-4f && o.Z >= -eps) {
				const float tg = ((o.Z > eps) ? o.Z : eps) / -d.Z;
				if (tg < hit) { hit = tg; wgt = groundWeight; }
			}
			const float open = hit / maxDist;
			occ += wgt * (1.0f - open) * (1.0f - open);
			w += 1.0f;
		}
		*weightOut = w;
		return occ;
	}

	// a point of a triangle (corner, edge point), moved a little inside and off the surface, so creases and neighbours do
	// not swallow the rays
	inline Vector3 Origin(const Vector3 & p, const Vector3 & centroid, const Vector3 & fn, float maxDist)
	{
		Vector3 in = centroid - p;
		const float il = in.Length();
		float inset = 0.15f * il;
		if (inset > 0.06f * maxDist) inset = 0.06f * maxDist;
		Vector3 o = p + fn * (0.004f * maxDist);
		if (il > 1.0e-6f) o += in * (inset / il);
		return o;
	}

	// Results are kept per user (Set_Modern_AO_Cache: a file in the user-data folder, never shipped), keyed by a hash of
	// everything they were computed from, so a model is traced once per machine and not on every load.
	struct Hash
	{
		unsigned long long A = 1469598103934665603ULL;
		unsigned long long B = 0x9E3779B97F4A7C15ULL;
		void Add(const void * data, size_t bytes)
		{
			const unsigned char * p = (const unsigned char *)data;
			for (size_t i = 0; i < bytes; i++) {
				A = (A ^ p[i]) * 1099511628211ULL;
				B = (B + p[i] + 1ULL) * 0xD6E8FEB86659FD93ULL;
				B ^= B >> 32;
			}
		}
		void Add_Int(int v) { Add(&v, sizeof(v)); }
	};
	bool Cache_Find(const Hash & key, std::vector<unsigned char> & out);
	void Cache_Store(const Hash & key, const unsigned char * data, size_t bytes);
	const int CACHE_VERSION = 1;	// raise when the tracing or the refinement rule changes

	inline float Max_Distance(float radius)
	{
		float maxDist = 0.45f * radius;
		if (maxDist < 3.0f) maxDist = 3.0f;
		if (maxDist > 36.0f) maxDist = 36.0f;
		return maxDist;
	}
}
