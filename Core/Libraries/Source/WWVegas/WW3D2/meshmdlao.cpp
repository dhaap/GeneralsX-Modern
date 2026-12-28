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

/***********************************************************************************************
** GeneralsX @feature dhaap 27/12/2026 ModernMeshAO
**
** Mesh-aware ambient occlusion for every ORIGINAL model, computed once on the CPU when a model (HLod) is first
** assembled. Nothing is authored and nothing is stored on disk: shapes, uvs and textures stay as they are.
**
** For every vertex a fixed set of cosine-weighted rays is traced against the triangles of the whole model in its rest
** pose (a small BVH), plus a ground plane at the model's origin height. The result (1 = open, 0 = closed) goes into
** the second vertex colour array, which the W3D loader never fills (DIG chunks are folded into the first array), so
** the vertex buffer gains a D3DFVF_SPECULAR element that MeshLitVS hands to the pixel stage as COLOR1. Texture space
** is not used: the original sheets are shared between models and their uv islands overlap and mirror.
**
** Deterministic: no random numbers, no time, no threads; the same model gives the same bytes on every load.
**
** Occluders: opaque, visible meshes. A mesh always occludes itself. It occludes OTHER meshes of the model only when
** it is a permanent part: sub-objects the game shows / hides per state (upgrades, turret variants: names registered
** by W3DModelDraw through Modern_AO_Add_Toggled_Name) and spinning parts (rotors, propellers) would leave a dark
** print of something that is not there.
***********************************************************************************************/

#include "meshmdl.h"
#include "meshmdlao.h"
#include "WWMath/matrix3d.h"
#include "shader.h"
#include "w3d_file.h"

#include <vector>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cctype>

using namespace ModernAO;

namespace
{
	bool _ModernAOEnabled = false;

	std::unordered_set<std::string> & ao_toggled_names()
	{
		static std::unordered_set<std::string> names;
		return names;
	}

	struct AOPosKey
	{
		uint32 X, Y, Z;
		bool operator == (const AOPosKey & that) const { return X == that.X && Y == that.Y && Z == that.Z; }
	};
	struct AOPosHash
	{
		size_t operator () (const AOPosKey & k) const { return (size_t)(k.X * 73856093u) ^ (size_t)(k.Y * 19349663u) ^ (size_t)(k.Z * 83492791u); }
	};
	inline uint32 ao_float_bits(float f)
	{
		f += 0.0f;
		uint32 bits;
		memcpy(&bits, &f, sizeof(bits));
		return bits;
	}

	bool ao_shader_opaque(const ShaderClass & sh)
	{
		if (sh.Get_Alpha_Test() != ShaderClass::ALPHATEST_DISABLE) return false;
		if (sh.Get_Dst_Blend_Func() != ShaderClass::DSTBLEND_ZERO) return false;
		if (sh.Get_Src_Blend_Func() != ShaderClass::SRCBLEND_ONE) return false;
		return true;
	}
}

namespace
{
	struct AOCacheKey
	{
		unsigned long long A, B;
		bool operator == (const AOCacheKey & that) const { return A == that.A && B == that.B; }
	};
	struct AOCacheKeyHash
	{
		size_t operator () (const AOCacheKey & k) const { return (size_t)(k.A ^ (k.B * 0x9E3779B97F4A7C15ULL)); }
	};
	std::string _ModernAOCachePath;
	bool _ModernAOCacheLoaded = false;
	std::unordered_map<AOCacheKey, std::vector<unsigned char>, AOCacheKeyHash> & ao_cache()
	{
		static std::unordered_map<AOCacheKey, std::vector<unsigned char>, AOCacheKeyHash> cache;
		return cache;
	}
	const char AO_CACHE_MAGIC[8] = { 'G', 'X', 'M', 'A', 'O', '0', '0', '1' };

