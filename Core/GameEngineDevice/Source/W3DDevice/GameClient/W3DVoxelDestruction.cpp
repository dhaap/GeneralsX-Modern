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

// FILE: W3DVoxelDestruction.cpp //////////////////////////////////////////////
// GeneralsX @feature dhaap 27/12/2026 ModernVoxelDestruction, see W3DVoxelDestruction.h.

#include "W3DDevice/GameClient/W3DVoxelDestruction.h"
#include <bit>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <algorithm>
#include <chrono>
#include <memory>
#include <unordered_map>
#include "Common/GlobalData.h"
#include "Common/GraphicsMaster.h"
#include "Common/GameUtility.h"
#include "Common/Player.h"
#include "Common/ThingTemplate.h"
#include "GameClient/Drawable.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Object.h"
#include "GameLogic/Module/BodyModule.h"
#include "WWMath/matrix3d.h"
#include "WWMath/matrix4.h"
#include "WWMath/sphere.h"
#include "WW3D2/camera.h"
#include "WW3D2/rendobj.h"
#include "WW3D2/mesh.h"
#include "WW3D2/meshmdl.h"
#include "WW3D2/dx8wrapper.h"
#include "WW3D2/dx8vertexbuffer.h"
#include "WW3D2/dx8indexbuffer.h"
#include "WW3D2/dx8fvf.h"
#include "WW3D2/shader.h"
#include "WW3D2/shaderprogram.h"
#include "WW3D2/texture.h"
#include "WW3D2/ww3d.h"
#include "WW3D2/sunshadowmap.h"
#include "GameLogic/TerrainLogic.h"
#include "W3DDevice/GameClient/W3DShaderBytecode.h"
#include "W3DDevice/GameClient/Module/W3DModelDraw.h"

int MeshLit_Two_Pass_Kind(MeshModelClass *model);	// dx8renderer.cpp

namespace
{
	// what a cell is on the current model (low bits) and whether it was held up before anything was carved
	enum : UnsignedByte { C_EXT = 0, C_SHELL = 1, C_ROOM = 2, C_SLAB = 3, C_PART = 4, C_FLOOR = 5, C_MASK = 0x0f, C_SUPPORTED = 0x80 };	// C_FLOOR: the ground under the rooms, never carved
	inline Bool isMat(UnsignedByte c) { c &= C_MASK; return c == C_SHELL || c == C_SLAB || c == C_PART; }

	const Real MIN_CELL = 1.6f;			///< world units; a storey is about 11
	const Real STOREY = 11.0f;
	const Real PARTITION = 16.0f;
	const Int REGION = 8;				///< cells around the carved volume that get inside geometry
	const Int QUADS_PER_BATCH = 10900;	///< 16-bit index buffers
	const Int MAX_BATCHES = 3;
	const Int MAX_TRIS = 60000;
	const UnsignedByte SOLID = 128;		///< carve density from which a cell is gone
	const Real WALL = 1.2f;				///< world units: how thick a broken wall shows
	const Int MAX_DEBRIS = 420;
	const Real GRAVITY = -67.5f;		///< world units / s^2 (as the particle chunks of W3DBuildingDamage)

	struct Grid
	{
		Int nx, ny, nz, groundZ;
		Real cell;
		Vector3 origin;	///< building-local position of the corner of cell 0, 0, 0
		Int count() const { return nx * ny * nz; }
		Int at(Int x, Int y, Int z) const { return (z * ny + y) * nx + x; }
		Bool inside(Int x, Int y, Int z) const { return x >= 0 && y >= 0 && z >= 0 && x < nx && y < ny && z < nz; }
		Vector3 centre(Int x, Int y, Int z) const { return origin + Vector3((x + 0.5f) * cell, (y + 0.5f) * cell, (z + 0.5f) * cell); }
	};
	/// what the model's skin is like where it runs through a shell cell: its plane (the inside geometry never pokes out of the
	/// wall) and where it is on the building's main texture (broken faces and debris take the wall's colour from there)
	struct Skin { Vector3 n; Real d; UnsignedByte u, v; Bool plane, uv; };
	struct Model
	{
		std::vector<UnsignedByte> cls, cost;	///< cost: how far a cell hangs out from what carries it (supportCost), before anything was carved
		std::unordered_map<Int, Skin> skin;
		TextureClass *tex = nullptr;	///< the texture most of the model's surface uses
		UnsignedByte meanU = 128, meanV = 128;
		Int material = 0, rooms = 0, floors = 0, lowCells = 0;	///< lowCells: sealed cells without headroom, made open air again
		~Model() { REF_PTR_RELEASE(tex); }
	};
	/// a triangle of the model in building space
	struct Tri { Vector3 p[3]; Vector2 uv[3]; TextureClass *tex; };
	struct Batch { DX8VertexBufferClass *vb; Int quads; };
	struct Building
	{
		Grid g;
		UnsignedInt modelKey;
		std::shared_ptr<Model> model;
		std::vector<UnsignedByte> carve, soot, seq;
		IDirect3DTexture8 *tex;
		Int tilesX, tilesY;
		float params[20];
		std::vector<Batch> batches;
		Int quads, hits, removed;
		Bool texDirty, meshDirty, ruin, seen, fresh;
		Real repairBase;
		Int seqAtBase;
		UnsignedInt lastHit, lastBuild;
		Matrix3D tm;
		Vector3 sunBaked;
	};
	std::unordered_map<ObjectID, Building> s_buildings;	///< node-based: params keep their address while the render objects point at them
	std::unordered_map<UnsignedInt, std::shared_ptr<Model> > s_models;
	std::vector<Building *> s_draw;
	std::vector<IDirect3DTexture8 *> s_oldTextures;	///< released a few frames after their building went (a render object may still hold one)
	Int s_oldTexturesAge = 0;
	DX8IndexBufferClass *s_ib = nullptr;
	ShaderProgramClass *s_programs[4] = {};	// [gbuf * 2 + hdr]
	W3DVoxelDestruction::Stats s_stats = {};
	Int s_log = -1;
	UnsignedInt s_frame = 0;

	inline UnsignedInt hash3(Int x, Int y, Int z, UnsignedInt s)
	{
		UnsignedInt h = (UnsignedInt)x * 374761393u + (UnsignedInt)y * 668265263u + (UnsignedInt)z * 2147483647u + s * 2246822519u;
		h = (h ^ (h >> 13)) * 1274126177u;
		return h ^ (h >> 16);
	}
	inline Real hashf(Int x, Int y, Int z, UnsignedInt s) { return (Real)(hash3(x, y, z, s) & 0xffffffu) / 16777215.0f; }
	/// smooth noise 0..1 from hashes of the lattice around p
	Real noise3(const Vector3 &p, UnsignedInt s)
	{
		const Real fx = floorf(p.X), fy = floorf(p.Y), fz = floorf(p.Z);
		const Int x = (Int)fx, y = (Int)fy, z = (Int)fz;
		Real tx = p.X - fx, ty = p.Y - fy, tz = p.Z - fz;
		tx = tx * tx * (3.0f - 2.0f * tx); ty = ty * ty * (3.0f - 2.0f * ty); tz = tz * tz * (3.0f - 2.0f * tz);
		auto l = [](Real a, Real b, Real t) { return a + (b - a) * t; };
		const Real a = l(l(hashf(x, y, z, s), hashf(x + 1, y, z, s), tx), l(hashf(x, y + 1, z, s), hashf(x + 1, y + 1, z, s), tx), ty);
		const Real b = l(l(hashf(x, y, z + 1, s), hashf(x + 1, y, z + 1, s), tx), l(hashf(x, y + 1, z + 1, s), hashf(x + 1, y + 1, z + 1, s), tx), ty);
		return l(a, b, tz);
	}

	Int logLevel()
	{
		if (s_log < 0)
		{
			const char *e = getenv("GX_VOXEL_LOG");
			s_log = e ? atoi(e) : 0;
		}
		return s_log;
	}

	double msSince(const std::chrono::steady_clock::time_point &t0)
	{
		return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
	}

	enum { MAX_RENDER_OBJECTS = 8 };
	Int renderObjects(Drawable *d, RenderObjClass *out[MAX_RENDER_OBJECTS])
	{
		Int n = 0;
		for (DrawModule **dm = d->getDrawModules(); dm && *dm && n < MAX_RENDER_OBJECTS; ++dm)
			if (W3DModelDraw *md = dynamic_cast<W3DModelDraw *>(*dm))
				if (RenderObjClass *ro = md->getRenderObject())
					out[n++] = ro;
		return n;
	}

	/// which models the structure shows now (as W3DBuildingDamage: their names, the objects come and go)
	UnsignedInt modelKeyOf(RenderObjClass *const *ros, Int n)
	{
		UnsignedInt h = 2166136261u;
		for (Int i = 0; i < n; ++i)
		{
			for (const char *c = ros[i]->Get_Name(); c && *c; ++c)
				h = (h ^ (UnsignedInt)(unsigned char)*c) * 16777619u;
			h = (h ^ 0x2fu) * 16777619u;
		}
		return h | 1u;
	}

	Bool hiddenByFog(const Object *obj)
	{
		const Player *player = rts::getObservedOrLocalPlayer();
		if (player == nullptr)
			return false;
		const ObjectShroudStatus st = obj->getShroudedStatus(player->getPlayerIndex());
		return st == OBJECTSHROUD_FOGGED || st == OBJECTSHROUD_SHROUDED;
	}

	/// the triangles of every solid mesh the object shows, in building space
	void collect(RenderObjClass *ro, const Matrix3D &inv, std::vector<Tri> &tris, Int depth)
	{
		if (ro == nullptr || depth > 4 || ro->Is_Hidden() || ro->Is_Animation_Hidden())
			return;
		if (ro->Class_ID() == RenderObjClass::CLASSID_MESH)
		{
			MeshModelClass *model = ((MeshClass *)ro)->Peek_Model();
			// skins are posed on the GPU; sorted meshes are glass, light cones and decals
			if (model == nullptr || model->Get_Flag(MeshGeometryClass::SKIN) || model->Get_Flag(MeshGeometryClass::SORT))
				return;
			Matrix3D tm;
			Matrix3D::Multiply(inv, ro->Get_Transform(), &tm);
			const Vector3 *v = model->Get_Vertex_Array();
			const TriIndex *p = model->Get_Polygon_Array();
			const Int n = model->Get_Polygon_Count(), nv = model->Get_Vertex_Count();
			// walls with reflecting windows are two passes: the reflection first, the wall's own texture over it
			const Int pass = MeshLit_Two_Pass_Kind(model) == 2 ? 1 : 0;
			const Vector2 *uv = model->Get_UV_Array(pass, 0);
			const Bool perPoly = model->Has_Texture_Array(pass, 0);
			TextureClass *single = perPoly ? nullptr : model->Peek_Single_Texture(pass, 0);
			for (Int i = 0; i < n && (Int)tris.size() < MAX_TRIS; ++i)
			{
				Tri t;
				t.tex = uv == nullptr ? nullptr : (perPoly ? model->Peek_Texture(i, pass, 0) : single);
				for (Int k = 0; k < 3; ++k)
				{
					const Int idx = p[i][k];
					t.p[k].Set(0.0f, 0.0f, 0.0f);
					t.uv[k].Set(0.0f, 0.0f);
					if (idx < nv)
					{
						Matrix3D::Transform_Vector(tm, v[idx], &t.p[k]);
						if (uv != nullptr)
							t.uv[k] = uv[idx];
					}
				}
				tris.push_back(t);
			}
			if (logLevel() > 1)
			{
				Vector3 lo(1.0e9f, 1.0e9f, 1.0e9f), hi(-1.0e9f, -1.0e9f, -1.0e9f);
				for (Int i = 0; i < nv; ++i)
				{
					Vector3 o;
					Matrix3D::Transform_Vector(tm, v[i], &o);
					lo.X = std::min(lo.X, o.X); lo.Y = std::min(lo.Y, o.Y); lo.Z = std::min(lo.Z, o.Z);
					hi.X = std::max(hi.X, o.X); hi.Y = std::max(hi.Y, o.Y); hi.Z = std::max(hi.Z, o.Z);
				}
				fprintf(stderr, "[VOXEL]  mesh %s: %d triangles, (%.0f %.0f %.0f) .. (%.0f %.0f %.0f)\n", ro->Get_Name(), n, lo.X, lo.Y, lo.Z, hi.X, hi.Y, hi.Z);
			}
			return;
		}
		const Int subs = ro->Get_Num_Sub_Objects();
		for (Int k = 0; k < subs; ++k)
			if (RenderObjClass *sub = ro->Get_Sub_Object(k))
			{
				collect(sub, inv, tris, depth + 1);
				sub->Release_Ref();
			}
	}

	void collectAll(Drawable *d, std::vector<Tri> &tris)
	{
		Matrix3D inv;
		d->getTransformMatrix()->Get_Orthogonal_Inverse(inv);
		RenderObjClass *ros[MAX_RENDER_OBJECTS];
		const Int n = renderObjects(d, ros);
		for (Int i = 0; i < n; ++i)
			collect(ros[i], inv, tris, 0);
	}

	/// the texture that covers most of the model
	TextureClass *mainTexture(const std::vector<Tri> &tris)
	{
		std::unordered_map<TextureClass *, Real> area;
		for (const Tri &t : tris)
			if (t.tex != nullptr)
			{
				Vector3 c;
				Vector3::Cross_Product(t.p[1] - t.p[0], t.p[2] - t.p[0], &c);
				area[t.tex] += c.Length();
			}
		TextureClass *best = nullptr;
		Real most = 0.0f;
		for (const auto &a : area)
			if (a.second > most) { most = a.second; best = a.first; }
		return best;
	}

	Bool makeGrid(const std::vector<Tri> &tris, Grid &g)
	{
		if (tris.size() < 4)
			return false;
		Vector3 lo(1.0e9f, 1.0e9f, 1.0e9f), hi(-1.0e9f, -1.0e9f, -1.0e9f);
		for (const Tri &t : tris)
			for (const Vector3 &p : t.p)
		{
			lo.X = std::min(lo.X, p.X); lo.Y = std::min(lo.Y, p.Y); lo.Z = std::min(lo.Z, p.Z);
			hi.X = std::max(hi.X, p.X); hi.Y = std::max(hi.Y, p.Y); hi.Z = std::max(hi.Z, p.Z);
		}
		lo.Z = std::min(0.0f, std::max(lo.Z, -3.0f));	// foundations under the ground do not matter; the ground itself always has a layer of cells under it (the floor of the rooms)
		const Vector3 ext = hi - lo;
		if (ext.X < 6.0f || ext.Y < 6.0f || ext.Z < 5.0f || ext.X > 900.0f || ext.Y > 900.0f)
			return false;
		g.cell = std::max(std::max(MIN_CELL, ext.Z / (Real)(W3DVoxelDestruction::MAX_Z - 3)),
			std::max(ext.X / (Real)(W3DVoxelDestruction::MAX_X - 4), ext.Y / (Real)(W3DVoxelDestruction::MAX_Y - 4)));
		g.nx = std::min((Int)W3DVoxelDestruction::MAX_X, (Int)ceilf(ext.X / g.cell) + 4);
		g.ny = std::min((Int)W3DVoxelDestruction::MAX_Y, (Int)ceilf(ext.Y / g.cell) + 4);
		g.nz = std::min((Int)W3DVoxelDestruction::MAX_Z, (Int)ceilf(ext.Z / g.cell) + 3);
		g.origin.Set(lo.X - 2.0f * g.cell, lo.Y - 2.0f * g.cell, lo.Z - g.cell);
		g.groundZ = std::min(g.nz - 1, std::max(0, (Int)floorf(-g.origin.Z / g.cell)));
		return true;
	}

	/// How far every solid cell hangs out from what carries it. Load goes straight down for free, leans over like a corbel
	/// or an arch (one cell out per cell up) for 1, and sideways or hanging for 2 a cell. 0 = stands on the ground,
	/// 255 = not connected to the ground at all. A wall over a narrow hole keeps a low cost (it arches over); the storeys over
	/// a carved-out corner or a wide breach get a high one and come down (dropUnsupported).
	void supportCost(const Grid &g, const std::vector<UnsignedByte> &solid, std::vector<UnsignedByte> &cost)
	{
		cost.assign(g.count(), 255);
		std::vector<Int> ring[3];	// cells at cost c, c + 1, c + 2
		for (Int z = 0; z <= std::min(g.nz - 1, g.groundZ + 1); ++z)
			for (Int y = 0; y < g.ny; ++y)
				for (Int x = 0; x < g.nx; ++x)
				{
					const Int i = g.at(x, y, z);
					if (solid[i]) { cost[i] = 0; ring[0].push_back(i); }
				}
		const Int layer = g.nx * g.ny;
		for (Int c = 0; c < 250; ++c)
		{
			std::vector<Int> &cur = ring[c % 3];
			if (cur.empty() && ring[(c + 1) % 3].empty() && ring[(c + 2) % 3].empty())
				break;
			for (size_t k = 0; k < cur.size(); ++k)	// grows while cells straight above join at the same cost
			{
				const Int i = cur[k];
				if (cost[i] != c)
					continue;
				const Int x = i % g.nx, y = (i / g.nx) % g.ny, z = i / layer;
				for (Int dz = -1; dz <= 1; ++dz)
					for (Int dy = -1; dy <= 1; ++dy)
						for (Int dx = -1; dx <= 1; ++dx)
						{
							if (!g.inside(x + dx, y + dy, z + dz))
								continue;
							const Int j = g.at(x + dx, y + dy, z + dz);
							if (!solid[j])
								continue;
							const Int step = dz == 1 ? ((dx == 0 && dy == 0) ? 0 : 1) : 2;
							const Int nc = c + step;
							if (nc < cost[j] && nc < 250)
							{
								cost[j] = (UnsignedByte)nc;
								(step == 0 ? cur : ring[nc % 3]).push_back(j);
							}
						}
			}
			cur.clear();
		}
	}

	/// the model as cells: the wall shell from its triangles, then what is inside it. The old models are empty shells, so the
	/// inside is guessed like a real building: a slab every storey and partitions on a grid, with doorways.
	void voxelise(const std::vector<Tri> &tris, const Grid &g, Model &m)
	{
		m.cls.assign(g.count(), C_EXT);
		struct Acc { Vector3 n, p; Real u, v; Int samples, uvs, cell; };
		std::vector<Acc> acc;
		std::vector<Int> accOf(g.count(), -1);
		const Real inv = 1.0f / g.cell, step = 0.45f * g.cell;
		Real su = 0.0f, sv = 0.0f, sw = 0.0f;
		for (const Tri &t : tris)
		{
			const Vector3 &a = t.p[0], e1 = t.p[1] - a, e2 = t.p[2] - a;
			Vector3 tn;
			Vector3::Cross_Product(e1, e2, &tn);
			const Real area = tn.Length();
			if (area > 1.0e-6f)
				tn *= 1.0f / area;
			const Bool main = t.tex != nullptr && t.tex == m.tex;
			if (main)
			{
				// the mean place on the texture, for what has no skin of its own (partitions, slabs). Texture coordinates wrap.
				const Vector2 c = (t.uv[0] + t.uv[1] + t.uv[2]) * (1.0f / 3.0f);
				su += (c.X - floorf(c.X)) * area; sv += (c.Y - floorf(c.Y)) * area; sw += area;
			}
			const Int n = std::min(400, std::max(1, (Int)ceilf(std::max(e1.Length(), e2.Length()) / step)));
			Int last = -1;
			Acc *la = nullptr;
			for (Int i = 0; i <= n; ++i)
				for (Int j = 0; j <= n - i; ++j)
				{
					const Real fi = (Real)i / (Real)n, fj = (Real)j / (Real)n;
					const Vector3 q = a + e1 * fi + e2 * fj, p = q - g.origin;
					const Int x = (Int)floorf(p.X * inv), y = (Int)floorf(p.Y * inv), z = (Int)floorf(p.Z * inv);
					if (!g.inside(x, y, z))
						continue;
					const Int c = g.at(x, y, z);
					if (c != last)
					{
						m.cls[c] = C_SHELL;
						if (accOf[c] < 0)
						{
							Acc k;
							k.n.Set(0.0f, 0.0f, 0.0f); k.p.Set(0.0f, 0.0f, 0.0f); k.u = k.v = 0.0f;
							k.samples = k.uvs = 0;
							k.cell = c;
							accOf[c] = (Int)acc.size();
							acc.push_back(k);
						}
						la = &acc[accOf[c]];
						last = c;
					}
					la->n += tn; la->p += q; ++la->samples;
					if (main && la->uvs == 0)
					{
						const Vector2 w = t.uv[0] + (t.uv[1] - t.uv[0]) * fi + (t.uv[2] - t.uv[0]) * fj;
						la->u = w.X - floorf(w.X); la->v = w.Y - floorf(w.Y); la->uvs = 1;
					}
				}
		}
		if (sw > 0.0f)
		{
			m.meanU = (UnsignedByte)std::min(255.0f, su / sw * 255.0f);
			m.meanV = (UnsignedByte)std::min(255.0f, sv / sw * 255.0f);
		}
		m.skin.clear();
		m.skin.reserve(acc.size());
		for (const Acc &k : acc)
		{
			Skin sk;
			const Real len = k.n.Length();
			// two sides of a thin part, or a corner: no single plane
			sk.plane = k.samples > 0 && len > 0.75f * (Real)k.samples;
			sk.n = sk.plane ? k.n * (1.0f / len) : Vector3(0.0f, 0.0f, 1.0f);
			sk.d = sk.plane ? Vector3::Dot_Product(sk.n, k.p * (1.0f / (Real)k.samples)) : 0.0f;
			sk.uv = k.uvs > 0;
			sk.u = sk.uv ? (UnsignedByte)(k.u * 255.0f) : m.meanU;
			sk.v = sk.uv ? (UnsignedByte)(k.v * 255.0f) : m.meanV;
			m.skin[k.cell] = sk;
		}
		// inside = under the shell and not reachable from outside. The flood runs around a shell thickened by one cell, so gaps
		// in the model up to two cells wide (windows, seams between meshes) do not let it in, then steps back by that cell.
		// An open porch or the space under an awning stays outside.
		std::vector<Int> topZ(g.nx * g.ny, -1);
		std::vector<UnsignedByte> thick(g.count(), 0), outside(g.count(), 0);
		for (Int z = 0; z < g.nz; ++z)
			for (Int y = 0; y < g.ny; ++y)
				for (Int x = 0; x < g.nx; ++x)
					if (m.cls[g.at(x, y, z)] == C_SHELL)
					{
						topZ[y * g.nx + x] = z;
						for (Int dz = -1; dz <= 1; ++dz)
							for (Int dy = -1; dy <= 1; ++dy)
								for (Int dx = -1; dx <= 1; ++dx)
									if (g.inside(x + dx, y + dy, z + dz))
										thick[g.at(x + dx, y + dy, z + dz)] = 1;
					}
		static const Int DIR6[6][3] = { { 1, 0, 0 }, { -1, 0, 0 }, { 0, 1, 0 }, { 0, -1, 0 }, { 0, 0, 1 }, { 0, 0, -1 } };
		{
			// the ground is closed: the flood stays above it (the old models have no floor, it would come up into every room)
			std::vector<Int> stack;
			for (Int z = g.groundZ; z < g.nz; ++z)
				for (Int y = 0; y < g.ny; ++y)
					for (Int x = 0; x < g.nx; ++x)
						if ((x == 0 || y == 0 || x == g.nx - 1 || y == g.ny - 1 || z == g.nz - 1) && !thick[g.at(x, y, z)])
						{
							outside[g.at(x, y, z)] = 1;
							stack.push_back(g.at(x, y, z));
						}
			while (!stack.empty())
			{
				const Int i = stack.back();
				stack.pop_back();
				const Int x = i % g.nx, y = (i / g.nx) % g.ny, z = i / (g.nx * g.ny);
				for (const Int *d : DIR6)
				{
					if (!g.inside(x + d[0], y + d[1], z + d[2]) || z + d[2] < g.groundZ)
						continue;
					const Int j = g.at(x + d[0], y + d[1], z + d[2]);
					if (!thick[j] && !outside[j]) { outside[j] = 1; stack.push_back(j); }
				}
			}
			// step back: the thickened band on the outer side of the walls is outside too
			std::vector<Int> band;
			for (Int z = 0; z < g.nz; ++z)
				for (Int y = 0; y < g.ny; ++y)
					for (Int x = 0; x < g.nx; ++x)
					{
						const Int i = g.at(x, y, z);
						if (outside[i] || m.cls[i] == C_SHELL)
							continue;
						Bool edge = x == 0 || y == 0 || x == g.nx - 1 || y == g.ny - 1 || z == g.nz - 1;
						for (Int dz = -1; dz <= 1 && !edge; ++dz)
							for (Int dy = -1; dy <= 1 && !edge; ++dy)
								for (Int dx = -1; dx <= 1 && !edge; ++dx)
									edge = g.inside(x + dx, y + dy, z + dz) && outside[g.at(x + dx, y + dy, z + dz)];
						if (edge)
							band.push_back(i);
					}
			for (Int i : band)
				outside[i] = 1;
		}
		const Vector3 mid = g.origin + Vector3(g.nx * 0.5f * g.cell, g.ny * 0.5f * g.cell, 0.0f);
		m.material = 0;
		for (Int z = g.groundZ; z < g.nz; ++z)
			for (Int y = 0; y < g.ny; ++y)
				for (Int x = 0; x < g.nx; ++x)
				{
					const Int i = g.at(x, y, z);
					if (m.cls[i] == C_SHELL || z >= topZ[y * g.nx + x] || outside[i])
						continue;
					const Vector3 c = g.centre(x, y, z);
					const Real k = floorf(c.Z / STOREY), h = c.Z - std::max(0.0f, k) * STOREY;
					UnsignedByte cls = C_ROOM;
					// (no slab right under the roof: a crater in the roof showed it as a flat pale disc, USA Command Center)
					if (k >= 1.0f && h < g.cell && topZ[y * g.nx + x] - z > 3)
						cls = C_SLAB;
					else
					{
						const Real px = c.X - mid.X + PARTITION * 0.5f, py = c.Y - mid.Y + PARTITION * 0.5f;
						const Real fx = px - floorf(px / PARTITION) * PARTITION, fy = py - floorf(py / PARTITION) * PARTITION;
						const Bool door = h < 7.0f;
						if (fx < g.cell && !(door && fy > PARTITION * 0.35f && fy < PARTITION * 0.35f + 3.4f))
							cls = C_PART;
						else if (fy < g.cell && !(door && fx > PARTITION * 0.55f && fx < PARTITION * 0.55f + 3.4f))
							cls = C_PART;
					}
					m.cls[i] = cls;
					// the ground floor: the terrain under a building is lit like open ground, so the rooms get a floor of their own
					if (z == g.groundZ && z > 0 && m.cls[g.at(x, y, z - 1)] == C_EXT)
						m.cls[g.at(x, y, z - 1)] = C_FLOOR;
				}
		// GeneralsX @bugfix dhaap 28/12/2026 A room needs headroom. The gap under a ground apron, a mound, a camouflage net's
		// skirt or a low deck is sealed too (the ground is closed), but it is no room: its floor showed as a dark plate over
		// the whole footprint of low, open structures (Stinger Site), with partitions standing on it. Any run of inside cells
		// in a column that is lower than a doorway is open air again, and so is the floor under it.
		{
			const Int need = std::max(2, (Int)ceilf(6.0f / g.cell));
			for (Int y = 0; y < g.ny; ++y)
				for (Int x = 0; x < g.nx; ++x)
					for (Int z = g.groundZ; z < g.nz;)
					{
						const UnsignedByte c = m.cls[g.at(x, y, z)];
						if (c != C_ROOM && c != C_SLAB && c != C_PART)
						{
							++z;
							continue;
						}
						Int top = z;
						while (top < g.nz && (m.cls[g.at(x, y, top)] == C_ROOM || m.cls[g.at(x, y, top)] == C_SLAB || m.cls[g.at(x, y, top)] == C_PART))
							++top;
						if (top - z < need)
						{
							for (Int k = z; k < top; ++k)
								m.cls[g.at(x, y, k)] = C_EXT;
							m.lowCells += top - z;
							if (z > 0 && m.cls[g.at(x, y, z - 1)] == C_FLOOR)
								m.cls[g.at(x, y, z - 1)] = C_EXT;
						}
						z = top;
					}
		}
		std::vector<UnsignedByte> solid(g.count());
		m.rooms = 0;
		for (Int i = 0; i < g.count(); ++i)
		{
			solid[i] = isMat(m.cls[i]) ? 1 : 0;
			m.material += solid[i];
			m.rooms += (m.cls[i] & C_MASK) == C_ROOM ? 1 : 0;
			m.floors += (m.cls[i] & C_MASK) == C_FLOOR ? 1 : 0;
		}
		if (logLevel() > 2)	// the layers at and above the ground as text: # shell, . room, = slab, | partition, _ floor
			for (Int z = std::max(0, g.groundZ - 1); z <= std::min(g.nz - 1, g.groundZ + 3); ++z)
			{
				fprintf(stderr, "[VOXEL] layer %d\n", z);
				for (Int y = g.ny - 1; y >= 0; --y)
				{
					char row[W3DVoxelDestruction::MAX_X + 1];
					for (Int x = 0; x < g.nx; ++x)
						row[x] = " #.=|_"[m.cls[g.at(x, y, z)] & C_MASK];
					row[g.nx] = 0;
					fprintf(stderr, "[VOXEL] %s\n", row);
				}
			}
		supportCost(g, solid, m.cost);
		for (Int i = 0; i < g.count(); ++i)
			if (m.cost[i] != 255)
				m.cls[i] |= C_SUPPORTED;
	}