	// file: magic, then records (key A, key B, byte count, bytes). A short or damaged tail is dropped.
	void ao_cache_load()
	{
		if (_ModernAOCacheLoaded) return;
		_ModernAOCacheLoaded = true;
		if (_ModernAOCachePath.empty()) return;
		bool good = false;
		long goodEnd = 0;
		FILE * f = fopen(_ModernAOCachePath.c_str(), "rb");
		if (f != nullptr) {
			char magic[8];
			if (fread(magic, 1, 8, f) == 8 && memcmp(magic, AO_CACHE_MAGIC, 8) == 0) {
				good = true;
				goodEnd = 8;
				for (;;) {
					unsigned long long k[2];
					unsigned int n = 0;
					if (fread(k, sizeof(unsigned long long), 2, f) != 2 || fread(&n, sizeof(n), 1, f) != 1 || n > (1u << 24)) break;
					std::vector<unsigned char> data(n);
					if (n > 0 && fread(data.data(), 1, n, f) != n) break;
					const AOCacheKey key = { k[0], k[1] };
					ao_cache()[key].swap(data);
					goodEnd = ftell(f);
				}
			}
			fseek(f, 0, SEEK_END);
			const long size = ftell(f);
			fclose(f);
			if (good && size == goodEnd) return;
		}
		// missing, foreign or damaged: write back what was readable
		f = fopen(_ModernAOCachePath.c_str(), "wb");
		if (f == nullptr) { _ModernAOCachePath.clear(); return; }
		fwrite(AO_CACHE_MAGIC, 1, 8, f);
		std::vector<AOCacheKey> keys;
		for (const auto & e : ao_cache()) keys.push_back(e.first);
		std::sort(keys.begin(), keys.end(), [](const AOCacheKey & x, const AOCacheKey & y) { return x.A != y.A ? x.A < y.A : x.B < y.B; });
		for (const AOCacheKey & key : keys) {
			const std::vector<unsigned char> & data = ao_cache()[key];
			const unsigned long long k[2] = { key.A, key.B };
			const unsigned int n = (unsigned int)data.size();
			fwrite(k, sizeof(unsigned long long), 2, f);
			fwrite(&n, sizeof(n), 1, f);
			if (n > 0) fwrite(data.data(), 1, n, f);
		}
		fclose(f);
	}
}

bool ModernAO::Cache_Find(const Hash & key, std::vector<unsigned char> & out)
{
	ao_cache_load();
	const AOCacheKey k = { key.A, key.B };
	auto it = ao_cache().find(k);
	if (it == ao_cache().end()) return false;
	out = it->second;
	return true;
}

void ModernAO::Cache_Store(const Hash & key, const unsigned char * data, size_t bytes)
{
	ao_cache_load();
	const AOCacheKey k = { key.A, key.B };
	if (bytes > (1u << 24) || ao_cache().count(k) != 0) return;
	ao_cache()[k].assign(data, data + bytes);
	if (_ModernAOCachePath.empty()) return;
	FILE * f = fopen(_ModernAOCachePath.c_str(), "ab");
	if (f == nullptr) return;
	const unsigned long long kk[2] = { key.A, key.B };
	const unsigned int n = (unsigned int)bytes;
	// one buffer, one write: a record is whole or (after a crash) a short tail that the next load drops
	std::vector<unsigned char> rec(sizeof(kk) + sizeof(n) + bytes);
	memcpy(rec.data(), kk, sizeof(kk));
	memcpy(rec.data() + sizeof(kk), &n, sizeof(n));
	if (bytes > 0) memcpy(rec.data() + sizeof(kk) + sizeof(n), data, bytes);
	fwrite(rec.data(), 1, rec.size(), f);
	fclose(f);
}

void MeshModelClass::Set_Modern_AO_Cache(const char * path)
{
	_ModernAOCachePath = (path != nullptr) ? path : "";
	_ModernAOCacheLoaded = false;
	ao_cache().clear();
	if (const char * env = getenv("GX_MESHAO_CACHE")) { if (env[0] == '0') _ModernAOCachePath.clear(); }	// dev: trace every time
}

void MeshModelClass::Set_Modern_AO(bool onoff)
{
	// dev A/B without touching the options (GX_MESH_AO=0|1)
	if (const char * env = getenv("GX_MESH_AO")) onoff = (env[0] != '0');
	_ModernAOEnabled = onoff;
}

bool MeshModelClass::Is_Modern_AO()
{
	return _ModernAOEnabled;
}

void MeshModelClass::Modern_AO_Add_Toggled_Name(const char * name)
{
	if (name == nullptr || name[0] == '\0') return;
	std::string upper(name);
	for (size_t i = 0; i < upper.size(); i++) upper[i] = (char)toupper((unsigned char)upper[i]);
	ao_toggled_names().insert(upper);
}

/*
** 0 = takes no part, 1 = occludes (itself, and others when permanent), 2 = occludes and receives
*/
int MeshModelClass::modern_ao_role(bool * cross)
{
	*cross = false;
	if (Get_Flag(ALIGNED) || Get_Flag(ORIENTED) || Get_Flag(SORT)) return 0;
	if (SortLevel != SORT_LEVEL_NONE) return 0;
	if (W3dAttributes & (W3D_MESH_FLAG_COLLISION_BOX | W3D_MESH_FLAG_SHADOW | W3D_MESH_FLAG_ALIGNED | W3D_MESH_FLAG_HIDDEN)) return 0;
	if (VertexCount < 3 || PolyCount < 1) return 0;
	if (Vertex == nullptr || Poly == nullptr || Vertex->Get_Count() != VertexCount || Poly->Get_Count() != PolyCount) return 0;
	if (UserText != nullptr && strstr(UserText->Get_Array(), "GXMODEL") != nullptr) return 0;	// rebuilt models carry baked maps

	char upper[80];
	upper[0] = '\0';
	const char * name = Get_Name();
	if (name != nullptr) {
		int n = 0;
		for (; name[n] != '\0' && n < 79; n++) upper[n] = (char)toupper((unsigned char)name[n]);
		upper[n] = '\0';
	}
	if (strstr(upper, "SKY") != nullptr) return 0;

	// every pass opaque, no secondary gradient (fixed function would add the specular vertex colour there)
	bool opaque = true;
	bool secondary = false;
	for (int pass = 0; pass < DefMatDesc->Get_Pass_Count(); pass++) {
		if (DefMatDesc->ShaderArray[pass] != nullptr) {
			ShaderClass * sa = DefMatDesc->ShaderArray[pass]->Get_Array();
			for (int i = 0; i < DefMatDesc->ShaderArray[pass]->Get_Count(); i++) {
				if (pass == 0 && !ao_shader_opaque(sa[i])) opaque = false;
				if (sa[i].Uses_Secondary_Gradient()) secondary = true;
			}
		} else {
			if (pass == 0 && !ao_shader_opaque(DefMatDesc->Shader[pass])) opaque = false;
			if (DefMatDesc->Shader[pass].Uses_Secondary_Gradient()) secondary = true;
		}
	}
	if (!opaque) return 0;

	const char * part = strchr(upper, '.');
	part = (part != nullptr) ? part + 1 : upper;
	*cross = true;
	if (ao_toggled_names().count(part) != 0) *cross = false;
	static const char * const moving[] = { "ROTOR", "BLADE", "PROP", "FAN", "MUZZLE", "FLAG", "DOOR", "RADAR", "DISH", "CRANE" };
	for (const char * m : moving) {
		if (strstr(part, m) != nullptr) { *cross = false; break; }
	}

	if (Get_Flag(SKIN)) return 1;		// the skin vertex format has no second colour
	if (secondary) return 1;
	if (DefMatDesc->Has_Color_Array(1)) return 1;
	if (AlternateMatDesc != nullptr && AlternateMatDesc->Has_Color_Array(1)) return 1;
	if (HasBeenInUse) return 1;		// already in a vertex buffer
	return 2;
}