	std::shared_ptr<Model> modelFor(Drawable *d, const Grid &g, UnsignedInt key)
	{
		const auto t0 = std::chrono::steady_clock::now();
		std::vector<Tri> tris;
		collectAll(d, tris);
		TextureClass *tex = mainTexture(tris);	// part of the key: the same model in another team's colours is another picture
		UnsignedInt h = key;
		const Int parts[9] = { g.nx, g.ny, g.nz, (Int)(g.cell * 1000.0f), (Int)(g.origin.X * 16.0f), (Int)(g.origin.Y * 16.0f), (Int)(g.origin.Z * 16.0f), g.groundZ,
			(Int)((size_t)tex >> 4) };
		for (Int p : parts)
			h = (h ^ (UnsignedInt)p) * 16777619u;
		const auto it = s_models.find(h);
		if (it != s_models.end())
			return it->second;
		std::shared_ptr<Model> m = std::make_shared<Model>();
		REF_PTR_SET(m->tex, tex);
		voxelise(tris, g, *m);
		s_stats.lastVoxelMs = (float)msSince(t0);
		if (s_models.size() >= 32)
			s_models.clear();	// buildings keep theirs alive
		s_models[h] = m;
		if (logLevel())
			fprintf(stderr, "[VOXEL] model %s: %d x %d x %d cells of %.2f, %d triangles, %d solid cells, %d room cells (%d too low), %d floor cells, ground layer %d, origin z %.2f, texture %s, %.1f ms\n", d->getTemplate()->getName().str(),
				g.nx, g.ny, g.nz, g.cell, (int)tris.size(), m->material, m->rooms, m->lowCells, m->floors, g.groundZ, g.origin.Z, tex ? tex->Get_Texture_Name().str() : "-", s_stats.lastVoxelMs);
		return m;
	}

	void releaseBatches(Building &b)
	{
		for (Batch &k : b.batches)
			REF_PTR_RELEASE(k.vb);
		b.batches.clear();
		b.quads = 0;
	}

	void release(Building &b)
	{
		releaseBatches(b);
		if (b.tex != nullptr)
			s_oldTextures.push_back(b.tex);
		b.tex = nullptr;
		s_oldTexturesAge = 0;
	}

	void upload(Building &b)
	{
		const Grid &g = b.g;
		if (b.tex == nullptr)
		{
			b.tilesX = std::max(1, (Int)ceilf(sqrtf((Real)g.nz * (Real)g.ny / (Real)g.nx)));
			b.tilesY = (g.nz + b.tilesX - 1) / b.tilesX;
			if (FAILED(DX8Wrapper::_Get_D3D_Device8()->CreateTexture(b.tilesX * g.nx, b.tilesY * g.ny, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &b.tex)))
			{
				b.tex = nullptr;
				return;
			}
		}
		D3DLOCKED_RECT r;
		if (FAILED(b.tex->LockRect(0, &r, nullptr, 0)))
			return;
		for (Int z = 0; z < b.tilesX * b.tilesY; ++z)
		{
			const Int tx = (z % b.tilesX) * g.nx, ty = (z / b.tilesX) * g.ny;
			for (Int y = 0; y < g.ny; ++y)
			{
				unsigned char *o = (unsigned char *)r.pBits + (ty + y) * r.Pitch + tx * 4;
				for (Int x = 0; x < g.nx; ++x, o += 4)
				{
					const Int i = z < g.nz ? g.at(x, y, z) : -1;
					o[0] = 0;
					o[1] = i >= 0 ? b.soot[i] : 0;
					o[2] = i >= 0 ? b.carve[i] : 0;
					o[3] = 255;
				}
			}
		}
		b.tex->UnlockRect(0);
		b.texDirty = false;
	}

	// ---------------------------------------------------------------------------------------------------------------------------
	// the inside geometry

	struct Mesher
	{
		Building &b;
		const Grid &g;
		const std::vector<UnsignedByte> &cls;
		std::vector<VertexFormatXYZNDUV2> v;
		std::vector<UnsignedShort> light;	///< per air cell: sun << 8 | sky, 0xffff = not known yet
		Vector3 sun;	///< building space
		Int maxQuads, extras;

		Mesher(Building &bb) : b(bb), g(bb.g), cls(bb.model->cls), maxQuads(QUADS_PER_BATCH * MAX_BATCHES), extras(0) {}

		Bool solid(Int x, Int y, Int z) const
		{
			if (!g.inside(x, y, z))
				return false;
			const Int i = g.at(x, y, z);
			return (cls[i] & C_MASK) == C_FLOOR || (isMat(cls[i]) && b.carve[i] < SOLID);
		}
		Bool brokenAt(Int x, Int y, Int z) const	///< was material, is gone
		{
			if (!g.inside(x, y, z))
				return false;
			const Int i = g.at(x, y, z);
			return isMat(cls[i]) && b.carve[i] >= SOLID;
		}
		/// does a ray from the cell run into what is left of the building? (cell units)
		Bool blocked(Int x, Int y, Int z, const Vector3 &dir) const
		{
			Vector3 p((Real)x + 0.5f, (Real)y + 0.5f, (Real)z + 0.5f);
			for (Int s = 0; s < 40; ++s)
			{
				p += dir * 0.9f;
				const Int ix = (Int)floorf(p.X), iy = (Int)floorf(p.Y), iz = (Int)floorf(p.Z);
				if (!g.inside(ix, iy, iz))
					return false;
				if ((ix != x || iy != y || iz != z) && solid(ix, iy, iz))
					return true;
			}
			return false;
		}
		UnsignedShort lightOf(Int x, Int y, Int z)
		{
			const Int i = g.at(x, y, z);
			if (light[i] != 0xffff)
				return light[i];
			static const Real SKY[9][4] = { { 0.0f, 0.0f, 1.0f, 1.0f }, { 0.7f, 0.0f, 0.7f, 0.8f }, { -0.7f, 0.0f, 0.7f, 0.8f }, { 0.0f, 0.7f, 0.7f, 0.8f },
				{ 0.0f, -0.7f, 0.7f, 0.8f }, { 1.0f, 0.0f, 0.12f, 0.45f }, { -1.0f, 0.0f, 0.12f, 0.45f }, { 0.0f, 1.0f, 0.12f, 0.45f }, { 0.0f, -1.0f, 0.12f, 0.45f } };
			Real open = 0.0f, total = 0.0f;
			for (const Real *d : SKY)
			{
				total += d[3];
				if (!blocked(x, y, z, Vector3(d[0], d[1], d[2])))
					open += d[3];
			}
			Vector3 side(-sun.Y, sun.X, 0.0f);
			if (side.Length() < 0.01f) side.Set(1.0f, 0.0f, 0.0f);
			side.Normalize();
			Int lit = 0;
			for (Int k = -1; k <= 1; ++k)
			{
				Vector3 d = sun + side * (0.1f * (Real)k) + Vector3(0.0f, 0.0f, 0.05f * (Real)(k * k));
				d.Normalize();
				lit += blocked(x, y, z, d) ? 0 : 1;
			}
			const UnsignedShort out = (UnsignedShort)(((lit * 85) << 8) | (Int)(255.0f * open / total));
			light[i] = out;
			return out;
		}
		/// light at a face's corner: the mean of the open cells that meet there on the face's free side
		void cornerLight(Int ax, Int layer, Int cu, Int cv, Real &sunOut, Real &skyOut)
		{
			Int n = 0, s = 0, k = 0;
			for (Int du = -1; du <= 0; ++du)
				for (Int dv = -1; dv <= 0; ++dv)
				{
					Int c[3];
					c[ax] = layer; c[(ax + 1) % 3] = cu + du; c[(ax + 2) % 3] = cv + dv;
					if (!g.inside(c[0], c[1], c[2]) || solid(c[0], c[1], c[2]))
						continue;
					const UnsignedShort l = lightOf(c[0], c[1], c[2]);
					s += l >> 8; k += l & 0xff; ++n;
				}
			sunOut = n ? (Real)s / (255.0f * n) : 0.0f;
			skyOut = n ? (Real)k / (255.0f * n) : 0.0f;
		}
		/// carve density at a lattice point, as the shaders see it (the mean of the cells that meet there)
		Real density(Int x, Int y, Int z) const
		{
			Int sum = 0;
			for (Int k = 0; k < 8; ++k)
			{
				const Int cx = x - (k & 1), cy = y - ((k >> 1) & 1), cz = z - ((k >> 2) & 1);
				if (g.inside(cx, cy, cz))
					sum += b.carve[g.at(cx, cy, cz)];
			}
			return (Real)sum * (1.0f / (8.0f * 255.0f));
		}
		/// A lattice point next to broken material moves onto the surface where the walls are clipped (density one half), so
		/// the broken faces meet the edge of the skin and never run along cell faces; a little roughness on top.
		Vector3 point(Int x, Int y, Int z) const
		{
			Vector3 p = g.origin + Vector3((Real)x * g.cell, (Real)y * g.cell, (Real)z * g.cell);
			Bool broken = false;
			for (Int k = 0; k < 8 && !broken; ++k)
				broken = brokenAt(x - (k & 1), y - ((k >> 1) & 1), z - ((k >> 2) & 1));
			if (broken)
			{
				const Real d = density(x, y, z);
				Vector3 gr((density(x + 1, y, z) - density(x - 1, y, z)) * 0.5f, (density(x, y + 1, z) - density(x, y - 1, z)) * 0.5f,
					(density(x, y, z + 1) - density(x, y, z - 1)) * 0.5f);
				const Real g2 = gr.Length2();
				if (g2 > 1.0e-4f)
				{
					Vector3 move = gr * ((0.5f - d) / g2);
					const Real len = move.Length();
					if (len > 0.7f)
						move *= 0.7f / len;
					p += move * g.cell;
				}
				p += Vector3(hashf(x, y, z, 11) - 0.5f, hashf(x, y, z, 12) - 0.5f, hashf(x, y, z, 13) - 0.5f) * (0.3f * g.cell);
			}
			return p;
		}
		/// vertex colour of VoxelCapPS: r = tone, g / b = where on the building's texture the colour comes from, a = sky
		/// the height of the rooms' floor at a place, in building space: a little above the terrain there
		Real floorZ(const Vector3 &local) const
		{
			if (TheTerrainLogic == nullptr)
				return 0.4f;
			Vector3 w;
			Matrix3D::Transform_Vector(b.tm, local, &w);
			return TheTerrainLogic->getGroundHeight(w.X, w.Y) + 0.45f - b.tm.Get_Translation().Z;
		}
		static unsigned colour(Real tone, UnsignedByte u, UnsignedByte v, Real a)
		{
			auto c = [](Real x) { return (unsigned)std::min(255.0f, std::max(0.0f, x * 255.0f)); };
			return (c(a) << 24) | (c(tone * 0.5f) << 16) | ((unsigned)u << 8) | (unsigned)v;
		}
		void vertex(const Vector3 &p, const Vector3 &n, unsigned col, Real sunV, Real kind)
		{
			VertexFormatXYZNDUV2 o;
			o.x = p.X; o.y = p.Y; o.z = p.Z; o.nx = n.X; o.ny = n.Y; o.nz = n.Z;
			o.diffuse = col; o.u1 = sunV; o.v1 = kind; o.u2 = o.v2 = 0.0f;
			v.push_back(o);
		}
		Bool full() const { return (Int)v.size() / 4 >= maxQuads; }
		void box(const Vector3 &c, const Vector3 &x, const Vector3 &y, const Vector3 &z, unsigned col, Real sunV, Real kind, Bool ends)
		{
			const Vector3 *ax[3] = { &x, &y, &z };
			for (Int i = 0; i < (ends ? 3 : 2); ++i)
			{
				const Vector3 &u = *ax[(i + 1) % 3], &w = *ax[(i + 2) % 3];
				Vector3 n = *ax[i];
				n.Normalize();
				for (Int s = -1; s <= 1 && !full(); s += 2)
				{
					const Vector3 m = c + *ax[i] * (Real)s, nn = n * (Real)s;
					vertex(m - u - w, nn, col, sunV, kind); vertex(m + u - w, nn, col, sunV, kind);
					vertex(m + u + w, nn, col, sunV, kind); vertex(m - u + w, nn, col, sunV, kind);
				}
			}
		}

		/// carve density at a place in building space, as the cut programs sample it (between cell centres)
		Real densityAt(const Vector3 &local) const
		{
			const Vector3 q = (local - g.origin) * (1.0f / g.cell) - Vector3(0.5f, 0.5f, 0.5f);
			const Real fx = std::min((Real)g.nx - 1.0f, std::max(0.0f, q.X)), fy = std::min((Real)g.ny - 1.0f, std::max(0.0f, q.Y)), fz = std::min((Real)g.nz - 1.0f, std::max(0.0f, q.Z));
			const Int x0 = (Int)fx, y0 = (Int)fy, z0 = (Int)fz;
			const Int x1 = std::min(g.nx - 1, x0 + 1), y1 = std::min(g.ny - 1, y0 + 1), z1 = std::min(g.nz - 1, z0 + 1);
			const Real tx = fx - (Real)x0, ty = fy - (Real)y0, tz = fz - (Real)z0;
			auto c = [&](Int x, Int y, Int z) { return (Real)b.carve[g.at(x, y, z)]; };
			const Real a = (c(x0, y0, z0) * (1.0f - tx) + c(x1, y0, z0) * tx) * (1.0f - ty) + (c(x0, y1, z0) * (1.0f - tx) + c(x1, y1, z0) * tx) * ty;
			const Real d = (c(x0, y0, z1) * (1.0f - tx) + c(x1, y0, z1) * tx) * (1.0f - ty) + (c(x0, y1, z1) * (1.0f - tx) + c(x1, y1, z1) * tx) * ty;
			return (a * (1.0f - tz) + d * tz) * (1.0f / 255.0f);
		}
		/// sun and sky at a place: the open cell there, or the nearest open one beside it
		void lightNear(const Vector3 &local, Real &sunOut, Real &skyOut)
		{
			const Vector3 q = (local - g.origin) * (1.0f / g.cell);
			const Int x = (Int)floorf(q.X), y = (Int)floorf(q.Y), z = (Int)floorf(q.Z);
			static const Int D[7][3] = { { 0, 0, 0 }, { 1, 0, 0 }, { -1, 0, 0 }, { 0, 1, 0 }, { 0, -1, 0 }, { 0, 0, 1 }, { 0, 0, -1 } };
			for (const Int *d : D)
				if (g.inside(x + d[0], y + d[1], z + d[2]) && !solid(x + d[0], y + d[1], z + d[2]))
				{
					const UnsignedShort l = lightOf(x + d[0], y + d[1], z + d[2]);
					sunOut = (Real)(l >> 8) / 255.0f; skyOut = (Real)(l & 0xff) / 255.0f;
					return;
				}
			sunOut = 0.0f; skyOut = 0.3f;
		}
		/// The broken edge of the walls and roof: where the skin is clipped (the line of density one half on the skin's plane,
		/// found per shell cell on a half-cell lattice) a band as deep as the wall is thick goes in from the skin. So a hole
		/// shows the wall's thickness exactly along its torn edge, whatever way the wall runs through the cells.
		void edges(const Int *lo, const Int *hi)
		{
			const Real ISO = 0.45f;	// a little on the standing side: the skin's ragged edge always covers the band's
			for (Int z = std::max(lo[2], g.groundZ); z <= hi[2]; ++z)
				for (Int y = lo[1]; y <= hi[1]; ++y)
					for (Int x = lo[0]; x <= hi[0]; ++x)
					{
						const Int i = g.at(x, y, z);
						if ((cls[i] & C_MASK) != C_SHELL || full())
							continue;
						// only where the carve changes around the cell
						Int least = 255, most = 0;
						for (Int dz = -1; dz <= 1; ++dz)
							for (Int dy = -1; dy <= 1; ++dy)
								for (Int dx = -1; dx <= 1; ++dx)
									if (g.inside(x + dx, y + dy, z + dz))
									{
										const Int v = b.carve[g.at(x + dx, y + dy, z + dz)];
										least = std::min(least, v); most = std::max(most, v);
									}
						if (most < 100 || least > 128)
							continue;
						const auto si = b.model->skin.find(i);
						if (si == b.model->skin.end() || !si->second.plane)
							continue;
						const Skin &sk = si->second;
						const Int a = fabsf(sk.n.X) > fabsf(sk.n.Y) ? (fabsf(sk.n.X) > fabsf(sk.n.Z) ? 0 : 2) : (fabsf(sk.n.Y) > fabsf(sk.n.Z) ? 1 : 2);
						const Int u = (a + 1) % 3, w = (a + 2) % 3;
						const Int cc[3] = { x, y, z };
						// the skin over the cell's footprint, 3 x 3 points
						Vector3 p[9];
						Real d[9];
						for (Int k = 0; k < 9; ++k)
						{
							Vector3 q;
							q[u] = g.origin[u] + ((Real)cc[u] + 0.5f * (Real)(k % 3)) * g.cell;
							q[w] = g.origin[w] + ((Real)cc[w] + 0.5f * (Real)(k / 3)) * g.cell;
							q[a] = (sk.d - sk.n[u] * q[u] - sk.n[w] * q[w]) / sk.n[a];
							p[k] = q;
							d[k] = densityAt(q) - ISO;
						}
						for (Int s = 0; s < 4; ++s)
						{
							const Int k0 = (s % 2) + (s / 2) * 3, idx[4] = { k0, k0 + 1, k0 + 4, k0 + 3 };
							// the part of the skin that lies in this cell (a steep wall runs through several cells of a column)
							const Vector3 mid = (p[idx[0]] + p[idx[2]]) * 0.5f;
							if ((Int)floorf((mid[a] - g.origin[a]) / g.cell) != cc[a])
								continue;
							Int mask = 0;
							for (Int k = 0; k < 4; ++k)
								mask |= d[idx[k]] > 0.0f ? (1 << k) : 0;
							if (mask == 0 || mask == 15)
								continue;
							// crossings on the square's four sides
							Vector3 cross[4];
							Bool has[4];
							for (Int k = 0; k < 4; ++k)
							{
								const Real d0 = d[idx[k]], d1 = d[idx[(k + 1) % 4]];
								has[k] = (d0 > 0.0f) != (d1 > 0.0f);
								if (has[k])
									cross[k] = p[idx[k]] + (p[idx[(k + 1) % 4]] - p[idx[k]]) * (d0 / (d0 - d1));
							}
							Int e[4], ne = 0;
							for (Int k = 0; k < 4; ++k)
								if (has[k])
									e[ne++] = k;
							for (Int k = 0; k + 1 < ne; k += 2)
							{
								const Vector3 &pa = cross[e[k]], &pb = cross[e[k + 1]];
								Vector3 nrm;
								Vector3::Cross_Product(sk.n, pb - pa, &nrm);
								if (nrm.Length2() < 1.0e-8f)
									continue;
								nrm.Normalize();
								const Vector3 m = (pa + pb) * 0.5f;
								if (densityAt(m + nrm * (0.3f * g.cell)) < densityAt(m - nrm * (0.3f * g.cell)))
									nrm = -nrm;	// faces the opening
								Real sunV, skyV;
								lightNear(m + nrm * (0.6f * g.cell), sunV, skyV);
								const Real tone = 0.9f + 0.2f * hashf(x, y, z, 31 + s);
								const unsigned col = colour(tone, sk.u, sk.v, skyV);
								// GeneralsX @tweak dhaap 29/12/2026 a break in two layers: the thin skin of the wall, and under it the
								// concrete, thicker (roofs most) and torn further into the opening here and there. One thin band looked
								// like cut paper. The steps come from smooth noise at the points, so neighbouring pieces meet.
								const Real roof = std::min(1.0f, std::max(0.0f, (sk.n.Z - 0.4f) * 2.5f)), thick = WALL * (1.35f + 1.0f * roof);
								const Vector3 lift = sk.n * -0.03f, skin = sk.n * -0.22f;
								const Vector3 ends[2] = { pa, pb };
								Vector3 top[2], ledge[2], foot[2];
								for (Int q = 0; q < 2; ++q)
								{
									const Real torn = noise3(ends[q] * 0.55f, 71u), deep = noise3(ends[q] * 0.35f, 73u);
									top[q] = ends[q] + skin;
									ledge[q] = top[q] + nrm * (1.5f * std::max(0.0f, torn - 0.35f)) - sk.n * (0.25f * torn);
									foot[q] = ends[q] - sk.n * (thick * (0.7f + 0.6f * deep)) + nrm * (0.9f * (deep - 0.5f));
								}
								const unsigned dark = colour(tone * 0.8f, sk.u, sk.v, skyV);
								vertex(pa + lift, nrm, col, sunV, 0.12f); vertex(pb + lift, nrm, col, sunV, 0.12f);
								vertex(top[1], nrm, col, sunV, 0.12f); vertex(top[0], nrm, col, sunV, 0.12f);
								vertex(top[0], sk.n, col, sunV, 0.25f); vertex(top[1], sk.n, col, sunV, 0.25f);
								vertex(ledge[1], sk.n, col, sunV, 0.25f); vertex(ledge[0], sk.n, col, sunV, 0.25f);
								vertex(ledge[0], nrm, dark, sunV, 0.25f); vertex(ledge[1], nrm, dark, sunV, 0.25f);
								vertex(foot[1], nrm, dark, sunV, 0.25f); vertex(foot[0], nrm, dark, sunV, 0.25f);
								// bars left standing out of the concrete, bent down by their own weight
								if (extras < 1000 && !full() && hashf(x, y, z, 141 + s) < 0.16f)
								{
									Vector3 across = pb - pa;
									across.Normalize();
									const Vector3 p0 = (ledge[0] + foot[0] + ledge[1] + foot[1]) * 0.25f - nrm * 0.2f;
									const Real len = 1.2f + 2.6f * hashf(x, y, z, 145 + s);
									const Vector3 p1 = p0 + nrm * (len * 0.6f) + across * ((hashf(x, y, z, 149 + s) - 0.5f) * 0.5f * len);
									const Vector3 p2 = p1 + nrm * (len * 0.3f) - Vector3(0.0f, 0.0f, len * (0.15f + 0.45f * hashf(x, y, z, 153 + s)));
									const unsigned rust = colour(1.0f, sk.u, sk.v, std::max(skyV, 0.3f));
									const Vector3 *pt[3] = { &p0, &p1, &p2 };
									for (Int q = 0; q < 2; ++q)
									{
										const Vector3 run = *pt[q + 1] - *pt[q];
										Vector3 side, upw;
										Vector3::Cross_Product(run, across, &side);
										if (side.Length2() < 1.0e-6f)
											break;
										side.Normalize();
										Vector3::Cross_Product(side, run, &upw);
										upw.Normalize();
										box((*pt[q] + *pt[q + 1]) * 0.5f, upw * 0.09f, side * 0.09f, run * 0.5f, rust, sunV, 1.0f, false);
									}
									extras += 2;
								}
							}
						}
					}
		}