void MeshModelClass::Modern_AO_Bake(MeshModelClass ** models, const int * bones, int count, const Matrix3D * boneTms, int boneCount, const char * name)
{
	if (!_ModernAOEnabled || count <= 0 || count > 250) return;

	bool any = false;
	for (int m = 0; m < count; m++) {
		if (models[m] != nullptr && !models[m]->ModernAOBaked) { any = true; break; }
	}
	if (!any) return;
	const std::chrono::steady_clock::time_point t0 = std::chrono::steady_clock::now();

	/*
	** Rest-pose triangles of every occluder
	*/
	std::vector<int> role(count, 0);
	std::vector<unsigned char> cross(count, 0);
	std::vector<std::vector<Vector3> > world(count);
	AOBvh bvh;
	Vector3 mn(1.0e30f, 1.0e30f, 1.0e30f), mx(-1.0e30f, -1.0e30f, -1.0e30f);
	for (int m = 0; m < count; m++) {
		MeshModelClass * mdl = models[m];
		if (mdl == nullptr) continue;
		bool cr = false;
		role[m] = mdl->modern_ao_role(&cr);
		cross[m] = cr ? 1 : 0;
		if (role[m] == 0) continue;
		const Vector3 * pos = mdl->Vertex->Get_Array();
		const TriIndex * tri = mdl->Poly->Get_Array();
		const uint16 * links = (mdl->Get_Flag(SKIN) && mdl->VertexBoneLink != nullptr) ? mdl->VertexBoneLink->Get_Array() : nullptr;
		std::vector<Vector3> & w = world[m];
		w.resize(mdl->VertexCount);
		for (int v = 0; v < mdl->VertexCount; v++) {
			int b = (links != nullptr) ? (int)links[v] : bones[m];
			if (b < 0 || b >= boneCount) b = 0;
			Matrix3D::Transform_Vector(boneTms[b], pos[v], &w[v]);
		}
		for (int t = 0; t < mdl->PolyCount; t++) {
			const int i0 = tri[t].I, i1 = tri[t].J, i2 = tri[t].K;
			if (i0 >= mdl->VertexCount || i1 >= mdl->VertexCount || i2 >= mdl->VertexCount) { role[m] = 0; break; }
			AOTri at;
			at.A = w[i0];
			at.E1 = w[i1] - w[i0];
			at.E2 = w[i2] - w[i0];
			at.Mesh = m;
			bvh.Tris.push_back(at);
			for (int k = 0; k < 3; k++) {
				const Vector3 & p = (k == 0) ? w[i0] : ((k == 1) ? w[i1] : w[i2]);
				mn.Update_Min(p);
				mx.Update_Max(p);
			}
		}
	}
	if (bvh.Tris.empty()) return;
	// meshes dropped while gathering (bad indices) must not occlude
	bvh.Tris.erase(std::remove_if(bvh.Tris.begin(), bvh.Tris.end(), [&role](const AOTri & t) { return role[t.Mesh] == 0; }), bvh.Tris.end());

	// everything the result depends on: the occluders (before the tree reorders them), their roles, who is baked
	Hash key;
	key.Add_Int(CACHE_VERSION);
	key.Add_Int('B');
	key.Add_Int(count);
	for (int m = 0; m < count; m++) {
		key.Add_Int(role[m]);
		key.Add_Int(cross[m]);
		key.Add_Int((models[m] != nullptr && !models[m]->ModernAOBaked) ? 1 : 0);
		key.Add_Int((models[m] != nullptr && role[m] != 0) ? models[m]->VertexCount : 0);
		if (models[m] != nullptr && role[m] == 2) {
			if (models[m]->VertexNorm != nullptr && models[m]->VertexNorm->Get_Count() == models[m]->VertexCount) {
				key.Add(models[m]->VertexNorm->Get_Array(), sizeof(Vector3) * models[m]->VertexCount);
			}
			key.Add(models[m]->Vertex->Get_Array(), sizeof(Vector3) * models[m]->VertexCount);
			key.Add(models[m]->Poly->Get_Array(), sizeof(TriIndex) * models[m]->PolyCount);
		}
	}
	for (size_t i = 0; i < bvh.Tris.size(); i++) {
		key.Add(&bvh.Tris[i].A, sizeof(Vector3));
		key.Add(&bvh.Tris[i].E1, sizeof(Vector3));
		key.Add(&bvh.Tris[i].E2, sizeof(Vector3));
		key.Add_Int(bvh.Tris[i].Mesh);
	}
	std::vector<unsigned char> cached;
	bool hit = Cache_Find(key, cached);
	if (hit) {
		size_t need = 0;
		for (int m = 0; m < count; m++) {
			if (models[m] != nullptr && !models[m]->ModernAOBaked && role[m] == 2) need += (size_t)models[m]->VertexCount;
		}
		if (need != cached.size()) hit = false;
	}
	std::vector<unsigned char> fresh;
	size_t cachedAt = 0;
	if (!hit) bvh.Build();

	const float radius = 0.5f * (mx - mn).Length();
	const float maxDist = Max_Distance(radius);
	const float groundWeight = 0.6f;

	int bakedVerts = 0;
	long long rays = 0;
	for (int m = 0; m < count; m++) {
		MeshModelClass * mdl = models[m];
		if (mdl == nullptr || mdl->ModernAOBaked) continue;
		mdl->ModernAOBaked = true;
		if (role[m] != 2) continue;
		const int vcount = mdl->VertexCount;
		if (hit) {
			unsigned * dstc = mdl->DefMatDesc->Get_Color_Array(1, true);
			if (dstc != nullptr) {
				for (int v = 0; v < vcount; v++) {
					const unsigned b = cached[cachedAt + v];
					dstc[v] = 0xFF000000u | (b << 16) | (b << 8) | b;
				}
			}
			cachedAt += (size_t)vcount;
			bakedVerts += vcount;
			continue;
		}
		const int pcount = mdl->PolyCount;
		const TriIndex * tri = mdl->Poly->Get_Array();
		const Vector3 * local = mdl->Vertex->Get_Array();
		const Vector3 * nrm = (mdl->VertexNorm != nullptr && mdl->VertexNorm->Get_Count() == vcount) ? mdl->VertexNorm->Get_Array() : nullptr;
		const std::vector<Vector3> & w = world[m];

		// vertices at one spot with the same normal (uv seams) share one value
		std::vector<int> group(vcount);
		int groups = 0;
		{
			std::unordered_map<AOPosKey, std::vector<int>, AOPosHash> spots;
			spots.reserve(vcount * 2);
			for (int v = 0; v < vcount; v++) {
				const AOPosKey k = { ao_float_bits(local[v].X), ao_float_bits(local[v].Y), ao_float_bits(local[v].Z) };
				std::vector<int> & list = spots[k];
				int g = -1;
				for (size_t i = 0; i < list.size() && g < 0; i++) {
					if (nrm == nullptr || Vector3::Dot_Product(nrm[list[i]], nrm[v]) > 0.99f) g = group[list[i]];
				}
				if (g < 0) { g = groups++; list.push_back(v); }
				group[v] = g;
			}
		}
		std::vector<int> incident(groups, 0);
		for (int t = 0; t < pcount; t++) {
			incident[group[tri[t].I]]++;
			incident[group[tri[t].J]]++;
			incident[group[tri[t].K]]++;
		}
		std::vector<float> occ(groups, 0.0f);
		std::vector<float> wsum(groups, 0.0f);
		std::vector<int> seen(groups, 0);

		for (int t = 0; t < pcount; t++) {
			const int idx[3] = { tri[t].I, tri[t].J, tri[t].K };
			Vector3 fn;
			Vector3::Cross_Product(w[idx[1]] - w[idx[0]], w[idx[2]] - w[idx[0]], &fn);
			const float fl = fn.Length();
			if (fl < 1.0e-7f) continue;
			fn *= 1.0f / fl;
			const Vector3 centroid = (w[idx[0]] + w[idx[1]] + w[idx[2]]) * (1.0f / 3.0f);
			for (int c = 0; c < 3; c++) {
				const int g = group[idx[c]];
				int n = 32 / (incident[g] > 0 ? incident[g] : 1);
				if (n < 4) n = 4;
				if (n > AO_DIRS) n = AO_DIRS;
				const int step = AO_DIRS / n;
				const int first = seen[g] % step;
				seen[g]++;
				float wgt = 0.0f;
				occ[g] += Occlusion(bvh, Origin(w[idx[c]], centroid, fn, maxDist), fn, maxDist, m, cross.data(), true, groundWeight, first, step, &wgt);
				wsum[g] += wgt;
				rays += (long long)wgt;
			}
		}

		unsigned * dst = mdl->DefMatDesc->Get_Color_Array(1, true);
		for (int v = 0; v < vcount; v++) {
			const int g = group[v];
			float ao = (wsum[g] > 0.0f) ? 1.0f - occ[g] / wsum[g] : 1.0f;
			if (ao < 0.0f) ao = 0.0f;
			if (ao > 1.0f) ao = 1.0f;
			const unsigned b = (unsigned)(ao * 255.0f + 0.5f);
			if (dst != nullptr) dst[v] = 0xFF000000u | (b << 16) | (b << 8) | b;
			fresh.push_back((unsigned char)b);
		}
		bakedVerts += vcount;
	}
	if (!hit) Cache_Store(key, fresh.data(), fresh.size());

	static int debug = -1;
	if (debug < 0) {
		const char * env = getenv("GX_MESHAO_DEBUG");
		debug = (env != nullptr && env[0] == '1') ? 1 : 0;
	}
	if (debug) {
		static double totalMs = 0.0;
		static long long totalRays = 0;
		static int totalModels = 0;
		const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
		totalMs += ms;
		totalRays += rays;
		totalModels++;
		fprintf(stderr, "GX_MESHAO %s meshes %d tris %d verts %d rays %lld %.2f ms%s (total %d models %lld rays %.1f ms)\n", name ? name : "?", count, (int)bvh.Tris.size(), bakedVerts, rays, ms, hit ? " cached" : "", totalModels, totalRays, totalMs);
	}
}