		void build()
		{
			// the cells that can be seen through what is gone
			Int lo[3] = { g.nx, g.ny, g.nz }, hi[3] = { -1, -1, -1 };
			for (Int z = 0; z < g.nz; ++z)
				for (Int y = 0; y < g.ny; ++y)
					for (Int x = 0; x < g.nx; ++x)
						if (b.carve[g.at(x, y, z)] >= SOLID)
						{
							lo[0] = std::min(lo[0], x); lo[1] = std::min(lo[1], y); lo[2] = std::min(lo[2], z);
							hi[0] = std::max(hi[0], x); hi[1] = std::max(hi[1], y); hi[2] = std::max(hi[2], z);
						}
			if (hi[0] < 0)
				return;
			const Int n[3] = { g.nx, g.ny, g.nz };
			for (Int k = 0; k < 3; ++k)
			{
				lo[k] = std::max(0, lo[k] - REGION);
				hi[k] = std::min(n[k] - 1, hi[k] + REGION);
			}
			light.assign(g.count(), 0xffff);
			edges(lo, hi);
			static const Int DIR[6][3] = { { 1, 0, 0 }, { -1, 0, 0 }, { 0, 1, 0 }, { 0, -1, 0 }, { 0, 0, 1 }, { 0, 0, -1 } };
			for (Int z = lo[2]; z <= hi[2]; ++z)
				for (Int y = lo[1]; y <= hi[1]; ++y)
					for (Int x = lo[0]; x <= hi[0]; ++x)
					{
						if (!solid(x, y, z))
							continue;
						const UnsignedByte c = cls[g.at(x, y, z)] & C_MASK;
						const Skin *sk = nullptr;
						if (c == C_SHELL)
						{
							const auto si = b.model->skin.find(g.at(x, y, z));
							if (si != b.model->skin.end())
								sk = &si->second;
						}
						const UnsignedByte tu = sk ? sk->u : b.model->meanU, tv = sk ? sk->v : b.model->meanV;
						for (Int f = 0; f < 6 && !full(); ++f)
						{
							const Int *d = DIR[f];
							const Int qx = x + d[0], qy = y + d[1], qz = z + d[2];
							if (!g.inside(qx, qy, qz))
								continue;
							const Int q = g.at(qx, qy, qz);
							const UnsignedByte qc = cls[q] & C_MASK;
							// never towards the open air outside: the building's own wall is the surface there
							if (qc == C_EXT || qc == C_FLOOR || (isMat(qc) && b.carve[q] < SOLID) || (c == C_FLOOR && f != 4))
								continue;
							const Bool section = isMat(qc);	// the neighbour was part of the structure: this face is where it broke
// the inner side of a wall or roof is the back face of its own skin (MeshLitMatCut, VFACE): only its
// broken edge is made here
// ... and where the model has a ground plate under its rooms (often sand or paving), the rooms' floor lies on it
const Bool plate = c == C_SHELL && !section && f == 4 && z <= g.groundZ && qc == C_ROOM;
if (c == C_SHELL && !plate)
	continue;	// the wall's broken edge follows its skin, not the cells: edges()
							const Int ax = f / 2, sgn = d[ax];
							Int cc[3] = { x, y, z };
							const Int layer = cc[ax] + sgn, plane = cc[ax] + (sgn > 0 ? 1 : 0);
							const Int cu = cc[(ax + 1) % 3], cv = cc[(ax + 2) % 3];
							const Vector3 nrm((Real)d[0], (Real)d[1], (Real)d[2]);
							Real tone, kind;
							if (section) { tone = 0.62f; kind = 0.25f; }	// a slab's or partition's broken edge: grey like its faces, not the pale of a broken outer wall
							else if (c == C_FLOOR || plate) { tone = 0.8f; kind = 0.5f; }
							else if (c == C_SLAB) { tone = 1.0f; kind = 0.5f; }
							else { tone = 1.0f; kind = 0.0f; }
							tone *= 0.88f + 0.24f * hashf(x, y, z, 31);
							// corners in an order that keeps the winding the same for both directions
							static const Int UV[4][2] = { { 0, 0 }, { 1, 0 }, { 1, 1 }, { 0, 1 } };
							for (Int k = 0; k < 4; ++k)
							{
								const Int *uv = UV[sgn > 0 ? k : 3 - k];
								Int pt[3];
								pt[ax] = plane; pt[(ax + 1) % 3] = cu + uv[0]; pt[(ax + 2) % 3] = cv + uv[1];
								Real sunV, skyV;
								cornerLight(ax, layer, cu + uv[0], cv + uv[1], sunV, skyV);
								Vector3 pos = point(pt[0], pt[1], pt[2]);
								if (c == C_FLOOR || plate)
									pos.Z = floorZ(pos);	// just above the terrain the building stands on
								vertex(pos, nrm, colour(tone, tu, tv, skyV), sunV, kind);
							}
							// what a break leaves behind: rubble on the faces that look up, bars out of the broken sections
							if (extras > 1400 || full())
								continue;
							const VertexFormatXYZNDUV2 &last = v.back();
							const Real sunF = last.u1, skyF = (Real)(last.diffuse >> 24) / 255.0f;
							const Vector3 fc = g.centre(x, y, z) + nrm * (0.5f * g.cell);
							Bool nearBreak = section;
							for (Int k = 0; k < 6 && !nearBreak; ++k)
								nearBreak = brokenAt(qx + DIR[k][0], qy + DIR[k][1], qz + DIR[k][2]);
							if (f == 4 && nearBreak)
							{
								const Int pieces = 1 + (Int)(hashf(x, y, z, 41) * 3.0f);
								for (Int k = 0; k < pieces; ++k, ++extras)
								{
									const Real s = (0.12f + 0.3f * hashf(x, y, z, 50 + k) * hashf(x, y, z, 60 + k)) * g.cell;
									const Real an = hashf(x, y, z, 70 + k) * 3.14f, tilt = (hashf(x, y, z, 80 + k) - 0.5f) * 1.1f;
									const Vector3 e0(cosf(an) * cosf(tilt), sinf(an) * cosf(tilt), sinf(tilt)), e1(-sinf(an), cosf(an), 0.0f);
									Vector3 e2;
									Vector3::Cross_Product(e0, e1, &e2);
									const Vector3 at = fc + Vector3((hashf(x, y, z, 90 + k) - 0.5f) * g.cell, (hashf(x, y, z, 100 + k) - 0.5f) * g.cell, s * 0.5f);
									const Real t = 0.8f + 0.3f * hashf(x, y, z, 110 + k);
									box(at, e0 * s, e1 * (s * (0.5f + 0.5f * hashf(x, y, z, 120 + k))), e2 * (s * (0.4f + 0.4f * hashf(x, y, z, 130 + k))),
										colour(t, tu, tv, skyF), sunF, 0.75f, true);
								}
							}
							else if (section && ax != 2 && hashf(x, y, z, 42 + f) < 0.3f)
							{
								// a bar torn out of the section: straight, then bent down
								const Vector3 across = ax == 0 ? Vector3(0.0f, 1.0f, 0.0f) : Vector3(1.0f, 0.0f, 0.0f), up(0.0f, 0.0f, 1.0f);
								const Vector3 p0 = fc + across * ((hashf(x, y, z, 43) - 0.5f) * 0.7f * g.cell) + up * ((hashf(x, y, z, 44) - 0.5f) * 0.7f * g.cell) - nrm * 0.2f;
								const Real len = (0.5f + 0.9f * hashf(x, y, z, 45)) * g.cell;
								const Vector3 p1 = p0 + nrm * (len * 0.6f), p2 = p1 + nrm * (len * 0.35f) - up * (len * (0.15f + 0.5f * hashf(x, y, z, 46)));
								const unsigned rust = colour(1.0f, tu, tv, std::max(skyF, 0.3f));
								box((p0 + p1) * 0.5f, across * 0.1f, up * 0.1f, (p1 - p0) * 0.5f, rust, sunF, 1.0f, false);
								Vector3 dn = p2 - p1, side;
								Vector3::Cross_Product(dn, across, &side);
								side.Normalize();
								box((p1 + p2) * 0.5f, across * 0.1f, side * 0.1f, dn * 0.5f, rust, sunF, 1.0f, false);
								extras += 2;
							}
						}
					}
		}
	};

	void buildMesh(Building &b)
	{
		const auto t0 = std::chrono::steady_clock::now();
		releaseBatches(b);
		b.meshDirty = false;
		b.lastBuild = s_frame;
		if (b.model == nullptr || b.ruin)
			return;
		Mesher m(b);
		// the sun in building space (as the terrain's first light)
		const Coord3D &lp = TheGlobalData->m_terrainLightPos[0];
		Vector3 sunW(-lp.x, -lp.y, -lp.z), sunL;
		sunW.Normalize();
		Matrix3D inv;
		b.tm.Get_Orthogonal_Inverse(inv);
		Matrix3D::Rotate_Vector(inv, sunW, &sunL);
		m.sun = sunL;
		b.sunBaked = sunL;
		m.build();
		const Int quads = (Int)m.v.size() / 4;
		for (Int start = 0; start < quads; start += QUADS_PER_BATCH)
		{
			Batch k;
			k.quads = std::min((Int)QUADS_PER_BATCH, quads - start);
			k.vb = NEW_REF(DX8VertexBufferClass, (dynamic_fvf_type, (unsigned short)(k.quads * 4), DX8VertexBufferClass::USAGE_DEFAULT));
			{
				VertexBufferClass::WriteLockClass lock(k.vb);
				memcpy(lock.Get_Vertex_Array(), &m.v[start * 4], sizeof(VertexFormatXYZNDUV2) * k.quads * 4);
			}
			b.batches.push_back(k);
		}
		b.quads = quads;
		s_stats.lastBuildMs = (float)msSince(t0);
		if (logLevel())
			fprintf(stderr, "[VOXEL] mesh: %d quads (%d extras), %.1f ms\n", quads, m.extras, s_stats.lastBuildMs);
	}

	void setModel(Building &b, Drawable *d, UnsignedInt key)
	{
		b.modelKey = key;
		b.model = modelFor(d, b.g, key);
		b.meshDirty = true;
	}

	/// Material that nothing carries any more: cut off from the ground, or hanging out much further than it did on the whole
	/// building (supportCost). Returns FALSE and leaves the building alone when more would come down than `allowed`.
	/// Otherwise the cells are cleared (so nothing is ever left floating) and listed in `cells`. blastZ: the layer of the
	/// blast; what is higher above it bridges more (the load spreads into the storeys and the frame), so a breach takes a
	/// pointed arch out of the wall above it, not a strip up to the roof.
	Bool dropUnsupported(Building &b, UnsignedByte seqNo, Int allowed, Int blastZ, std::vector<Int> &cells)
	{
		const Grid &g = b.g;
		const std::vector<UnsignedByte> &cls = b.model->cls, &orig = b.model->cost;
		// what a wall bridges by itself: about five world units to either side
		const Int limit = 2 * std::min(4, std::max(2, (Int)(5.0f / g.cell + 0.5f)));
		std::vector<UnsignedByte> solid(g.count()), cost;
		for (Int i = 0; i < g.count(); ++i)
			solid[i] = (isMat(cls[i]) && b.carve[i] < SOLID) ? 1 : 0;
		// what falls takes away the support of what stood on it
		for (Int round = 0; round < 4; ++round)
		{
			supportCost(g, solid, cost);
			Int found = 0;
			for (Int i = 0; i < g.count(); ++i)
				if (solid[i] && (cls[i] & C_SUPPORTED) && (cost[i] == 255 || ((Int)cost[i] > limit + std::max(0, i / (g.nx * g.ny) - blastZ) / 2 && (Int)cost[i] > (Int)orig[i] + 3)))
				{
					cells.push_back(i);
					solid[i] = 0;
					++found;
				}
			if (found == 0)
				break;
			if ((Int)cells.size() > allowed)
			{
				cells.clear();
				return false;
			}
		}
		// a strand one cell wide between two holes does not stand either (it would show as a ribbon in the air): whatever
		// has broken material on two opposite sides goes with it
		for (Int round = 0; round < 3; ++round)
		{
			std::vector<Int> thin;
			for (Int i = 0; i < g.count(); ++i)
			{
				if (!solid[i])
					continue;
				const Int x = i % g.nx, y = (i / g.nx) % g.ny, z = i / (g.nx * g.ny);
				if (z <= g.groundZ || x == 0 || y == 0 || z == 0 || x == g.nx - 1 || y == g.ny - 1 || z == g.nz - 1)
					continue;
				Bool strand = false;
				for (Int k = 0; k < 13 && !strand; ++k)
				{
					const Int dx = k % 3 - 1, dy = (k / 3) % 3 - 1, dz = k / 9 - 1;	// half of the 26 directions, each with its opposite
					const Int p = g.at(x + dx, y + dy, z + dz), q = g.at(x - dx, y - dy, z - dz);
					strand = isMat(cls[p]) && !solid[p] && isMat(cls[q]) && !solid[q];
				}
				if (strand)
					thin.push_back(i);
			}
			if (thin.empty())
				break;
			for (Int i : thin)
			{
				solid[i] = 0;
				cells.push_back(i);
			}
		}
		for (Int i : cells)
		{
			const Int x = i % g.nx, y = (i / g.nx) % g.ny, z = i / (g.nx * g.ny);
			b.carve[i] = 255;
			b.seq[i] = seqNo;
			// the wall's surface lies somewhere inside its cells: clear the air around them too, so no skin is left hanging
			for (Int dz = -1; dz <= 1; ++dz)
				for (Int dy = -1; dy <= 1; ++dy)
					for (Int dx = -1; dx <= 1; ++dx)
					{
						if (!g.inside(x + dx, y + dy, z + dz) || z + dz <= g.groundZ)
							continue;
						const Int j = g.at(x + dx, y + dy, z + dz);
						if (!isMat(cls[j]) && b.carve[j] < 255)
						{
							b.carve[j] = 255;
							b.seq[j] = seqNo;
						}
					}
		}
		return true;
	}

	void pieces(const Building &b, const std::vector<Int> &cells, Int wanted, std::vector<W3DVoxelDestruction::Piece> *out)
	{
		if (out == nullptr || cells.empty())
			return;
		const Grid &g = b.g;
		const Int every = std::max(1, (Int)cells.size() / wanted);
		for (size_t k = (size_t)(every / 2); k < cells.size(); k += every)
		{
			const Int i = cells[k];
			W3DVoxelDestruction::Piece p;
			Matrix3D::Transform_Vector(b.tm, g.centre(i % g.nx, (i / g.nx) % g.ny, i / (g.nx * g.ny)), &p.pos);
			p.size = g.cell;
			out->push_back(p);
		}
	}

	// ---------------------------------------------------------------------------------------------------------------------------
	// Debris: what a blast knocks out and what comes down flies as solid pieces (skewed blocks and slabs of wall thickness in
	// the wall's colour), tumbles, bounces, comes to rest on a flat side, and sinks into the ground after a while.
	// Client only: positions come from hashes and the terrain height, nothing is fed back to the game.

	struct Debris
	{
		Vector3 pos, vel, spin;	///< spin: radians / s about world axes
		Real q[4];				///< orientation (x, y, z, w)
		Vector3 half;
		UnsignedInt seed;
		Real delay, rest, life, sun, sunWanted, tone;
		UnsignedByte u, v, state, bounces;	///< state: 0 in the air, 1 at rest, 2 sinking
		ObjectID owner;
		TextureClass *tex;	///< counted
		Int tick;
	};
	std::vector<Debris> s_debris;
	std::vector<W3DVoxelDestruction::Piece> s_impacts;	///< where big pieces hit the ground since the last takeImpacts

	void quatMul(const Real *a, const Real *b, Real *o)
	{
		const Real x = a[3] * b[0] + a[0] * b[3] + a[1] * b[2] - a[2] * b[1];
		const Real y = a[3] * b[1] - a[0] * b[2] + a[1] * b[3] + a[2] * b[0];
		const Real z = a[3] * b[2] + a[0] * b[1] - a[1] * b[0] + a[2] * b[3];
		const Real w = a[3] * b[3] - a[0] * b[0] - a[1] * b[1] - a[2] * b[2];
		const Real k = 1.0f / std::max(1.0e-6f, sqrtf(x * x + y * y + z * z + w * w));
		o[0] = x * k; o[1] = y * k; o[2] = z * k; o[3] = w * k;
	}
	/// turn the orientation by `angle` about a world axis
	void quatTurn(Real *q, const Vector3 &axis, Real angle)
	{
		const Real len = axis.Length();
		if (len < 1.0e-6f || fabsf(angle) < 1.0e-6f)
			return;
		const Real s = sinf(angle * 0.5f) / len, r[4] = { axis.X * s, axis.Y * s, axis.Z * s, cosf(angle * 0.5f) };
		Real o[4];
		quatMul(r, q, o);
		q[0] = o[0]; q[1] = o[1]; q[2] = o[2]; q[3] = o[3];
	}
	/// the piece's three axes in the world
	void quatAxes(const Real *q, Vector3 ax[3])
	{
		const Real x = q[0], y = q[1], z = q[2], w = q[3];
		ax[0].Set(1.0f - 2.0f * (y * y + z * z), 2.0f * (x * y + z * w), 2.0f * (x * z - y * w));
		ax[1].Set(2.0f * (x * y - z * w), 1.0f - 2.0f * (x * x + z * z), 2.0f * (y * z + x * w));
		ax[2].Set(2.0f * (x * z + y * w), 2.0f * (y * z - x * w), 1.0f - 2.0f * (x * x + y * y));
	}

	void dropDebris(size_t i)
	{
		REF_PTR_RELEASE(s_debris[i].tex);
		s_debris[i] = s_debris.back();
		s_debris.pop_back();
	}

	void clearDebris()
	{
		for (Debris &d : s_debris)
			REF_PTR_RELEASE(d.tex);
		s_debris.clear();
		s_impacts.clear();
	}

	/// does the sun reach a point beside or inside a carved building? (a march through what is left of its grid)
	Real sunAt(ObjectID owner, const Vector3 &world, const Vector3 &sunW)
	{
		const auto it = s_buildings.find(owner);
		if (it == s_buildings.end() || it->second.model == nullptr || it->second.ruin)
			return 1.0f;
		const Building &b = it->second;
		const Grid &g = b.g;
		Matrix3D inv;
		b.tm.Get_Orthogonal_Inverse(inv);
		Vector3 p, dir;
		Matrix3D::Transform_Vector(inv, world, &p);
		Matrix3D::Rotate_Vector(inv, sunW, &dir);
		p = (p - g.origin) * (1.0f / g.cell);
		for (Int s = 0; s < 56; ++s)
		{
			p += dir * 0.9f;
			const Int x = (Int)floorf(p.X), y = (Int)floorf(p.Y), z = (Int)floorf(p.Z);
			if (!g.inside(x, y, z))
			{
				if (z >= g.nz || (dir.X > 0.0f ? x >= g.nx : x < 0) || (dir.Y > 0.0f ? y >= g.ny : y < 0))
					return 1.0f;	// left the grid for good
				continue;
			}
			const Int i = g.at(x, y, z);
			if (s > 1 && isMat(b.model->cls[i]) && b.carve[i] < SOLID)
				return 0.0f;
		}
		return 1.0f;
	}

	/// pieces for the cells that just went. blast: thrown out of the hole (some into the building); else: they drop from where they were.
	void throwDebris(const Building &b, ObjectID owner, const std::vector<Int> &cells, const Vector3 &centre, const Vector3 &in, Real radius, Bool fall)
	{
		if (cells.empty())
			return;
		const Grid &g = b.g;
		const Int wanted = fall ? std::min(46, 4 + (Int)cells.size() / 3) : std::min(40, 8 + (Int)cells.size() / 5);
		const Real every = (Real)cells.size() / (Real)wanted;
		for (Int k = 0; k < wanted; ++k)
		{
			const Int i = cells[std::min(cells.size() - 1, (size_t)(((Real)k + 0.5f) * every))];
			const Int x = i % g.nx, y = (i / g.nx) % g.ny, z = i / (g.nx * g.ny);
			const UnsignedInt sd = hash3(x, y, z, (UnsignedInt)(b.hits * 131 + k));
			auto rnd = [sd](UnsignedInt n) { return hashf((Int)(sd & 0xffff), (Int)(sd >> 16), (Int)n, 977u); };
			if ((Int)s_debris.size() >= MAX_DEBRIS)
			{
				// the piece that has been lying longest makes room
				size_t old = s_debris.size();
				Real most = 0.5f;
				for (size_t n = 0; n < s_debris.size(); ++n)
					if (s_debris[n].state != 0 && s_debris[n].rest > most) { most = s_debris[n].rest; old = n; }
				if (old == s_debris.size())
					return;
				dropDebris(old);
			}
			Debris d;
			Vector3 local = g.centre(x, y, z) + Vector3(rnd(1) - 0.5f, rnd(2) - 0.5f, rnd(3) - 0.5f) * (0.8f * g.cell);
			Matrix3D::Transform_Vector(b.tm, local, &d.pos);
			// sizes: mostly lumps a hand or two across, some slabs of wall, a few big blocks
			const Real r = rnd(4), base = fall ? 1.15f : 1.0f;
			const Real s = (r < 0.6f ? 0.18f + 0.22f * rnd(5) : (r < 0.92f ? 0.4f + 0.35f * rnd(5) : 0.8f + 0.4f * rnd(5))) * base;
			if (rnd(6) < 0.6f)
				d.half.Set(s * (0.9f + 0.7f * rnd(7)), s * (0.6f + 0.5f * rnd(8)), std::min(s, 0.5f * WALL) * (0.7f + 0.3f * rnd(9)));	// a slab of wall
			else
				d.half.Set(s, s * (0.6f + 0.4f * rnd(7)), s * (0.45f + 0.4f * rnd(8)));
			Vector3 vl;
			if (fall)
			{
				// comes down from where it was, pushed a little out of the building; the lower ones go first
				vl = -in * (1.0f + 4.0f * rnd(10)) + Vector3(rnd(11) - 0.5f, rnd(12) - 0.5f, 0.0f) * 3.0f;
				d.delay = 0.02f + 0.012f * (Real)std::max(0, z - g.groundZ) * g.cell * (0.6f + 0.8f * rnd(13));
				d.spin.Set((rnd(14) - 0.5f) * 3.0f, (rnd(15) - 0.5f) * 3.0f, (rnd(16) - 0.5f) * 2.0f);
			}
			else
			{
				// out of the hole in a cone, a third of them on into the building; heavy pieces are slower
				const Bool inward = rnd(10) < 0.3f;
				Vector3 away = local - centre;
				away -= in * Vector3::Dot_Product(away, in);
				if (away.Length() > 0.01f)
					away.Normalize();
				const Real speed = (inward ? 5.0f + 9.0f * rnd(11) : 7.0f + 22.0f * rnd(11) * rnd(12)) / (0.6f + 0.8f * s);
				vl = (inward ? in : -in) * speed + away * (speed * (0.25f + 0.7f * rnd(13))) + Vector3(0.0f, 0.0f, 3.0f + 13.0f * rnd(14));
				d.delay = 0.0f;
				d.spin.Set((rnd(15) - 0.5f) * 14.0f, (rnd(16) - 0.5f) * 14.0f, (rnd(17) - 0.5f) * 10.0f);
				d.spin *= 1.0f / (0.6f + s);
			}
			Matrix3D::Rotate_Vector(b.tm, vl, &d.vel);
			d.q[0] = d.q[1] = d.q[2] = 0.0f; d.q[3] = 1.0f;
			quatTurn(d.q, Vector3(rnd(18) - 0.5f, rnd(19) - 0.5f, rnd(20) - 0.5f), 6.28f * rnd(21));
			d.seed = sd;
			d.rest = 0.0f;
			d.life = 14.0f + 9.0f * rnd(22);
			d.sun = d.sunWanted = 1.0f;
			d.tone = 0.85f + 0.3f * rnd(23);
			const auto sk = b.model->skin.find(i);
			d.u = sk != b.model->skin.end() ? sk->second.u : b.model->meanU;
			d.v = sk != b.model->skin.end() ? sk->second.v : b.model->meanV;
			d.state = 0;
			d.bounces = 0;
			d.owner = owner;
			d.tex = nullptr;
			REF_PTR_SET(d.tex, b.model->tex);
			d.tick = k;
			s_debris.push_back(d);
		}
	}

	void stepDebris(Real dt, const Vector3 &sunW)
	{
		if (s_debris.empty() || dt <= 0.0f || TheTerrainLogic == nullptr)
			return;
		dt = std::min(dt, 0.05f);
		for (size_t n = 0; n < s_debris.size();)
		{
			Debris &d = s_debris[n];
			if (d.delay > 0.0f)
			{
				d.delay -= dt;
				++n;
				continue;
			}
			Vector3 ax[3];
			quatAxes(d.q, ax);
			// how far the piece reaches down from its centre as it is turned now
			Real ext = fabsf(ax[0].Z) * d.half.X + fabsf(ax[1].Z) * d.half.Y + fabsf(ax[2].Z) * d.half.Z;
			const Real ground = TheTerrainLogic->getGroundHeight(d.pos.X, d.pos.Y);
			if (d.state == 0)
			{
				d.vel.Z += GRAVITY * dt;
				d.pos += d.vel * dt;
				quatTurn(d.q, d.spin, d.spin.Length() * dt);
				if ((++d.tick & 7) == 0)
					d.sunWanted = sunAt(d.owner, d.pos, sunW);
				if (d.pos.Z - ext <= ground && d.vel.Z < 0.0f)
				{
					d.pos.Z = ground + ext;
					const Real hit = -d.vel.Z, size = d.half.X + d.half.Y + d.half.Z;
					if (hit > 9.0f && size > 1.0f && s_impacts.size() < 24)
					{
						W3DVoxelDestruction::Piece p;
						p.pos = d.pos; p.pos.Z = ground;
						p.size = size;
						s_impacts.push_back(p);
					}
					if (hit < 7.0f || d.bounces >= 3)
					{
						d.state = 1;
						d.sunWanted = sunAt(d.owner, d.pos, sunW);
					}
					else
					{
						// loses most of its speed; what is left of the fall partly turns into a roll
						++d.bounces;
						d.vel.Z = hit * (0.16f + 0.14f * hashf((Int)d.seed, d.bounces, 3, 5u));
						d.vel.X *= 0.55f; d.vel.Y *= 0.55f;
						const Real roll = 0.6f / std::max(0.3f, size * 0.5f);
						d.spin = d.spin * 0.35f + Vector3(-d.vel.Y, d.vel.X, 0.0f) * roll;
					}
				}
			}
			else
			{
				// at rest: tips over onto its nearest flat side, slides to a stop
				d.rest += dt;
				Int up = 0;
				for (Int k = 1; k < 3; ++k)
					if (fabsf(ax[k].Z) > fabsf(ax[up].Z))
						up = k;
				const Vector3 a = ax[up].Z < 0.0f ? -ax[up] : ax[up];
				// ... or leaning on what lies under it
				const Real lean = 0.42f * hashf((Int)d.seed, 5, 5, 7u) * hashf((Int)d.seed, 6, 5, 7u);
				const Real tilt = acosf(std::min(1.0f, a.Z)) - lean;
				if (tilt > 0.01f)
					quatTurn(d.q, Vector3(a.Y, -a.X, 0.0f), std::min(tilt, 7.0f * dt));
				const Real slow = std::max(0.0f, 1.0f - 9.0f * dt);
				d.vel.X *= slow; d.vel.Y *= slow;
				d.pos.X += d.vel.X * dt; d.pos.Y += d.vel.Y * dt;
				if (d.state == 1)
				{
					d.pos.Z = ground + ext - 0.12f * std::min(d.half.X, std::min(d.half.Y, d.half.Z));	// bedded in a little
					if (d.rest > d.life)
						d.state = 2;
				}
				else
				{
					// gone into the dust and the ground
					d.pos.Z -= (0.25f + 0.5f * ext) * dt;
					if (d.pos.Z + ext < ground - 0.05f)
					{
						dropDebris(n);
						continue;
					}
				}
			}
			d.sun += (d.sunWanted - d.sun) * std::min(1.0f, 10.0f * dt);
			++n;
		}
	}

	/// the pieces as quads for VoxelCapPS (world space), pieces of one texture in a row. tex of each run goes to `runs`.
	struct DebrisRun { TextureClass *tex; Int quads; };
	void meshDebris(std::vector<VertexFormatXYZNDUV2> &v, std::vector<DebrisRun> &runs)
	{
		// runs by texture, in the order the textures first appear
		std::vector<TextureClass *> order;
		for (const Debris &d : s_debris)
			if (std::find(order.begin(), order.end(), d.tex) == order.end())
				order.push_back(d.tex);
		static const Int FACE[6][4] = { { 1, 3, 7, 5 }, { 0, 4, 6, 2 }, { 2, 6, 7, 3 }, { 0, 1, 5, 4 }, { 4, 5, 7, 6 }, { 0, 2, 3, 1 } };	// +x -x +y -y +z -z
		for (TextureClass *tex : order)
		{
			DebrisRun run = { tex, 0 };
			for (const Debris &d : s_debris)
			{
				if (d.tex != tex)
					continue;
				Vector3 ax[3], c[8];
				quatAxes(d.q, ax);
				// no boxes: one side is smaller and pushed off centre (a wedge or a shard), and every corner is pulled a little
				const Real tx = 0.3f + 0.7f * hashf((Int)d.seed, 9, 1, 3u), ty = 0.3f + 0.7f * hashf((Int)d.seed, 9, 2, 3u);
				const Real ox = (hashf((Int)d.seed, 9, 3, 3u) - 0.5f) * (1.0f - tx), oy = (hashf((Int)d.seed, 9, 4, 3u) - 0.5f) * (1.0f - ty);
				for (Int k = 0; k < 8; ++k)
				{
					const Real jx = 1.0f - 0.3f * hashf((Int)d.seed, k, 1, 3u), jy = 1.0f - 0.3f * hashf((Int)d.seed, k, 2, 3u), jz = 1.0f - 0.3f * hashf((Int)d.seed, k, 3, 3u);
					const Bool low = (k & 4) != 0;	// the +z side is the smaller one: a lump with sloping sides, not a tile
					const Real px = ((k & 1 ? 1.0f : -1.0f) * (low ? tx : 1.0f) * jx + (low ? ox : 0.0f)) * d.half.X;
					const Real py = ((k & 2 ? 1.0f : -1.0f) * (low ? ty : 1.0f) * jy + (low ? oy : 0.0f)) * d.half.Y;
					c[k] = d.pos + ax[0] * px + ax[1] * py + ax[2] * ((k & 4 ? d.half.Z : -d.half.Z) * jz);
				}
				// the +z side is the wall's skin (its paint), the rest is the broken inside
				const unsigned skin = Mesher::colour(d.tone, d.u, d.v, 1.0f), core = Mesher::colour(d.tone * 0.95f, d.u, d.v, 1.0f);
				for (Int f = 0; f < 6; ++f)
				{
					Vector3 nrm;
					Vector3::Cross_Product(c[FACE[f][2]] - c[FACE[f][0]], c[FACE[f][3]] - c[FACE[f][1]], &nrm);
					nrm.Normalize();
					for (Int k = 0; k < 4; ++k)
					{
						const Vector3 &p = c[FACE[f][k]];
						VertexFormatXYZNDUV2 o;
						o.x = p.X; o.y = p.Y; o.z = p.Z; o.nx = nrm.X; o.ny = nrm.Y; o.nz = nrm.Z;
						o.diffuse = f == 4 ? skin : core;
						o.u1 = d.sun; o.v1 = f == 4 ? 0.12f : 0.25f; o.u2 = o.v2 = 0.0f;
						v.push_back(o);
					}
				}
				run.quads += 6;
			}
			if (run.quads > 0)
				runs.push_back(run);
		}
	}

	void unpublish(Drawable *d)
	{
		RenderObjClass *ros[MAX_RENDER_OBJECTS];
		const Int n = d ? renderObjects(d, ros) : 0;
		for (Int i = 0; i < n; ++i)
			ros[i]->Set_Voxel_Cut(nullptr, nullptr);
	}

	Drawable *drawableOf(ObjectID id, Object **objOut = nullptr)
	{
		Object *obj = TheGameLogic ? TheGameLogic->findObjectByID(id) : nullptr;
		if (objOut)
			*objOut = obj;
		return obj ? obj->getDrawable() : nullptr;
	}

	/// repair closes the carved volumes in the order they were made; a building at full health is whole again
	Bool repair(const Object *obj, Building &b)
	{
		const BodyModuleInterface *body = obj->getBodyModule();
		if (body == nullptr)
			return false;
		const Real health = body->getHealth(), full = body->getMaxHealth();
		if (b.fresh || health < b.repairBase)
		{
			b.fresh = false;
			b.repairBase = health;
			b.seqAtBase = b.hits;
			return false;
		}
		if (health <= b.repairBase || full - b.repairBase < 1.0f)
			return false;
		const Real left = std::max(0.0f, (full - health) / (full - b.repairBase));
		const Int keep = (Int)ceilf((Real)b.seqAtBase * left - 0.001f), heal = std::min(255, b.seqAtBase - keep);
		if (heal <= 0)
			return false;
		Bool changed = false;
		for (Int i = 0; i < b.g.count(); ++i)
			if (b.seq[i] != 0 && b.seq[i] <= heal)
			{
				if (b.carve[i] >= SOLID && isMat(b.model->cls[i]))
					--b.removed;
				b.seq[i] = b.carve[i] = b.soot[i] = 0;
				changed = true;
			}
		if (changed)
			b.texDirty = b.meshDirty = true;
		return health >= full - 0.5f;
	}
}

namespace
{
	/// RenderObjClass::VoxelCarvedHook: params is the building's own array, so it names the building
	bool carvedAt(const float *params, const Vector3 &world)
	{
		for (const auto &it : s_buildings)
		{
			const Building &b = it.second;
			if (b.params != params)
				continue;
			const Grid &g = b.g;
			Matrix3D inv;
			b.tm.Get_Orthogonal_Inverse(inv);
			Vector3 p;
			Matrix3D::Transform_Vector(inv, world, &p);
			p = (p - g.origin) * (1.0f / g.cell);
			const Int x = (Int)floorf(p.X), y = (Int)floorf(p.Y), z = (Int)floorf(p.Z);
			// gone when the cell and most of what is around it is carved (a pane is bigger than a cell)
			Int carved = 0, all = 0;
			for (Int dz = -1; dz <= 1; ++dz)
				for (Int dy = -1; dy <= 1; ++dy)
					for (Int dx = -1; dx <= 1; ++dx)
						if (g.inside(x + dx, y + dy, z + dz))
						{
							++all;
							carved += b.carve[g.at(x + dx, y + dy, z + dz)] >= SOLID ? 1 : 0;
						}
			return all > 0 && g.inside(x, y, z) && b.carve[g.at(x, y, z)] >= SOLID && carved * 2 > all;
		}
		return false;
	}
}

Bool W3DVoxelDestruction::enabled()
{
	return TheGlobalData != nullptr && TheGlobalData->m_modernRenderer && TheGlobalData->m_modernBuildingDamage
		&& GraphicsMaster::userModern(TheGlobalData->m_modernVoxelDestruction) && DX8Wrapper::Supports_SM3();
}

static Bool s_beam = false;	///< carve() is called for the orbital beam

Bool W3DVoxelDestruction::carve(const Object *obj, Drawable *draw, const Vector3 &worldHit, const Vector3 &worldNrm, const Vector3 &dir,
	float radius, float scorch, float blast, std::vector<Piece> *removed, std::vector<Piece> *fallen)
{
	if (!enabled() || obj == nullptr || draw == nullptr || TheGameLogic == nullptr)
		return false;
	const ModelConditionFlags &state = draw->getModelConditionFlags();
	if (state.test(MODELCONDITION_RUBBLE) || state.test(MODELCONDITION_POST_COLLAPSE))
		return false;
	s_frame = TheGameLogic->getFrame();
	const auto t0 = std::chrono::steady_clock::now();
	auto it = s_buildings.find(obj->getID());
	if (it == s_buildings.end())
	{
		std::vector<Tri> tris;
		collectAll(draw, tris);
		Grid g;
		if (!makeGrid(tris, g))
			return false;
		if ((Int)s_buildings.size() >= MAX_BUILDINGS)
		{
			// the building that was hit longest ago gives up its damage
			auto old = s_buildings.begin();
			for (auto k = s_buildings.begin(); k != s_buildings.end(); ++k)
				if (k->second.lastHit < old->second.lastHit)
					old = k;
			unpublish(drawableOf(old->first));
			release(old->second);
			s_buildings.erase(old);
		}
		Building &b = s_buildings[obj->getID()];
		b = Building();
		b.g = g;
		b.tex = nullptr;
		b.quads = b.hits = b.removed = 0;
		b.ruin = b.seen = false;
		b.fresh = true;
		b.carve.assign(g.count(), 0);
		b.soot.assign(g.count(), 0);
		b.seq.assign(g.count(), 0);
		b.tm = *draw->getTransformMatrix();
		RenderObjClass *ros[MAX_RENDER_OBJECTS];
		const Int n = renderObjects(draw, ros);
		setModel(b, draw, modelKeyOf(ros, n));
		it = s_buildings.find(obj->getID());
	}
	Building &b = it->second;
	if (b.model == nullptr || b.model->material < 20)
		return false;
	const Grid &g = b.g;
	const std::vector<UnsignedByte> &cls = b.model->cls;
	b.tm = *draw->getTransformMatrix();
	b.lastHit = s_frame;
	b.hits = std::min(255, b.hits + 1);
	const UnsignedByte seqNo = (UnsignedByte)b.hits;
	// how much of the building may be gone follows its health: the picture never runs ahead of the game
	Real hurt = 0.0f;
	if (const BodyModuleInterface *body = obj->getBodyModule())
		if (body->getMaxHealth() > 0.0f)
			hurt = 1.0f - std::min(1.0f, std::max(0.0f, body->getHealth() / body->getMaxHealth()));
	const Int allowed = (Int)(std::min(0.75f, 0.1f + 0.55f * hurt + (s_beam ? 0.25f : 0.0f)) * (Real)b.model->material);	// (the orbital beam cuts through a healthy building too)
	if (b.removed >= allowed)
		radius = std::min(radius, 1.4f * g.cell);	// only knocks a piece off

	Matrix3D inv;
	b.tm.Get_Orthogonal_Inverse(inv);
	Vector3 c, n, d;
	Matrix3D::Transform_Vector(inv, worldHit, &c);
	Matrix3D::Rotate_Vector(inv, worldNrm, &n);
	Matrix3D::Rotate_Vector(inv, dir, &d);
	// the blast goes in along the shot, but never along the wall
	Vector3 in = d - n * 0.8f;
	if (in.Length() < 0.01f) in = -n;
	in.Normalize();
	// A blast must not leave anything floating, and no more may come down than the building's health allows. If this one would,
	// it is tried smaller; at worst it only scorches the wall.
	const std::vector<UnsignedByte> carve0 = b.carve, seq0 = b.seq;
	const Vector3 c0 = c;
	const Real radius0 = radius;
	static const Real SHRINK[4] = { 1.0f, 0.62f, 0.38f, 0.0f };
	std::vector<Int> gone, down;
	for (Int attempt = 0; attempt < 4; ++attempt)
	{
		if (attempt > 0)
		{
			b.carve = carve0;
			b.seq = seq0;
		}
		gone.clear();
		down.clear();
		const Bool cut = SHRINK[attempt] > 0.0f;
		radius = radius0 * (cut ? SHRINK[attempt] : 1.0f);
		c = c0 + in * ((0.35f - 0.22f * blast) * radius);	// an explosion goes off at the wall, a solid shot inside it
		const UnsignedInt seed = hash3((Int)(c0.X * 8.0f), (Int)(c0.Y * 8.0f), (Int)(c0.Z * 8.0f), (UnsignedInt)b.hits);
		const Real reach = radius * (2.3f + 1.2f * blast) + 2.0f * g.cell, lobe = 1.0f / std::max(1.5f * g.cell, 0.9f * radius);
		Int lo[3], hi[3];
		const Int dims[3] = { g.nx, g.ny, g.nz };
		for (Int k = 0; k < 3; ++k)
		{
			lo[k] = std::max(0, (Int)floorf((c[k] - reach - g.origin[k]) / g.cell));
			hi[k] = std::min(dims[k] - 1, (Int)floorf((c[k] + reach - g.origin[k]) / g.cell));
		}
		for (Int z = lo[2]; z <= hi[2]; ++z)
			for (Int y = lo[1]; y <= hi[1]; ++y)
				for (Int x = lo[0]; x <= hi[0]; ++x)
				{
					const Int i = g.at(x, y, z);
					const Vector3 p = g.centre(x, y, z), v = p - c;
					const Real along = Vector3::Dot_Product(v, in);
					const Vector3 lat = v - in * along;
					// deeper than wide, and lumpy: a blast follows the weak places
					const Real dist = sqrtf(lat.Length2() + along * along * (along > 0.0f ? 0.42f + 0.75f * blast : 1.3f - 0.4f * blast));
					const Real rr = radius * (0.72f + 0.62f * noise3(p * lobe, seed));
					// the ground layer stays: pads, paving and the foot of the walls (a blast leaves wall stubs, and no hole in the yard)
const Real dens = cut && z > g.groundZ ? std::min(1.0f, std::max(0.0f, 0.5f + (rr - dist) / g.cell)) : 0.0f;
					const UnsignedByte dv = (UnsignedByte)(dens * 255.0f);
					if (dv > b.carve[i])
					{
						if (b.carve[i] < SOLID && dv >= SOLID)
						{
							b.seq[i] = seqNo;
							if (isMat(cls[i]))
								gone.push_back(i);
						}
						else if (b.seq[i] == 0)
							b.seq[i] = seqNo;
						b.carve[i] = dv;
					}
					if (attempt != 0 && cut)
						continue;	// the soot of the full blast is already there
					// an explosion scorches well beyond its crater, in lobes
					const Real reachS = 1.9f + blast * (0.7f + 0.9f * noise3(p * (lobe * 0.6f), seed + 7u));
					const Real so = scorch * std::min(1.0f, std::max(0.0f, (rr * reachS + g.cell - dist) / (rr * (reachS - 0.6f) + g.cell)));
					const UnsignedByte sv = (UnsignedByte)(so * so * 255.0f);
					if (sv > b.soot[i])
					{
						b.soot[i] = sv;
						if (b.seq[i] == 0)
							b.seq[i] = seqNo;
					}
				}
		if (gone.empty() || dropUnsupported(b, seqNo, std::max(0, allowed + b.model->material / 6 - b.removed - (Int)gone.size()), (Int)floorf((c0.Z - g.origin.Z) / g.cell), down))
			break;
	}
	b.removed += (Int)gone.size() + (Int)down.size();
	s_stats.fallen += (Int)down.size();
	pieces(b, gone, 10, removed);
	pieces(b, down, 30, fallen);
	throwDebris(b, obj->getID(), gone, c, in, radius * (1.0f + 0.5f * blast), false);
	throwDebris(b, obj->getID(), down, c, in, radius, true);
	b.fresh = true;	// repair counts from here
	b.texDirty = b.meshDirty = true;
	++s_stats.carves;
	if (logLevel())
		fprintf(stderr, "[VOXEL] carve %s r %.1f: %d cells gone, %d fell, %d of %d (%d allowed, hurt %.2f), %.1f ms\n", obj->getTemplate()->getName().str(),
			radius, (int)gone.size(), (int)down.size(), b.removed, b.model->material, allowed, hurt, msSince(t0));
	return true;
}

Bool W3DVoxelDestruction::burnDown(const Object *obj, Drawable *draw, const Vector3 &world, float radius, Vector3 &burnt)
{
	if (!enabled() || obj == nullptr || draw == nullptr)
		return false;
	auto bite = [&]() -> Bool
	{
		s_beam = true;
		const Bool ok = carve(obj, draw, burnt, Vector3(0.0f, 0.0f, 1.0f), Vector3(0.0f, 0.0f, -1.0f), radius, 1.0f, 0.0f, nullptr, nullptr);
		s_beam = false;
		return ok;
	};
	auto it = s_buildings.find(obj->getID());
	if (it == s_buildings.end())
		return bite();	// the first touch: the model's surface
	const Building &b = it->second;
	if (b.model == nullptr)
		return false;
	const Grid &g = b.g;
	Matrix3D inv;
	b.tm.Get_Orthogonal_Inverse(inv);
	Vector3 p;
	Matrix3D::Transform_Vector(inv, world, &p);
	const Int cx = (Int)floorf((p.X - g.origin.X) / g.cell), cy = (Int)floorf((p.Y - g.origin.Y) / g.cell);
	const Int reach = std::max(1, (Int)(0.5f * radius / g.cell));
	Int bx = -1, by = -1, bz = g.groundZ;
	for (Int y = std::max(0, cy - reach); y <= std::min(g.ny - 1, cy + reach); ++y)
		for (Int x = std::max(0, cx - reach); x <= std::min(g.nx - 1, cx + reach); ++x)
			for (Int z = g.nz - 1; z > bz; --z)
			{
				const Int i = g.at(x, y, z);
				if (isMat(b.model->cls[i]) && b.carve[i] < SOLID)
				{
					bx = x; by = y; bz = z;
					break;
				}
			}
	if (bx < 0)
		return false;
	Matrix3D::Transform_Vector(b.tm, g.centre(bx, by, bz), &burnt);
	return bite();
}

Bool W3DVoxelDestruction::isCarved(const Object *obj, const Vector3 &world)
{
	if (obj == nullptr)
		return false;
	const auto it = s_buildings.find(obj->getID());
	if (it == s_buildings.end())
		return false;
	const Building &b = it->second;
	const Grid &g = b.g;
	Matrix3D inv;
	b.tm.Get_Orthogonal_Inverse(inv);
	Vector3 p;
	Matrix3D::Transform_Vector(inv, world, &p);
	p = (p - g.origin) * (1.0f / g.cell);
	const Int x = (Int)floorf(p.X), y = (Int)floorf(p.Y), z = (Int)floorf(p.Z);
	return g.inside(x, y, z) && b.carve[g.at(x, y, z)] >= SOLID;
}

void W3DVoxelDestruction::update(Bool hide)
{
	RenderObjClass::VoxelCarvedHook = &carvedAt;
	s_draw.clear();
	if (!s_oldTextures.empty() && ++s_oldTexturesAge > 4)
	{
		for (IDirect3DTexture8 *t : s_oldTextures)
			t->Release();
		s_oldTextures.clear();
	}
	if (TheGameLogic == nullptr || TheGlobalData == nullptr)
		return;
	s_frame = TheGameLogic->getFrame();
	const auto t0 = std::chrono::steady_clock::now();
	Int builds = 0;
	s_stats.buildings = s_stats.cells = s_stats.quads = s_stats.bytes = 0;
	const Coord3D &lp = TheGlobalData->m_terrainLightPos[0];
	Vector3 sunW(-lp.x, -lp.y, -lp.z);
	sunW.Normalize();
	for (auto it = s_buildings.begin(); it != s_buildings.end();)
	{
		Building &b = it->second;
		Object *obj = nullptr;
		Drawable *d = drawableOf(it->first, &obj);
		if (d == nullptr)
		{
			release(b);	// its render objects went with it
			it = s_buildings.erase(it);
			continue;
		}
		RenderObjClass *ros[MAX_RENDER_OBJECTS];
		const Int nro = renderObjects(d, ros);
		b.tm = *d->getTransformMatrix();
		const ModelConditionFlags &state = d->getModelConditionFlags();
		b.ruin = state.test(MODELCONDITION_RUBBLE) || state.test(MODELCONDITION_POST_COLLAPSE);
		const UnsignedInt key = nro > 0 ? modelKeyOf(ros, nro) : b.modelKey;
		if (key != b.modelKey && !b.ruin)
			setModel(b, d, key);	// the damaged model's walls are elsewhere: what is carved stays where it is in space
		if (b.model != nullptr && repair(obj, b))
		{
			for (Int i = 0; i < nro; ++i)
				ros[i]->Set_Voxel_Cut(nullptr, nullptr);
			release(b);
			it = s_buildings.erase(it);
			continue;
		}
		if (b.texDirty)
			upload(b);
		{
			Matrix3D inv;
			b.tm.Get_Orthogonal_Inverse(inv);
			Vector3 sunL;
			Matrix3D::Rotate_Vector(inv, sunW, &sunL);
			if (!b.meshDirty && Vector3::Dot_Product(sunL, b.sunBaked) < 0.985f)
				b.meshDirty = true;	// the time of day moved on
			const Real k = 1.0f / b.g.cell;
			for (Int r = 0; r < 3; ++r)
			{
				b.params[r * 4 + 0] = inv[r][0] * k; b.params[r * 4 + 1] = inv[r][1] * k; b.params[r * 4 + 2] = inv[r][2] * k;
				b.params[r * 4 + 3] = (inv[r][3] - b.g.origin[r]) * k;
			}
			b.params[12] = (float)b.tilesX; b.params[13] = (float)b.tilesY; b.params[14] = (float)b.g.nz; b.params[15] = 0.4f;
			b.params[16] = (float)b.g.nx; b.params[17] = (float)b.g.ny; b.params[18] = b.g.cell; b.params[19] = 1.0f;
		}
		if (b.meshDirty && builds == 0 && !hide && (b.lastBuild + 3 <= s_frame || b.quads == 0))
		{
			buildMesh(b);
			++builds;
		}
		const Bool show = !hide && !b.ruin && b.tex != nullptr && b.model != nullptr;
		for (Int i = 0; i < nro; ++i)
			ros[i]->Set_Voxel_Cut(show ? b.tex : nullptr, show ? b.params : nullptr);
		b.seen = show && !d->isDrawableEffectivelyHidden() && !hiddenByFog(obj);
		if (b.seen && b.quads > 0)
			s_draw.push_back(&b);
		++s_stats.buildings;
		s_stats.cells += b.g.count();
		s_stats.quads += b.quads;
		s_stats.bytes += b.g.count() * 3 + b.tilesX * b.tilesY * b.g.nx * b.g.ny * 4 + b.quads * 4 * (Int)sizeof(VertexFormatXYZNDUV2);
		++it;
	}
	for (const auto &m : s_models)
		s_stats.bytes += (Int)m.second->cls.size() * 2 + (Int)m.second->skin.size() * 40;
	// the debris moves with the game's clock (it stands still while the game is paused)
	if (hide)
		clearDebris();
	else
		stepDebris((Real)WW3D::Get_Sync_Frame_Time() * 0.001f, sunW);
	s_stats.debris = (Int)s_debris.size();
	if (logLevel() && msSince(t0) > 4.0)
		fprintf(stderr, "[VOXEL] slow update: %.1f ms (%d rebuilt)\n", msSince(t0), (int)builds);
}

void W3DVoxelDestruction::render(CameraClass &camera)
{
	if ((s_draw.empty() && s_debris.empty()) || TheGlobalData == nullptr || !DX8Wrapper::Supports_SM3())
		return;
	const Bool hdr = ShaderProgramClass::Is_HDR_Linear(), gbuf = ShaderProgramClass::Is_GBuffer();
	const Int v = (gbuf ? 2 : 0) + (hdr ? 1 : 0);
	if (s_programs[v] == nullptr)
	{
		static const char *const names[4] = { "VoxelCap", "VoxelCapHDR", "VoxelCapGBuf", "VoxelCapHDRGBuf" };
		static const DWORD *const pss[4] = { W3DShaderBytecode::VoxelCapPS, W3DShaderBytecode::VoxelCapHDRPS, W3DShaderBytecode::VoxelCapGBufPS, W3DShaderBytecode::VoxelCapHDRGBufPS };
		s_programs[v] = ShaderProgramClass::Create(names[v], W3DShaderBytecode::MeshLitVS, pss[v]);
		if (s_programs[v] != nullptr && gbuf)
			s_programs[v]->Set_GBuffer_Writer(true);
	}
	ShaderProgramClass *prog = s_programs[v];
	if (prog == nullptr || prog->Has_Failed())
		return;
	if (s_ib == nullptr)
	{
		s_ib = NEW_REF(DX8IndexBufferClass, ((unsigned short)(QUADS_PER_BATCH * 6), DX8IndexBufferClass::USAGE_DEFAULT));
		IndexBufferClass::WriteLockClass lock(s_ib);
		unsigned short *o = lock.Get_Index_Array();
		for (Int q = 0; q < QUADS_PER_BATCH; ++q, o += 6)
		{
			o[0] = (unsigned short)(q * 4); o[1] = (unsigned short)(q * 4 + 1); o[2] = (unsigned short)(q * 4 + 2);
			o[3] = (unsigned short)(q * 4); o[4] = (unsigned short)(q * 4 + 2); o[5] = (unsigned short)(q * 4 + 3);
		}
	}
	const Vector3 eye = camera.Get_Position();
	ShaderClass shader(ShaderClass::_PresetOpaqueShader);
	shader.Set_Cull_Mode(ShaderClass::CULL_MODE_DISABLE);
	shader.Set_Fog_Func(ShaderClass::FOG_ENABLE);
	static const Bool s_debug = getenv("GX_VOXEL_DEBUG") != nullptr && atoi(getenv("GX_VOXEL_DEBUG")) > 0;
	const Coord3D &lp = TheGlobalData->m_terrainLightPos[0];
	Vector3 sun(-lp.x, -lp.y, -lp.z);
	sun.Normalize();
	const RGBColor &sd = TheGlobalData->m_terrainDiffuse[0], &am = TheGlobalData->m_terrainAmbient[0];
	Bool drawn = false;
	// one draw of quads from the bound vertex buffer; FALSE: the program cannot be used
	auto draw = [&](const Matrix3D &tm, TextureClass *tex, Real cell, Int quads) -> Bool
	{
		DX8Wrapper::Set_Shader(shader);
		DX8Wrapper::Set_Material(nullptr);
		DX8Wrapper::Set_Texture(0, tex);	// the building's main texture: the colour of its broken faces (VoxelCapPS)
		DX8Wrapper::Set_Texture(1, nullptr);
		DX8Wrapper::Set_Transform(D3DTS_WORLD, tm);
		if (!DX8Wrapper::Set_Program(prog))
			return false;
		DX8Wrapper::Apply_Render_State_Changes();
		if (DX8Wrapper::Get_Program() != prog)
			return false;
		drawn = true;
		Matrix4x4 view, proj;
		const Matrix4x4 world(tm);
		DX8Wrapper::Get_Transform(D3DTS_VIEW, view);
		DX8Wrapper::Get_Transform(D3DTS_PROJECTION, proj);
		const Matrix4x4 worldView = view * world;
		const Bool fogOn = DX8Wrapper::Get_DX8_Render_State(D3DRS_FOGENABLE) != FALSE;
		const float fs = std::bit_cast<float>((unsigned)DX8Wrapper::Get_DX8_Render_State(D3DRS_FOGSTART));
		const float fe = std::bit_cast<float>((unsigned)DX8Wrapper::Get_DX8_Render_State(D3DRS_FOGEND));
		const Vector4 fog(fs, fe, fabsf(fe - fs) > 1e-6f ? 1.0f / (fe - fs) : 0.0f, fogOn ? 1.0f : 0.0f);
		const Vector4 mode(DX8Wrapper::Get_DX8_Render_State(D3DRS_RANGEFOGENABLE) ? 1.0f : 0.0f, 0.0f, 0.0f, 0.0f);
		DX8Wrapper::Set_VS_Matrix(SM3_VS_WORLD, world);
		DX8Wrapper::Set_VS_Matrix(SM3_VS_FEATURE_BASE, worldView);
		DX8Wrapper::Set_VS_Matrix(SM3_VS_FEATURE_BASE + 4, proj);
		DX8Wrapper::Set_VS_Constants(SM3_VS_FOG_PARAMS, &fog, 1);
		DX8Wrapper::Set_VS_Constants(SM3_VS_FEATURE_BASE + 8, &mode, 1);
		const DWORD fc = DX8Wrapper::Get_DX8_Render_State(D3DRS_FOGCOLOR);
		const Vector4 fogColor(((fc >> 16) & 0xff) / 255.0f, ((fc >> 8) & 0xff) / 255.0f, (fc & 0xff) / 255.0f, fogOn ? 1.0f : 0.0f);
		DX8Wrapper::Set_PS_Constants(SM3_PS_FOG_COLOR, &fogColor, 1);
		Vector4 ps[5];
		ps[0].Set(sun.X, sun.Y, sun.Z, 0.0f);
		ps[1].Set(sd.red, sd.green, sd.blue, 0.0f);
		ps[2].Set(eye.X, eye.Y, eye.Z, 1.0f);
		ps[3].Set(am.red, am.green, am.blue, s_debug ? 1.0f : 0.0f);
		ps[4].Set(cell, tex != nullptr ? 1.0f : 0.0f, 0.0f, 0.0f);
		DX8Wrapper::Set_PS_Constants(SM3_PS_FEATURE_BASE, ps, 5);
		DX8Wrapper::Draw_Triangles(0, (unsigned short)(quads * 2), 0, (unsigned short)(quads * 4));
		return true;
	};
	for (Building *b : s_draw)
	{
		const Grid &g = b->g;
		Vector3 mid;
		Matrix3D::Transform_Vector(b->tm, g.origin + Vector3(g.nx, g.ny, g.nz) * (0.5f * g.cell), &mid);
		if (camera.Cull_Sphere(SphereClass(mid, 0.5f * g.cell * sqrtf((Real)(g.nx * g.nx + g.ny * g.ny + g.nz * g.nz)))))
			continue;
		for (const Batch &k : b->batches)
		{
			DX8Wrapper::Set_Vertex_Buffer(k.vb);
			DX8Wrapper::Set_Index_Buffer(s_ib, 0);
			if (!draw(b->tm, b->model ? b->model->tex : nullptr, g.cell, k.quads))
				break;
		}
	}
	// the debris, in the world
	if (!s_debris.empty())
	{
		static std::vector<VertexFormatXYZNDUV2> verts;
		static std::vector<DebrisRun> runs;
		verts.clear();
		runs.clear();
		meshDebris(verts, runs);
		Int first = 0;
		for (const DebrisRun &r : runs)
		{
			for (Int done = 0; done < r.quads;)
			{
				const Int quads = std::min((Int)QUADS_PER_BATCH, r.quads - done);
				DynamicVBAccessClass vb(BUFFER_TYPE_DYNAMIC_DX8, dynamic_fvf_type, (unsigned short)(quads * 4));
				{
					DynamicVBAccessClass::WriteLockClass lock(&vb);
					memcpy(lock.Get_Formatted_Vertex_Array(), &verts[(size_t)(first + done) * 4], sizeof(VertexFormatXYZNDUV2) * (size_t)quads * 4);
				}
				DX8Wrapper::Set_Vertex_Buffer(vb);
				DX8Wrapper::Set_Index_Buffer(s_ib, 0);
				if (!draw(Matrix3D(true), r.tex, 1.6f, quads))
					break;
				done += quads;
			}
			first += r.quads;
		}
	}
	if (!drawn)
		return;
	DX8Wrapper::Clear_Program();
	DX8Wrapper::Set_Vertex_Buffer(nullptr);
	DX8Wrapper::Set_Index_Buffer(nullptr, 0);
	DX8Wrapper::Set_Texture(0, nullptr);
	ShaderClass::Invalidate();
}

Int W3DVoxelDestruction::takeImpacts(Piece *out, Int max)
{
	const Int n = std::min(max, (Int)s_impacts.size());
	for (Int i = 0; i < n; ++i)
		out[i] = s_impacts[i];
	s_impacts.clear();
	return n;
}

void W3DVoxelDestruction::clear()
{
	s_draw.clear();
	clearDebris();
	for (auto &it : s_buildings)
	{
		unpublish(drawableOf(it.first));
		release(it.second);
	}
	s_buildings.clear();
	s_models.clear();
}

void W3DVoxelDestruction::reset()
{
	// the game client drops its drawables (and their render objects) with the map
	s_draw.clear();
	clearDebris();
	for (auto &it : s_buildings)
		release(it.second);
	s_buildings.clear();
	s_models.clear();
}

void W3DVoxelDestruction::getStats(Stats &out)
{
	out = s_stats;
}
