/*
**	Command & Conquer Generals Zero Hour(tm)
**	Copyright 2026 TheSuperHackers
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

// GeneralsX @feature dhaap 10/12/2026 ModernGroundCover: see W3DGroundCover.h.

#include "W3DDevice/GameClient/W3DGroundCover.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <algorithm>
#include <chrono>
#include <map>
#include <string>
#include <vector>

#include "Common/GameType.h"
#include "Common/GlobalData.h"
#include "Common/Geometry.h"
#include "Common/KindOf.h"
#include "Common/MapObject.h"
#include "Common/FileSystem.h"
#include "Common/file.h"
#include "GameClient/Drawable.h"
#include "GameClient/GameClient.h"
#include "GameClient/TerrainRoads.h"
#include "GameLogic/Object.h"
#include "GameLogic/TerrainLogic.h"
#include "W3DDevice/GameClient/BaseHeightMap.h"
#include "W3DDevice/GameClient/TileData.h"
#include "W3DDevice/GameClient/W3DShaderBytecode.h"
#include "W3DDevice/GameClient/W3DShroud.h"
#include "W3DDevice/GameClient/W3DTreeBuffer.h"
#include "W3DDevice/GameClient/W3DWeather.h"
#include "W3DDevice/GameClient/WorldHeightMap.h"
#include "WW3D2/camera.h"
#include "WW3D2/ww3d.h"
#include "WW3D2/d3d9bridge.h"
#include "WW3D2/dx8wrapper.h"
#include "WW3D2/Renderer.h"
#include "WW3D2/shader.h"
#include "WW3D2/shaderprogram.h"
#include "WW3D2/sunshadowmap.h"
#include "WW3D2/texture.h"
#include "WW3D2/ww3d.h"
#include "WWMath/aabox.h"

namespace
{

// ---------------------------------------------------------------------------------------------------------------------
// Kinds and tuning
// ---------------------------------------------------------------------------------------------------------------------
enum Kind { K_GRASS, K_SCRUB, K_PEBBLES, K_ROCK, K_TWIGS, K_COUNT };

constexpr Int CHUNK = 16;
constexpr Int MAX_INST_PER_KIND = 32768;
constexpr Int MASK_RES = 2;	// sub-cells per cell axis of the clear masks

struct KindInfo
{
	const char *name;
	float scaleMin, scaleMax;	// world units per local unit
	float minNz;				// flattest allowed terrain normal z (slope limit)
	float sink;					// sinks into the ground by this fraction of the scale per unit of slope
};

const KindInfo s_kind[K_COUNT] = {
	{ "grass",   2.6f, 6.4f, 0.82f, 0.30f },
	{ "scrub",   2.8f, 5.0f, 0.80f, 0.35f },
	{ "pebbles", 2.0f, 3.2f, 0.70f, 0.20f },
	{ "rock",    1.6f, 3.2f, 0.70f, 0.45f },
	{ "twigs",   3.5f, 5.5f, 0.80f, 0.10f },
};

// Ground cover per terrain material set (instances per height map cell for each kind) and dryness of the grass
// (0 = green, 1 = straw).
enum Profile { P_NONE, P_GRASS, P_GRASSDIRT, P_DIRT, P_GRAVEL, P_SAND, P_SANDRIPPLE, P_ROCK, P_COUNT };

struct ProfileInfo
{
	float dens[K_COUNT];
	float dryness;
};

const ProfileInfo s_profile[P_COUNT] = {
	//            grass  scrub  pebbl  rock   twigs   dry
	/* none */  { { 0.0f,  0.0f,  0.0f,  0.0f,  0.0f }, 0.0f },
	/* grass */ { { 6.0f,  0.45f, 0.40f, 0.08f, 0.15f }, 0.15f },
	/* grdirt */{ { 4.0f,  0.45f, 0.90f, 0.15f, 0.30f }, 0.45f },
	/* dirt */  { { 1.8f,  0.50f, 1.70f, 0.30f, 0.80f }, 0.80f },
	/* gravel */{ { 0.6f,  0.10f, 3.00f, 0.40f, 0.30f }, 0.85f },
	/* sand */  { { 0.80f, 0.50f, 1.00f, 0.15f, 0.60f }, 1.00f },
	/* ripple */{ { 0.30f, 0.15f, 0.25f, 0.05f, 0.25f }, 1.00f },
	/* rock */  { { 0.8f,  0.10f, 2.40f, 0.80f, 0.20f }, 0.85f },
};

Profile profileForSet(const std::string &set)
{
	if (set == "grass") return P_GRASS;
	if (set == "grassdirt") return P_GRASSDIRT;
	if (set == "dirt") return P_DIRT;
	if (set == "gravel") return P_GRAVEL;
	if (set == "sand") return P_SAND;
	if (set == "sandripple") return P_SANDRIPPLE;
	if (set == "rock") return P_ROCK;
	return P_NONE;	// asphalt, concrete, cobble, snow, roads
}

// Without the terrain material table: guess from the texture class name.
Profile profileForName(const std::string &n)
{
	if (n.find("snow") != std::string::npos || n.find("asphalt") != std::string::npos ||
		n.find("concrete") != std::string::npos || n.find("cobble") != std::string::npos || n.find("road") != std::string::npos ||
		n.find("sidewalk") != std::string::npos || n.find("water") != std::string::npos)
		return P_NONE;
	if (n.find("cliff") != std::string::npos || n.find("rock") != std::string::npos) return P_ROCK;
	if (n.find("grass") != std::string::npos) return P_GRASSDIRT;
	if (n.find("gravel") != std::string::npos) return P_GRAVEL;
	if (n.find("dirt") != std::string::npos || n.find("mud") != std::string::npos || n.find("soil") != std::string::npos) return P_DIRT;
	if (n.find("sand") != std::string::npos || n.find("desert") != std::string::npos || n.find("dune") != std::string::npos) return P_SAND;
	return P_NONE;
}

struct Tune
{
	float density = 0.55f;	// global density multiplier (cost follows covered screen area: fewer, larger pieces read better)
	float d0 = 450.0f;		// full density up to this camera distance
	float d1 = 900.0f;		// density falls to 25 % here, then fades out over 15 %
	float size = 1.4f;		// global size multiplier
	float sway = 6.0f;		// grass sway gain over the tree sway
	float flutter = 0.6f;
	float wrap = 0.45f;		// foliage wrap lighting
	float trans = 0.35f;	// foliage back-light transmission
	// GeneralsX @feature dhaap 28/12/2026 ModernCoverGrounding (GX_COVERGROUND=sun,shade,length,tint)
	float shadeSun = 0.45f;		// light the cast shadow takes away in the sun (linear light; x sun visibility)
	float shadeAmb = 0.30f;		// light the contact occlusion takes away at the footprint, sun or shade
	float shadeLen = 2.2f;		// longest lean of the shade away from the sun, in object heights
	float groundTint = 0.7f;	// how far the foot of a stone / plant takes the colour of the ground under it
};
Tune s_tune;
Bool s_tuneRead = FALSE;
Bool s_log = FALSE;
UnsignedInt s_kindMask = 0xFFu;	// GX_GROUNDCOVER_KINDS (debug / cost split): bit per kind

void readTune()
{
	if (s_tuneRead)
		return;
	s_tuneRead = TRUE;
	s_log = getenv("GX_GROUNDCOVER_LOG") != nullptr;
	if (const char *km = getenv("GX_GROUNDCOVER_KINDS"))
		s_kindMask = (UnsignedInt)strtoul(km, nullptr, 0);
	if (const char *env = getenv("GX_GROUNDCOVER"))
	{
		float v[8] = { s_tune.density, s_tune.d0, s_tune.d1, s_tune.size, s_tune.sway, s_tune.flutter, s_tune.wrap, s_tune.trans };
		sscanf(env, "%f,%f,%f,%f,%f,%f,%f,%f", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &v[6], &v[7]);
		s_tune.density = v[0]; s_tune.d0 = v[1]; s_tune.d1 = std::max(v[2], v[1] + 1.0f); s_tune.size = v[3];
		s_tune.sway = v[4]; s_tune.flutter = v[5]; s_tune.wrap = v[6]; s_tune.trans = v[7];
	}
	if (const char *env = getenv("GX_COVERGROUND"))
		sscanf(env, "%f,%f,%f,%f", &s_tune.shadeSun, &s_tune.shadeAmb, &s_tune.shadeLen, &s_tune.groundTint);
}

// ---------------------------------------------------------------------------------------------------------------------
// Hashing / random
// ---------------------------------------------------------------------------------------------------------------------
inline UnsignedInt hash4(UnsignedInt a, UnsignedInt b, UnsignedInt c, UnsignedInt d)
{
	UnsignedInt h = 0x9E3779B9u ^ (a * 0x85EBCA6Bu);
	h ^= b * 0xC2B2AE35u; h = (h << 13) | (h >> 19); h *= 0x27D4EB2Fu;
	h ^= c * 0x165667B1u; h = (h << 17) | (h >> 15); h *= 0x85EBCA77u;
	h ^= d * 0x9E3779B1u;
	h ^= h >> 16; h *= 0x7FEB352Du; h ^= h >> 15; h *= 0x846CA68Bu; h ^= h >> 16;
	return h;
}
inline float unit(UnsignedInt h) { return (float)(h >> 8) * (1.0f / 16777216.0f); }

struct Rng
{
	UnsignedInt s;
	explicit Rng(UnsignedInt seed) : s(seed ? seed : 1u) {}
	float next() { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return unit(s * 0x9E3779B1u); }
	float range(float a, float b) { return a + (b - a) * next(); }
};

// Smooth value noise on a lattice of `cell` world units, 0..1
float valueNoise(float x, float y, float cell, UnsignedInt seed)
{
	const float fx = x / cell, fy = y / cell;
	const int ix = (int)floorf(fx), iy = (int)floorf(fy);
	float tx = fx - ix, ty = fy - iy;
	tx = tx * tx * (3.0f - 2.0f * tx);
	ty = ty * ty * (3.0f - 2.0f * ty);
	const float a = unit(hash4(ix, iy, seed, 7)), b = unit(hash4(ix + 1, iy, seed, 7));
	const float c = unit(hash4(ix, iy + 1, seed, 7)), d = unit(hash4(ix + 1, iy + 1, seed, 7));
	return (a + (b - a) * tx) + ((c + (d - c) * tx) - (a + (b - a) * tx)) * ty;
}

// ---------------------------------------------------------------------------------------------------------------------
// Procedural meshes (local units, z up, origin on the ground)
// ---------------------------------------------------------------------------------------------------------------------
struct MeshVtx
{
	float px, py, pz;
	float nx, ny, nz;
	DWORD color;	// rgb = albedo multiplier / 2, a = ambient occlusion
	float sway, hard;
};

struct MeshBuilder
{
	std::vector<MeshVtx> v;
	std::vector<UnsignedShort> idx;

	void vert(float x, float y, float z, float nx, float ny, float nz, float mul, float ao, float sway, float hard)
	{
		const float l = sqrtf(nx * nx + ny * ny + nz * nz);
		if (l > 1e-6f) { nx /= l; ny /= l; nz /= l; }
		const int m = std::min(255, std::max(0, (int)(mul * 0.5f * 255.0f + 0.5f)));
		const int a = std::min(255, std::max(0, (int)(ao * 255.0f + 0.5f)));
		MeshVtx o = { x, y, z, nx, ny, nz, (DWORD)((a << 24) | (m << 16) | (m << 8) | m), sway, hard };
		v.push_back(o);
	}
	void tri(int a, int b, int c) { idx.push_back((UnsignedShort)a); idx.push_back((UnsignedShort)b); idx.push_back((UnsignedShort)c); }
};

// A cluster of tapered, curving blades. Normals lean up (grass is shaded like the ground it covers, not like flat
// cards); AO darkens the roots.
void buildTuft(MeshBuilder &m, Rng &r, int blades, float spread, float hMin, float hMax, float wBase, float leanMax)
{
	for (int b = 0; b < blades; ++b)
	{
		const float a = r.range(0.0f, 6.2831853f);
		const float rad = spread * sqrtf(r.next());
		const float bx = cosf(a) * rad, by = sinf(a) * rad;
		const float la = a + r.range(-0.7f, 0.7f);	// lean mostly outwards
		const float ldx = cosf(la), ldy = sinf(la);
		const float lean = r.range(0.15f, leanMax);
		const float h = r.range(hMin, hMax) * (1.0f - 0.35f * rad / std::max(spread, 1e-3f));	// shorter at the edge
		const float w = wBase * r.range(0.75f, 1.25f);
		const float face = r.range(0.0f, 6.2831853f);	// blade plane orientation
		const float wx = cosf(face), wy = sinf(face);	// width direction
		const float pnx = -wy, pny = wx;				// plane normal (horizontal)
		const float mul = r.range(0.85f, 1.15f);
		const int base = (int)m.v.size();
		const int SEG = 2;	// 3 triangles per blade: a tuft is only a few pixels tall at RTS camera height
		for (int s = 0; s <= SEG; ++s)
		{
			const float t = (float)s / SEG;
			const float cx = bx + ldx * lean * h * t * t;
			const float cy = by + ldy * lean * h * t * t;
			const float cz = h * t * (1.0f - 0.25f * lean * t);
			const float hw = 0.5f * w * powf(1.0f - t, 0.9f);
			const float nx = pnx * 0.35f + ldx * 0.25f, ny = pny * 0.35f + ldy * 0.25f, nz = 0.75f;
			const float ao = 0.30f + 0.70f * powf(t, 0.7f);
			const float tipMul = mul * (0.9f + 0.25f * t);
			if (s < SEG)
			{
				m.vert(cx - wx * hw, cy - wy * hw, cz, nx, ny, nz, tipMul, ao, t, 0.0f);
				m.vert(cx + wx * hw, cy + wy * hw, cz, nx, ny, nz, tipMul, ao, t, 0.0f);
			}
			else
				m.vert(cx, cy, cz, nx, ny, nz, tipMul, ao, t, 0.0f);
		}
		for (int s = 0; s < SEG - 1; ++s)
		{
			const int i0 = base + s * 2;
			m.tri(i0, i0 + 1, i0 + 3);
			m.tri(i0, i0 + 3, i0 + 2);
		}
		const int i0 = base + (SEG - 1) * 2;
		m.tri(i0, i0 + 1, i0 + 2);
	}
}

// Icosphere (subdiv 0 / 1 / 2), displaced by a smooth random field, squashed and sunk into the ground.
void buildRock(MeshBuilder &m, Rng &r, int subdiv, float cx, float cy, float radius, float squash, float bumpy, float sinkFrac,
	float mul, float sway, float hard, bool faceted = false)
{
	const float t = 1.6180340f;
	std::vector<float> p = { -1, t, 0, 1, t, 0, -1, -t, 0, 1, -t, 0, 0, -1, t, 0, 1, t, 0, -1, -t, 0, 1, -t, t, 0, -1, t, 0, 1, -t, 0, -1, -t, 0, 1 };
	std::vector<int> f = { 0, 11, 5, 0, 5, 1, 0, 1, 7, 0, 7, 10, 0, 10, 11, 1, 5, 9, 5, 11, 4, 11, 10, 2, 10, 7, 6, 7, 1, 8,
		3, 9, 4, 3, 4, 2, 3, 2, 6, 3, 6, 8, 3, 8, 9, 4, 9, 5, 2, 4, 11, 6, 2, 10, 8, 6, 7, 9, 8, 1 };
	for (int s = 0; s < subdiv; ++s)
	{
		std::map<long long, int> mid;
		auto midpoint = [&](int a, int b) -> int {
			const long long key = a < b ? ((long long)a << 32) | b : ((long long)b << 32) | a;
			auto it = mid.find(key);
			if (it != mid.end()) return it->second;
			const int n = (int)(p.size() / 3);
			p.push_back(0.5f * (p[a * 3] + p[b * 3]));
			p.push_back(0.5f * (p[a * 3 + 1] + p[b * 3 + 1]));
			p.push_back(0.5f * (p[a * 3 + 2] + p[b * 3 + 2]));
			mid[key] = n;
			return n;
		};
		std::vector<int> nf;
		for (size_t i = 0; i < f.size(); i += 3)
		{
			const int a = f[i], b = f[i + 1], c = f[i + 2];
			const int ab = midpoint(a, b), bc = midpoint(b, c), ca = midpoint(c, a);
			const int tris[12] = { a, ab, ca, b, bc, ab, c, ca, bc, ab, bc, ca };
			nf.insert(nf.end(), tris, tris + 12);
		}
		f.swap(nf);
	}
	const int n = (int)(p.size() / 3);
	// random low-order field: a few random directional lobes
	float lobe[5][4];
	for (int l = 0; l < 5; ++l)
	{
		const float z = r.range(-1.0f, 1.0f), a = r.range(0.0f, 6.2831853f), s = sqrtf(1.0f - z * z);
		lobe[l][0] = s * cosf(a); lobe[l][1] = s * sinf(a); lobe[l][2] = z; lobe[l][3] = r.range(-1.0f, 1.0f);
	}
	const float sx = r.range(0.8f, 1.2f), sy = r.range(0.7f, 1.0f);
	std::vector<float> q(n * 3);
	for (int i = 0; i < n; ++i)
	{
		float x = p[i * 3], y = p[i * 3 + 1], z = p[i * 3 + 2];
		const float l = sqrtf(x * x + y * y + z * z);
		x /= l; y /= l; z /= l;
		float d = 1.0f;
		for (int k = 0; k < 5; ++k)
		{
			const float dd = x * lobe[k][0] + y * lobe[k][1] + z * lobe[k][2];
			d += bumpy * lobe[k][3] * dd * dd * dd;
		}
		d += bumpy * 0.35f * (unit(hash4(i, subdiv, (UnsignedInt)(radius * 1000.0f), 3)) - 0.5f);	// facet noise
		q[i * 3] = cx + x * d * radius * sx;
		q[i * 3 + 1] = cy + y * d * radius * sy;
		q[i * 3 + 2] = (z * d * squash - sinkFrac) * radius;
	}
	// smooth normals from the faces
	std::vector<float> nr(n * 3, 0.0f);
	for (size_t i = 0; i < f.size(); i += 3)
	{
		const float *a = &q[f[i] * 3], *b = &q[f[i + 1] * 3], *c = &q[f[i + 2] * 3];
		const float ux = b[0] - a[0], uy = b[1] - a[1], uz = b[2] - a[2];
		const float vx = c[0] - a[0], vy = c[1] - a[1], vz = c[2] - a[2];
		const float fx = uy * vz - uz * vy, fy = uz * vx - ux * vz, fz = ux * vy - uy * vx;
		for (int k = 0; k < 3; ++k) { nr[f[i + k] * 3] += fx; nr[f[i + k] * 3 + 1] += fy; nr[f[i + k] * 3 + 2] += fz; }
	}
	const int base = (int)m.v.size();
	std::vector<float> vmul(n), vao(n);
	for (int i = 0; i < n; ++i)
	{
		const float h = (q[i * 3 + 2] / radius + sinkFrac) / (squash + 1e-3f);	// 0 at the bottom .. ~2 at the top
		vao[i] = std::min(1.0f, 0.45f + 0.55f * std::max(0.0f, h));	// darker contact at the ground line
		vmul[i] = mul * r.range(0.93f, 1.07f);
	}
	// faces that are (almost) all below ground level are skipped: the RTS camera never sees under a stone or a bush, and
	// small triangles are what this feature pays for (raster-bound, not shader-bound)
	const float buryZ = -0.12f * radius;
	if (!faceted)
	{
		for (int i = 0; i < n; ++i)
			m.vert(q[i * 3], q[i * 3 + 1], q[i * 3 + 2], nr[i * 3], nr[i * 3 + 1], nr[i * 3 + 2], vmul[i], vao[i], sway, hard);
		// icosahedron faces wind clockwise seen from outside with this table: flip to keep normals outwards
		for (size_t i = 0; i < f.size(); i += 3)
		{
			if (q[f[i] * 3 + 2] < buryZ && q[f[i + 1] * 3 + 2] < buryZ && q[f[i + 2] * 3 + 2] < buryZ)
				continue;
			m.tri(base + f[i], base + f[i + 2], base + f[i + 1]);
		}
	}
	else
	{
		// stones: flat facets (own vertices per face) read as chipped rock, smooth normals read as clay lumps; each facet
		// gets its own small brightness jitter (weathering)
		for (size_t i = 0; i < f.size(); i += 3)
		{
			const int ia = f[i], ib = f[i + 2], ic = f[i + 1];
			if (q[ia * 3 + 2] < buryZ && q[ib * 3 + 2] < buryZ && q[ic * 3 + 2] < buryZ)
				continue;
			const float *a = &q[ia * 3], *b = &q[ib * 3], *c = &q[ic * 3];
			const float ux = b[0] - a[0], uy = b[1] - a[1], uz = b[2] - a[2];
			const float vx = c[0] - a[0], vy = c[1] - a[1], vz = c[2] - a[2];
			float fx = uy * vz - uz * vy, fy = uz * vx - ux * vz, fz = ux * vy - uy * vx;
			// keep a little of the smooth normal so facets do not flicker between lit / unlit at grazing sun
			const float sx = nr[ia * 3] + nr[ib * 3] + nr[ic * 3], sy = nr[ia * 3 + 1] + nr[ib * 3 + 1] + nr[ic * 3 + 1];
			const float sz = nr[ia * 3 + 2] + nr[ib * 3 + 2] + nr[ic * 3 + 2];
			const float fl = sqrtf(fx * fx + fy * fy + fz * fz) + 1e-9f, sl = sqrtf(sx * sx + sy * sy + sz * sz) + 1e-9f;
			const float sgn = (fx * sx + fy * sy + fz * sz) < 0.0f ? -1.0f : 1.0f;
			fx = 0.8f * sgn * fx / fl + 0.2f * sx / sl; fy = 0.8f * sgn * fy / fl + 0.2f * sy / sl; fz = 0.8f * sgn * fz / fl + 0.2f * sz / sl;
			const float jit = r.range(0.80f, 1.12f);
			const int v0 = (int)m.v.size();
			const int id[3] = { ia, ib, ic };
			for (int k = 0; k < 3; ++k)
				m.vert(q[id[k] * 3], q[id[k] * 3 + 1], q[id[k] * 3 + 2], fx, fy, fz, vmul[id[k]] * jit, vao[id[k]], sway, hard);
			m.tri(v0, v0 + 1, v0 + 2);
		}
	}
	// fix normal direction (cross product above used a,b,c order): point outwards from the centre
	for (int i = base; i < (int)m.v.size(); ++i)
	{
		MeshVtx &vx = m.v[i];
		const float ox = vx.px - cx, oy = vx.py - cy, oz = vx.pz + sinkFrac * radius;
		if (vx.nx * ox + vx.ny * oy + vx.nz * oz < 0.0f) { vx.nx = -vx.nx; vx.ny = -vx.ny; vx.nz = -vx.nz; }
	}
}

// A thin, slightly bent triangular-prism stick lying on the ground.
void buildTwig(MeshBuilder &m, Rng &r, float cx, float cy, float len, float rad, float mul)
{
	const float a = r.range(0.0f, 6.2831853f);
	const float dx = cosf(a), dy = sinf(a);
	const float bend = r.range(-0.15f, 0.15f);
	const int SEG = 2;
	const int base = (int)m.v.size();
	for (int s = 0; s <= SEG; ++s)
	{
		const float t = (float)s / SEG - 0.5f;
		const float px = cx + dx * len * t - dy * bend * len * (0.25f - t * t);
		const float py = cy + dy * len * t + dx * bend * len * (0.25f - t * t);
		const float pz = rad * 0.6f + 0.05f * len * (0.25f - t * t);
		const float rr = rad * (1.0f - 0.4f * (t + 0.5f));
		for (int k = 0; k < 3; ++k)
		{
			const float ang = k * 2.0943951f + 1.5707963f;
			const float ox = -dy * cosf(ang), oy = dx * cosf(ang), oz = sinf(ang);
			m.vert(px + ox * rr, py + oy * rr, pz + oz * rr, ox, oy, oz, mul, 0.55f + 0.35f * std::max(0.0f, oz), 0.0f, 1.0f);
		}
	}
	for (int s = 0; s < SEG; ++s)
		for (int k = 0; k < 3; ++k)
		{
			if (k == 1)
				continue;	// bottom face (vertices 1 and 2 lie below the axis) rests on the ground
			const int a0 = base + s * 3 + k, a1 = base + s * 3 + (k + 1) % 3;
			m.tri(a0, a1, a1 + 3);
			m.tri(a0, a1 + 3, a0 + 3);
		}
}

// GeneralsX @feature dhaap 28/12/2026 ModernCoverGrounding: footprint of one stone / plant of a kind mesh (local units)
struct Blob
{
	float x, y, radius, height;
	float occlusion, cast;	// strength of the contact occlusion / of the cast shadow, 0..1
};

void buildKindMesh(int kind, MeshBuilder &m, std::vector<Blob> *blobs = nullptr)
{
	Rng r(0xC0FFEEu + kind * 7919u);
	std::vector<Blob> none;
	std::vector<Blob> &bl = blobs != nullptr ? *blobs : none;
	switch (kind)
	{
	case K_GRASS:
		buildTuft(m, r, 5, 0.38f, 0.42f, 0.72f, 0.19f, 0.55f);
		bl.push_back({ 0.0f, 0.0f, 0.30f, 0.30f, 0.35f, 0.0f });	// thin blades: a faint shade at the roots, no cast shadow
		break;
	case K_SCRUB:
		bl.push_back({ 0.04f, 0.10f, 0.50f, 0.42f, 0.7f, 0.6f });
		// low woody shrub: a few leafy blobs on a short tuft of stiff stems
		buildRock(m, r, 0, 0.00f, 0.00f, 0.42f, 0.60f, 0.35f, 0.0f, 0.95f, 0.55f, 0.0f);
		buildRock(m, r, 0, 0.30f, 0.12f, 0.30f, 0.65f, 0.30f, 0.0f, 1.05f, 0.45f, 0.0f);
		buildRock(m, r, 0, -0.22f, 0.25f, 0.28f, 0.65f, 0.30f, 0.0f, 0.90f, 0.40f, 0.0f);
		buildTuft(m, r, 3, 0.35f, 0.35f, 0.6f, 0.08f, 0.4f);
		break;
	case K_PEBBLES:
		for (int i = 0; i < 4; ++i)
		{
			const float a = r.range(0.0f, 6.2831853f), d = 0.55f * sqrtf(r.next());
			const float rad = r.range(0.10f, 0.22f), squash = r.range(0.45f, 0.7f);
			buildRock(m, r, 0, cosf(a) * d, sinf(a) * d, rad, squash, 0.30f, 0.25f,
				r.range(0.85f, 1.15f), 0.0f, 1.0f, true);
			bl.push_back({ cosf(a) * d, sinf(a) * d, rad, rad * squash * 1.5f, 0.8f, 0.8f });
		}
		break;
	case K_ROCK:
		buildRock(m, r, 1, 0.0f, 0.0f, 0.55f, 0.62f, 0.45f, 0.30f, 1.0f, 0.0f, 1.0f, true);
		buildRock(m, r, 0, 0.55f, 0.20f, 0.14f, 0.6f, 0.30f, 0.25f, 0.95f, 0.0f, 1.0f, true);
		bl.push_back({ 0.0f, 0.0f, 0.55f, 0.55f * 0.62f * 1.4f, 1.0f, 1.0f });
		bl.push_back({ 0.55f, 0.20f, 0.14f, 0.14f * 0.6f * 1.5f, 0.8f, 0.8f });
		break;
	case K_TWIGS:
		for (int i = 0; i < 4; ++i)
		{
			const float a = r.range(0.0f, 6.2831853f), d = 0.4f * sqrtf(r.next());
			buildTwig(m, r, cosf(a) * d, sinf(a) * d, r.range(0.35f, 0.7f), r.range(0.025f, 0.04f), r.range(0.9f, 1.1f));
		}
		break;
	}
}

// GeneralsX @feature dhaap 28/12/2026 ModernCoverGrounding: the shade mesh of a kind (GroundCoverShadeVS). Per blob two
// discs on the ground: the contact occlusion (tight around the footprint, stays in place) and the cast shadow (the
// footprint, whose far side the vertex shader pulls away from the sun by the object's shadow length).
// Vertex: position xy, normal xy = outward direction (0 at the centre), normal z = object height, colour a = shade,
// "hard" = 1 for the cast shadow / 0 for the occlusion disc.
void buildShadeMesh(const std::vector<Blob> &blobs, MeshBuilder &m)
{
	const int SEG = 10;
	for (const Blob &b : blobs)
		for (int part = 0; part < 2; ++part)
		{
			const float rIn = b.radius * (part == 0 ? 0.90f : 0.72f), rOut = b.radius * (part == 0 ? 1.45f : 1.08f);
			const float strength = part == 0 ? b.occlusion : b.cast;
			if (strength <= 0.0f)
				continue;
			const DWORD full = (DWORD)(((int)(strength * 255.0f + 0.5f)) << 24);
			const float cast = (float)part;
			const int base = (int)m.v.size();
			MeshVtx c = { b.x, b.y, 0.0f, 0.0f, 0.0f, b.height, full, 0.0f, cast };
			m.v.push_back(c);
			for (int ring = 0; ring < 2; ++ring)
				for (int k = 0; k < SEG; ++k)
				{
					const float a = k * 6.2831853f / SEG;
					const float rr = ring == 0 ? rIn : rOut;
					MeshVtx v = { b.x + cosf(a) * rr, b.y + sinf(a) * rr, 0.0f, cosf(a), sinf(a), b.height, ring == 0 ? full : 0u, 0.0f, cast };
					m.v.push_back(v);
				}
			for (int k = 0; k < SEG; ++k)
			{
				const int k1 = (k + 1) % SEG;
				m.tri(base, base + 1 + k, base + 1 + k1);
				m.tri(base + 1 + k, base + 1 + SEG + k, base + 1 + SEG + k1);
				m.tri(base + 1 + k, base + 1 + SEG + k1, base + 1 + k1);
			}
		}
}

// ---------------------------------------------------------------------------------------------------------------------
// Placement data
// ---------------------------------------------------------------------------------------------------------------------
struct Inst	// stream 1 element (44 bytes): TEXCOORD1 float3, COLOR1 d3dcolor, TEXCOORD2 float4, TEXCOORD3 float3
{
	float x, y, z;
	DWORD tint;
	float scale, cs, sn, phase;
	// GeneralsX @feature dhaap 28/12/2026 ModernCoverGrounding: terrain normal xy at the instance (shade discs lie on
	// the tangent plane) and the ground colour under it, 5 bits per channel as r * 1024 + g * 32 + b
	float nx, ny, ground;
};

struct Stored
{
	Inst inst;
	float rank;		// density LOD rank (stable per instance)
	Int mask;		// index into the clear mask
};

struct Chunk
{
	std::vector<Stored> kind[K_COUNT];
	AABoxClass box;
};

struct State
{
	WorldHeightMap *map = nullptr;
	Int w = 0, h = 0;	// cells
	Int border = 0;
	Int chunksX = 0, chunksY = 0;
	std::vector<Chunk> chunks;
	Int maskW = 0, maskH = 0;
	std::vector<UnsignedByte> staticMask;	// 1 = road
	std::vector<UnsignedByte> objectMask;	// 1 = structure / immobile footprint
	UnsignedInt objectMaskTime = 0;
	Bool objectMaskValid = FALSE;
	struct Burn { Real x, y, radius; };
	std::vector<Burn> burns;	// see burnOff()
	Bool built = FALSE;
	Bool failed = FALSE;

	// device resources
	IDirect3DVertexBuffer8 *meshVB = nullptr;
	IDirect3DIndexBuffer8 *meshIB = nullptr;
	IDirect3DVertexBuffer8 *instVB[K_COUNT] = {};
	Int meshBase[K_COUNT] = {}, meshVerts[K_COUNT] = {}, meshStart[K_COUNT] = {}, meshTris[K_COUNT] = {};
	Int shadeBase[K_COUNT] = {}, shadeVerts[K_COUNT] = {}, shadeStart[K_COUNT] = {}, shadeTris[K_COUNT] = {};	// ModernCoverGrounding
	UnsignedInt frame = 0;
};
State s;

ShaderProgramClass *s_programs[8] = {};	// [gbuf * 4 + hdr * 2 + shadow]

const DWORD s_decl[] = {
	D3DVSD_STREAM(0),
	D3DVSD_REG(D3DVSDE_POSITION, D3DVSDT_FLOAT3),
	D3DVSD_REG(D3DVSDE_NORMAL, D3DVSDT_FLOAT3),
	D3DVSD_REG(D3DVSDE_DIFFUSE, D3DVSDT_D3DCOLOR),
	D3DVSD_REG(D3DVSDE_TEXCOORD0, D3DVSDT_FLOAT2),
	D3DVSD_STREAM(1),
	D3DVSD_REG(D3DVSDE_TEXCOORD1, D3DVSDT_FLOAT3),
	D3DVSD_REG(D3DVSDE_SPECULAR, D3DVSDT_D3DCOLOR),
	D3DVSD_REG(D3DVSDE_TEXCOORD2, D3DVSDT_FLOAT4),
	D3DVSD_REG(D3DVSDE_TEXCOORD3, D3DVSDT_FLOAT3),	// GeneralsX @feature dhaap 28/12/2026 ModernCoverGrounding
	D3DVSD_END()
};

// GeneralsX @feature dhaap 28/12/2026 ModernCoverGrounding: contact shade programs (not G-buffer writers: a blended
// draw must leave the normal / depth target alone)
ShaderProgramClass *s_shadePrograms[2] = {};	// [shadow]
ShaderProgramClass *shadeProgram(Bool shadow)
{
	const int i = shadow ? 1 : 0;
	if (s_shadePrograms[i] == nullptr)
		s_shadePrograms[i] = ShaderProgramClass::Create(shadow ? "GroundCoverShadeShadow" : "GroundCoverShade", W3DShaderBytecode::GroundCoverShadeVS,
			shadow ? W3DShaderBytecode::GroundCoverShadeShadowPS : W3DShaderBytecode::GroundCoverShadePS, s_decl);
	return s_shadePrograms[i];
}

ShaderProgramClass *program(Bool shadow, Bool hdr, Bool gbuf)
{
	const int i = (gbuf ? 4 : 0) + (hdr ? 2 : 0) + (shadow ? 1 : 0);
	if (s_programs[i] == nullptr)
	{
		static const char *const names[8] = { "GroundCover", "GroundCoverShadow", "GroundCoverHDR", "GroundCoverShadowHDR",
			"GroundCoverGBuf", "GroundCoverShadowGBuf", "GroundCoverHDRGBuf", "GroundCoverShadowHDRGBuf" };
		static const DWORD *const pss[8] = { W3DShaderBytecode::GroundCoverPS, W3DShaderBytecode::GroundCoverShadowPS,
			W3DShaderBytecode::GroundCoverHDRPS, W3DShaderBytecode::GroundCoverShadowHDRPS, W3DShaderBytecode::GroundCoverGBufPS,
			W3DShaderBytecode::GroundCoverShadowGBufPS, W3DShaderBytecode::GroundCoverHDRGBufPS, W3DShaderBytecode::GroundCoverShadowHDRGBufPS };
		s_programs[i] = ShaderProgramClass::Create(names[i], hdr ? W3DShaderBytecode::GroundCoverHDRVS : W3DShaderBytecode::GroundCoverVS, pss[i], s_decl);
		if (s_programs[i] != nullptr && gbuf)
			s_programs[i]->Set_GBuffer_Writer(true);
	}
	return s_programs[i];
}

// Terrain type -> material set (gxtm_materials.txt "<type> <set> ..." lines), lower case.
std::map<std::string, std::string> loadMaterialTable()
{
	std::map<std::string, std::string> table;
	File *file = TheFileSystem->openFile("Art\\Textures\\gxtm_materials.txt", File::READ | File::BINARY);
	if (file == nullptr)
		file = TheFileSystem->openFile(FileSystem::normalizePath(AsciiString("Art\\Textures\\gxtm_materials.txt")).str(), File::READ | File::BINARY);
	if (file == nullptr)
		return table;
	std::string text;
	const Int size = file->size();
	if (size > 0)
	{
		text.resize(size);
		file->read(&text[0], size);
	}
	file->close();
	size_t pos = 0;
	while (pos < text.size())
	{
		size_t end = text.find('\n', pos);
		if (end == std::string::npos)
			end = text.size();
		const std::string line = text.substr(pos, end - pos);
		pos = end + 1;
		if (line.empty() || line[0] == '#')
			continue;
		char a[256], b[256];
		if (sscanf(line.c_str(), "%255s %255s", a, b) != 2 || strcmp(a, "road") == 0)
			continue;
		std::string key(a), set(b);
		for (char &ch : key) ch = (char)tolower((unsigned char)ch);
		table[key] = set;
	}
	return table;
}

inline Int maskIndex(float x, float y)
{
	const Int mx = (Int)floorf(x / (MAP_XY_FACTOR / MASK_RES)) + s.border * MASK_RES;
	const Int my = (Int)floorf(y / (MAP_XY_FACTOR / MASK_RES)) + s.border * MASK_RES;
	if (mx < 0 || my < 0 || mx >= s.maskW || my >= s.maskH)
		return -1;
	return my * s.maskW + mx;
}

// Marks mask sub-cells whose centre lies inside a rotated rectangle (half extents ra / rb) or a circle (rb < 0).
void stampFootprint(std::vector<UnsignedByte> &mask, float cx, float cy, float angle, float ra, float rb)
{
	const float sub = MAP_XY_FACTOR / MASK_RES;
	const float ext = (rb < 0.0f) ? ra : sqrtf(ra * ra + rb * rb);
	const Int x0 = (Int)floorf((cx - ext) / sub) + s.border * MASK_RES, x1 = (Int)floorf((cx + ext) / sub) + s.border * MASK_RES;
	const Int y0 = (Int)floorf((cy - ext) / sub) + s.border * MASK_RES, y1 = (Int)floorf((cy + ext) / sub) + s.border * MASK_RES;
	const float c = cosf(angle), sn = sinf(angle);
	for (Int my = std::max(0, y0); my <= std::min(s.maskH - 1, y1); ++my)
		for (Int mx = std::max(0, x0); mx <= std::min(s.maskW - 1, x1); ++mx)
		{
			const float px = (mx - s.border * MASK_RES + 0.5f) * sub - cx, py = (my - s.border * MASK_RES + 0.5f) * sub - cy;
			Bool in;
			if (rb < 0.0f)
				in = px * px + py * py <= ra * ra;
			else
			{
				const float lx = px * c + py * sn, ly = -px * sn + py * c;
				in = fabsf(lx) <= ra && fabsf(ly) <= rb;
			}
			if (in)
				mask[my * s.maskW + mx] = 1;
		}
}

void stampSegment(std::vector<UnsignedByte> &mask, float ax, float ay, float bx, float by, float half)
{
	const float dx = bx - ax, dy = by - ay;
	const float len = sqrtf(dx * dx + dy * dy);
	if (len < 0.01f)
	{
		stampFootprint(mask, ax, ay, 0.0f, half, -1.0f);
		return;
	}
	stampFootprint(mask, 0.5f * (ax + bx), 0.5f * (ay + by), atan2f(dy, dx), 0.5f * len + half, half);
}

void buildRoadMask()
{
	s.staticMask.assign(s.maskW * s.maskH, 0);
	Int roads = 0;
	for (MapObject *o = MapObject::getFirstMapObject(); o != nullptr; o = o->getNext())
	{
		if (!o->getFlag(FLAG_ROAD_POINT1))
			continue;
		MapObject *o2 = o->getNext();
		if (o2 == nullptr || !o2->getFlag(FLAG_ROAD_POINT2))
			continue;
		float half = 15.0f;
		if (TheTerrainRoads != nullptr)
			if (TerrainRoadType *road = TheTerrainRoads->findRoad(o->getName()))
				half = 0.5f * road->getRoadWidth() * std::max(0.4f, std::min(1.0f, road->getRoadWidthInTexture()));
		stampSegment(s.staticMask, o->getLocation()->x, o->getLocation()->y, o2->getLocation()->x, o2->getLocation()->y, half + 3.0f);
		++roads;
	}
	if (s_log)
		fprintf(stderr, "[ModernGroundCover] %d road segments cleared\n", (int)roads);
}

// Structures and other immobile, non-plant objects (walls, fences, props with a footprint) clear the cover under them.
void updateObjectMask()
{
	const UnsignedInt now = WW3D::Get_Sync_Time();
	if (s.objectMaskValid && now - s.objectMaskTime < 1000u)
		return;
	s.objectMaskTime = now;
	s.objectMaskValid = TRUE;
	s.objectMask.assign(s.maskW * s.maskH, 0);
	for (const State::Burn &b : s.burns)
		stampFootprint(s.objectMask, b.x, b.y, 0.0f, b.radius, -1.0f);
	if (TheGameClient == nullptr)
		return;
	for (Drawable *d = TheGameClient->firstDrawable(); d != nullptr; d = d->getNextDrawable())
	{
		const Object *obj = d->getObject();
		if (obj == nullptr)
			continue;
		const Bool structure = obj->isKindOf(KINDOF_STRUCTURE);
		if (!structure && !(obj->isKindOf(KINDOF_IMMOBILE) && !obj->isKindOf(KINDOF_SHRUBBERY)))
			continue;
		const GeometryInfo &geom = obj->getGeometryInfo();
		const float ra = geom.getMajorRadius();
		if (ra <= 0.0f)
			continue;
		const Coord3D *pos = obj->getPosition();
		const float margin = structure ? 4.0f : 1.5f;
		if (geom.getGeomType() == GEOMETRY_BOX)
			stampFootprint(s.objectMask, pos->x, pos->y, obj->getOrientation(), ra + margin, geom.getMinorRadius() + margin);
		else
			stampFootprint(s.objectMask, pos->x, pos->y, 0.0f, ra + margin, -1.0f);
	}
}

DWORD packColor(float r, float g, float b)
{
	const int ir = std::min(255, std::max(0, (int)(r * 255.0f + 0.5f)));
	const int ig = std::min(255, std::max(0, (int)(g * 255.0f + 0.5f)));
	const int ib = std::min(255, std::max(0, (int)(b * 255.0f + 0.5f)));
	return 0xFF000000u | (ir << 16) | (ig << 8) | ib;
}

void build(BaseHeightMapRenderObjClass &terrain, WorldHeightMap *map)
{
	const std::chrono::steady_clock::time_point t0 = std::chrono::steady_clock::now();
	s.map = map;
	s.w = map->getXExtent() - 1;
	s.h = map->getYExtent() - 1;
	s.border = map->getBorderSizeInline();
	s.chunksX = (s.w + CHUNK - 1) / CHUNK;
	s.chunksY = (s.h + CHUNK - 1) / CHUNK;
	s.chunks.assign(s.chunksX * s.chunksY, Chunk());
	s.maskW = s.w * MASK_RES;
	s.maskH = s.h * MASK_RES;
	s.objectMaskValid = FALSE;
	s.built = TRUE;
	if (s.w <= 0 || s.h <= 0)
		return;
	buildRoadMask();

	// texture class -> profile
	const std::map<std::string, std::string> table = loadMaterialTable();
	const Int classes = map->getNumTextureClassesGX();
	std::vector<Profile> classProfile(std::max(classes, 1), P_NONE);
	Int maxTile = 0;
	for (Int c = 0; c < classes; ++c)
	{
		const TXTextureClass &tc = map->getTextureClassGX(c);
		std::string name(tc.name.str());
		for (char &ch : name) ch = (char)tolower((unsigned char)ch);
		std::map<std::string, std::string>::const_iterator it = table.find(name);
		classProfile[c] = (it != table.end()) ? profileForSet(it->second) : profileForName(name);
		if (tc.firstTile >= 0)
			maxTile = std::max(maxTile, tc.firstTile + tc.numTiles);
		if (s_log)
			fprintf(stderr, "[ModernGroundCover] class %s -> %s profile %d\n", tc.name.str(),
				it != table.end() ? it->second.c_str() : "(name)", (int)classProfile[c]);
	}
	std::vector<Int> tileClass(maxTile + 1, -1);
	for (Int c = 0; c < classes; ++c)
	{
		const TXTextureClass &tc = map->getTextureClassGX(c);
		for (Int t = tc.firstTile; t >= 0 && t < tc.firstTile + tc.numTiles && t <= maxTile; ++t)
			tileClass[t] = c;
	}

	// per cell: profile densities, dryness and the ground colour (tile quadrant average)
	const Int nCells = s.w * s.h;
	std::vector<float> dens((size_t)nCells * K_COUNT, 0.0f);
	std::vector<float> dry(nCells, 0.0f);
	std::vector<float> col((size_t)nCells * 3, 0.5f);
	for (Int j = 0; j < s.h; ++j)
		for (Int i = 0; i < s.w; ++i)
		{
			const Int cell = j * s.w + i;
			const Int t = map->getTileNdxGX(i, j);
			if (t < 0)
				continue;
			const Int src = t >> 2;
			const Int c = (src >= 0 && src <= maxTile) ? tileClass[src] : -1;
			const Profile p = c >= 0 ? classProfile[c] : P_NONE;
			for (Int k = 0; k < K_COUNT; ++k)
				dens[(size_t)cell * K_COUNT + k] = s_profile[p].dens[k] * s_tune.density;
			dry[cell] = s_profile[p].dryness;
			if (TileData *td = map->getSourceTileGX(src))
			{
				const UnsignedByte *px = td->getRGBDataForWidth(2);	// 2x2, BGRA, row 0 = bottom
				const Int q = ((t >> 1) & 1) * 2 + (t & 1);
				col[cell * 3 + 0] = px[q * 4 + 2] / 255.0f;
				col[cell * 3 + 1] = px[q * 4 + 1] / 255.0f;
				col[cell * 3 + 2] = px[q * 4 + 0] / 255.0f;
			}
		}

	auto cellDens = [&](Int i, Int j, Int k) -> float {
		i = std::max(0, std::min(s.w - 1, i));
		j = std::max(0, std::min(s.h - 1, j));
		return dens[(size_t)(j * s.w + i) * K_COUNT + k];
	};

	Int total = 0, kindTotal[K_COUNT] = {};
	for (Int j = 0; j < s.h; ++j)
		for (Int i = 0; i < s.w; ++i)
		{
			const Int cell = j * s.w + i;
			Chunk &chunk = s.chunks[(j / CHUNK) * s.chunksX + (i / CHUNK)];
			for (Int k = 0; k < K_COUNT; ++k)
			{
				float lmax = 0.0f;
				for (Int dj = -1; dj <= 1; ++dj)
					for (Int di = -1; di <= 1; ++di)
						lmax = std::max(lmax, cellDens(i + di, j + dj, k));
				if (lmax <= 0.0f)
					continue;
				const float CLUMP_MAX = 2.5f;
				const float lam = lmax * CLUMP_MAX;
				Int n = (Int)lam;
				if (unit(hash4(i, j, k, 11)) < lam - n)
					++n;
				for (Int c = 0; c < n; ++c)
				{
					const UnsignedInt hh = hash4(i, j, k * 64 + c, 23);
					const float u = unit(hh), v = unit(hash4(hh, i, j, 29));
					// bilinear density between cell centres (smooth patch edges)
					const float fx = i + u - 0.5f, fy = j + v - 0.5f;
					const Int ix = (Int)floorf(fx), iy = (Int)floorf(fy);
					const float tx = fx - ix, ty = fy - iy;
					const float d = (cellDens(ix, iy, k) * (1 - tx) + cellDens(ix + 1, iy, k) * tx) * (1 - ty) +
						(cellDens(ix, iy + 1, k) * (1 - tx) + cellDens(ix + 1, iy + 1, k) * tx) * ty;
					const float x = (i - s.border + u) * MAP_XY_FACTOR;
					const float y = (j - s.border + v) * MAP_XY_FACTOR;
					// clumps: grass / scrub share one field, stones another
					const Bool plant = (k == K_GRASS || k == K_SCRUB || k == K_TWIGS);
					float clump = valueNoise(x, y, plant ? 38.0f : 55.0f, plant ? 101u : 202u);
					clump = 0.65f * clump + 0.35f * valueNoise(x, y, 13.0f, plant ? 303u : 404u);
					clump = plant ? std::max(0.0f, (clump - 0.42f) * 4.5f) : std::max(0.0f, (clump - 0.50f) * 5.0f);	// dense patches with bare gaps; stones in tighter groups
					if (unit(hash4(hh, 31, k, 37)) * lam >= d * std::min(clump, CLUMP_MAX))
						continue;
					const Int mi = maskIndex(x, y);
					if (mi < 0 || s.staticMask[mi])
						continue;
					Coord3D nrm;
					float z = terrain.getHeightMapHeight(x, y, &nrm);
					if (nrm.z < s_kind[k].minNz)
						continue;
					if (TheTerrainLogic != nullptr && TheTerrainLogic->isUnderwater(x, y))
						continue;
					Rng r(hash4(hh, 41, k, 43));
					const float rs = r.next();
					const Bool stone = (k == K_PEBBLES || k == K_ROCK);
					float scale = (s_kind[k].scaleMin * (stone ? 0.55f : 1.0f) + (s_kind[k].scaleMax - s_kind[k].scaleMin * (stone ? 0.55f : 1.0f)) * (stone ? rs * rs : rs)) * s_tune.size;	// stones: many small, few big
					// a few bigger rocks / scrubs
					if ((k == K_ROCK || k == K_SCRUB) && r.next() < 0.05f)
						scale *= 1.6f;
					const float slope = sqrtf(std::max(0.0f, 1.0f - nrm.z * nrm.z));
					z -= s_kind[k].sink * scale * slope;
					const float yaw = r.range(0.0f, 6.2831853f);
					// colour: the ground colour mixed with a kind colour
					const float gr = col[cell * 3], gg = col[cell * 3 + 1], gb = col[cell * 3 + 2];
					float kr, kg, kb, mix;
					switch (k)
					{
					default:
					case K_GRASS:
					{
						const float dr = std::min(1.0f, dry[cell] + r.range(-0.15f, 0.15f));
						kr = 0.24f + (0.52f - 0.24f) * dr; kg = 0.40f + (0.46f - 0.40f) * dr; kb = 0.12f + (0.30f - 0.12f) * dr;
						mix = 0.45f - 0.25f * dr;	// green grass reads green, straw stays close to the local ground	// straw on sand stays close to the sand tone
						break;
					}
					case K_SCRUB: kr = 0.36f; kg = 0.36f + 0.05f * (1.0f - dry[cell]); kb = 0.25f; mix = 0.40f; break;
					case K_PEBBLES: kr = 0.46f; kg = 0.45f; kb = 0.43f; mix = 0.50f; break;	// greyer, darker than the soil
					case K_ROCK: kr = 0.45f; kg = 0.44f; kb = 0.42f; mix = 0.60f; break;	// grey stone, only a hint of the soil
					case K_TWIGS: kr = 0.55f; kg = 0.47f; kb = 0.37f; mix = 0.30f; break;
					}
					const float bright = (k == K_PEBBLES || k == K_ROCK) ? r.range(0.74f, 1.14f) : r.range(0.85f, 1.12f);
					const float warm = (k == K_PEBBLES || k == K_ROCK) ? r.range(-0.08f, 0.08f) : 0.0f;	// stone hue: warmer / cooler
					const DWORD tint = packColor((gr + (kr - gr) * mix) * bright * (1.0f + warm), (gg + (kg - gg) * mix) * bright, (gb + (kb - gb) * mix) * bright * (1.0f - warm));
					Stored st;
					st.inst.x = x; st.inst.y = y; st.inst.z = z;
					st.inst.tint = tint;
					st.inst.scale = scale;
					st.inst.cs = cosf(yaw); st.inst.sn = sinf(yaw);
					st.inst.phase = r.next();
					st.inst.nx = nrm.x;
					st.inst.ny = nrm.y;
					st.inst.ground = floorf(std::min(31.0f, gr * 31.0f + 0.5f)) * 1024.0f + floorf(std::min(31.0f, gg * 31.0f + 0.5f)) * 32.0f +
						floorf(std::min(31.0f, gb * 31.0f + 0.5f));
					st.rank = unit(hash4(hh, 53, k, 59));
					st.mask = mi;
					chunk.kind[k].push_back(st);
					++total;
					++kindTotal[k];
				}
			}
			(void)cell;
		}

	// chunk boxes
	for (Int cy = 0; cy < s.chunksY; ++cy)
		for (Int cx = 0; cx < s.chunksX; ++cx)
		{
			Chunk &ch = s.chunks[cy * s.chunksX + cx];
			float zmin = 1e9f, zmax = -1e9f;
			for (Int k = 0; k < K_COUNT; ++k)
				for (const Stored &st : ch.kind[k])
				{
					zmin = std::min(zmin, st.inst.z);
					zmax = std::max(zmax, st.inst.z + st.inst.scale * 1.6f);
				}
			if (zmin > zmax) { zmin = 0.0f; zmax = 0.0f; }
			const float x0 = (cx * CHUNK - s.border) * MAP_XY_FACTOR, y0 = (cy * CHUNK - s.border) * MAP_XY_FACTOR;
			const float ext = CHUNK * MAP_XY_FACTOR * 0.5f + 4.0f;
			ch.box = AABoxClass(Vector3(x0 + CHUNK * MAP_XY_FACTOR * 0.5f, y0 + CHUNK * MAP_XY_FACTOR * 0.5f, 0.5f * (zmin + zmax)),
				Vector3(ext, ext, 0.5f * (zmax - zmin) + 4.0f));
		}
	fprintf(stderr, "[ModernGroundCover] %s: %d instances (grass %d, scrub %d, pebbles %d, rocks %d, twigs %d) in %d chunks, %u ms\n",
		TheGlobalData->m_mapName.str(), (int)total, (int)kindTotal[K_GRASS], (int)kindTotal[K_SCRUB], (int)kindTotal[K_PEBBLES],
		(int)kindTotal[K_ROCK], (int)kindTotal[K_TWIGS], (int)(s.chunksX * s.chunksY), (unsigned)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count());
}

Bool createResources()
{
	if (s.meshVB != nullptr)
		return TRUE;
	IDirect3DDevice8 *dev = DX8Wrapper::_Get_D3D_Device8();
	if (dev == nullptr)
		return FALSE;
	MeshBuilder all;
	for (Int k = 0; k < K_COUNT; ++k)
	{
		MeshBuilder m;
		buildKindMesh(k, m);
		s.meshBase[k] = (Int)all.v.size();
		s.meshVerts[k] = (Int)m.v.size();
		s.meshStart[k] = (Int)all.idx.size();
		s.meshTris[k] = (Int)m.idx.size() / 3;
		if (s_log) fprintf(stderr, "[ModernGroundCover] mesh %d: %d verts %d tris\n", (int)k, (int)m.v.size(), (int)s.meshTris[k]);
		all.v.insert(all.v.end(), m.v.begin(), m.v.end());
		all.idx.insert(all.idx.end(), m.idx.begin(), m.idx.end());	// local indices (base vertex per draw)
	}
	// GeneralsX @feature dhaap 28/12/2026 ModernCoverGrounding: shade meshes after the kind meshes, same buffers
	for (Int k = 0; k < K_COUNT; ++k)
	{
		MeshBuilder unused, m;
		std::vector<Blob> blobs;
		buildKindMesh(k, unused, &blobs);
		buildShadeMesh(blobs, m);
		s.shadeBase[k] = (Int)all.v.size();
		s.shadeVerts[k] = (Int)m.v.size();
		s.shadeStart[k] = (Int)all.idx.size();
		s.shadeTris[k] = (Int)m.idx.size() / 3;
		all.v.insert(all.v.end(), m.v.begin(), m.v.end());
		all.idx.insert(all.idx.end(), m.idx.begin(), m.idx.end());
	}
	BYTE *p = nullptr;
	if (FAILED(dev->CreateVertexBuffer((UINT)(all.v.size() * sizeof(MeshVtx)), D3DUSAGE_WRITEONLY, 0, D3DPOOL_MANAGED, &s.meshVB)) ||
		FAILED(s.meshVB->Lock(0, 0, &p, 0)))
		return FALSE;
	memcpy(p, all.v.data(), all.v.size() * sizeof(MeshVtx));
	s.meshVB->Unlock();
	if (FAILED(dev->CreateIndexBuffer((UINT)(all.idx.size() * sizeof(UnsignedShort)), D3DUSAGE_WRITEONLY, D3DFMT_INDEX16, D3DPOOL_MANAGED, &s.meshIB)) ||
		FAILED(s.meshIB->Lock(0, 0, &p, 0)))
		return FALSE;
	memcpy(p, all.idx.data(), all.idx.size() * sizeof(UnsignedShort));
	s.meshIB->Unlock();
	for (Int k = 0; k < K_COUNT; ++k)
		if (FAILED(dev->CreateVertexBuffer(MAX_INST_PER_KIND * sizeof(Inst), D3DUSAGE_WRITEONLY | D3DUSAGE_DYNAMIC, 0, D3DPOOL_DEFAULT, &s.instVB[k])))
			return FALSE;
	fprintf(stderr, "[ModernGroundCover] meshes: grass %d tris, scrub %d, pebbles %d, rock %d, twigs %d\n", (int)s.meshTris[K_GRASS],
		(int)s.meshTris[K_SCRUB], (int)s.meshTris[K_PEBBLES], (int)s.meshTris[K_ROCK], (int)s.meshTris[K_TWIGS]);
	return TRUE;
}

void releaseDevice()
{
	if (s.meshVB) { s.meshVB->Release(); s.meshVB = nullptr; }
	if (s.meshIB) { s.meshIB->Release(); s.meshIB = nullptr; }
	for (Int k = 0; k < K_COUNT; ++k)
		if (s.instVB[k]) { s.instVB[k]->Release(); s.instVB[k] = nullptr; }
}

} // namespace

void W3DGroundCover::burnOff(Real x, Real y, Real radius)
{
	if (s.burns.size() >= 512)
		s.burns.erase(s.burns.begin());
	s.burns.push_back({ x, y, radius });
	s.objectMaskValid = FALSE;
}

void W3DGroundCover::reset()
{
	s.burns.clear();
	s.chunks.clear();
	s.staticMask.clear();
	s.objectMask.clear();
	s.map = nullptr;
	s.built = FALSE;
	s.objectMaskValid = FALSE;
}

void W3DGroundCover::releaseResources()
{
	releaseDevice();
}

void W3DGroundCover::draw(CameraClass &camera, BaseHeightMapRenderObjClass &terrain)
{
	if (TheGlobalData == nullptr || !TheGlobalData->isModernGroundCover() || !DX8Wrapper::Supports_SM3() || !GXBridge::Is_Available())
		return;
	if (SunShadowMapClass::Is_Depth_Pass() || ShaderClass::Is_Backface_Culling_Inverted() || s.failed)
		return;
	WorldHeightMap *map = terrain.getMap();
	if (map == nullptr)
		return;
	readTune();
	if (!s.built || s.map != map || s.w != map->getXExtent() - 1 || s.h != map->getYExtent() - 1)
		build(terrain, map);
	if (!createResources())
	{
		fprintf(stderr, "[ModernGroundCover] device resources failed: off\n");
		releaseDevice();
		s.failed = TRUE;
		return;
	}
	updateObjectMask();
	++s.frame;

	// ---- collect the visible instances (density LOD by distance, shrink-out near the LOD threshold) ----
	const Vector3 eye = camera.Get_Position();
	const float d0 = s_tune.d0, d1 = s_tune.d1, dEnd = d1 * 1.15f;
	const std::chrono::steady_clock::time_point tCollect = std::chrono::steady_clock::now();
	Int counts[K_COUNT] = {};
	Inst *dst[K_COUNT] = {};
	for (Int k = 0; k < K_COUNT; ++k)
	{
		BYTE *p = nullptr;
		if (FAILED(s.instVB[k]->Lock(0, 0, &p, D3DLOCK_DISCARD)))
		{
			for (Int j = 0; j < k; ++j)
				s.instVB[j]->Unlock();
			return;
		}
		dst[k] = (Inst *)p;
	}
	Int chunksDrawn = 0;
	for (Chunk &ch : s.chunks)
	{
		if (camera.Cull_Box(ch.box))
			continue;
		const Vector3 &c = ch.box.Center;
		const Vector3 &e = ch.box.Extent;
		const float dx = std::max(0.0f, fabsf(eye.X - c.X) - e.X), dy = std::max(0.0f, fabsf(eye.Y - c.Y) - e.Y);
		const float dz = std::max(0.0f, fabsf(eye.Z - c.Z) - e.Z);
		if (dx * dx + dy * dy + dz * dz > dEnd * dEnd)
			continue;
		++chunksDrawn;
		for (Int k = 0; k < K_COUNT; ++k)
		{
			// rocks stay longer, small things go first
			const float kd = (k == K_ROCK || k == K_SCRUB) ? 1.25f : 1.0f;
			for (const Stored &st : ch.kind[k])
			{
				if (counts[k] >= MAX_INST_PER_KIND)
					break;
				if (s.objectMask[st.mask])
					continue;
				const float ex = st.inst.x - eye.X, ey = st.inst.y - eye.Y, ez = st.inst.z - eye.Z;
				const float d = sqrtf(ex * ex + ey * ey + ez * ez) / kd;
				float keep;
				if (d <= d0) keep = 1.0f;
				else if (d <= d1) keep = 1.0f - 0.75f * (d - d0) / (d1 - d0);
				else keep = 0.25f * std::max(0.0f, 1.0f - (d - d1) / (dEnd - d1));
				if (st.rank >= keep)
					continue;
				const float fade = keep >= 1.0f ? 1.0f : std::min(1.0f, (keep - st.rank) / 0.12f);
				Inst &o = dst[k][counts[k]++];
				o = st.inst;
				o.scale *= fade;
			}
		}
	}
	for (Int k = 0; k < K_COUNT; ++k)
		s.instVB[k]->Unlock();
	if (s_log && (s.frame % 120u) == 1u)
	{
		long tris = 0;
		for (Int k = 0; k < K_COUNT; ++k)
			tris += (long)counts[k] * s.meshTris[k];
		fprintf(stderr, "[ModernGroundCover] collect %lld us, %ld tris, ww3d frame %u\n",
			(long long)std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - tCollect).count(), tris, WW3D::Get_Frame_Count());
	}
	if (s_log && (s.frame % 120u) == 1u)
		fprintf(stderr, "[ModernGroundCover] frame %u: %d chunks, grass %d scrub %d pebbles %d rocks %d twigs %d, eye z %.0f\n",
			s.frame, (int)chunksDrawn, (int)counts[K_GRASS], (int)counts[K_SCRUB], (int)counts[K_PEBBLES], (int)counts[K_ROCK],
			(int)counts[K_TWIGS], eye.Z);
	Int any = 0;
	for (Int k = 0; k < K_COUNT; ++k)
		any += counts[k];
	if (any == 0)
		return;

	// ---- state ----
	const Bool shadows = SunShadowMapClass::Is_Active();
	ShaderProgramClass *prog = program(shadows, ShaderProgramClass::Is_HDR_Linear(), ShaderProgramClass::Is_GBuffer());
	if (prog == nullptr || prog->Has_Failed())
		return;
	ShaderClass shader(ShaderClass::_PresetOpaqueShader);
	shader.Set_Cull_Mode(ShaderClass::CULL_MODE_DISABLE);
	shader.Set_Fog_Func(ShaderClass::FOG_ENABLE);
	DX8Wrapper::Set_Shader(shader);
	DX8Wrapper::Set_Material(nullptr);
	W3DShroud *shroud = terrain.getShroud();
	TextureClass *shroudTex = shroud != nullptr ? shroud->getShroudTexture() : nullptr;
	DX8Wrapper::Set_Texture(0, shroudTex);
	DX8Wrapper::Set_Texture(1, nullptr);
	Renderer::Set_World_Identity();
	DX8Wrapper::Set_Vertex_Buffer(nullptr);
	DX8Wrapper::Set_Index_Buffer(nullptr, 0);
	if (!DX8Wrapper::Set_Program(prog))
		return;
	DX8Wrapper::Apply_Render_State_Changes();
	if (DX8Wrapper::Get_Program() != prog)
	{
		DX8Wrapper::Clear_Program();
		return;
	}

	// ---- vertex constants ----
	Matrix4x4 view, proj;
	DX8Wrapper::Get_Transform(D3DTS_VIEW, view);
	DX8Wrapper::Get_Transform(D3DTS_PROJECTION, proj);
	const Bool fogOn = DX8Wrapper::Get_DX8_Render_State(D3DRS_FOGENABLE) != FALSE;
	const float fogStart = std::bit_cast<float>((unsigned)DX8Wrapper::Get_DX8_Render_State(D3DRS_FOGSTART));
	const float fogEnd = std::bit_cast<float>((unsigned)DX8Wrapper::Get_DX8_Render_State(D3DRS_FOGEND));
	const float fogRange = fogEnd - fogStart;
	const Vector4 fogParams(fogStart, fogEnd, fabsf(fogRange) > 1e-6f ? 1.0f / fogRange : 0.0f, fogOn ? 1.0f : 0.0f);
	DX8Wrapper::Set_VS_Constants(SM3_VS_FOG_PARAMS, &fogParams, 1);
	DX8Wrapper::Set_VS_Matrix(SM3_VS_FEATURE_BASE, view);
	DX8Wrapper::Set_VS_Matrix(SM3_VS_FEATURE_BASE + 4, proj);
	Vector4 wind[3];
	W3DTreeBuffer::getWindConstants(wind, true);
	DX8Wrapper::Set_VS_Constants(20, wind, 3);
	// GeneralsX @feature dhaap 28/12/2026 ModernCoverGrounding: w = ground tint at the foot (0 = off, as before)
	const Bool grounding = TheGlobalData->isModernCoverGrounding();
	const Vector4 misc(DX8Wrapper::Get_DX8_Render_State(D3DRS_RANGEFOGENABLE) ? 1.0f : 0.0f, s_tune.sway, s_tune.flutter,
		grounding ? s_tune.groundTint : 0.0f);
	DX8Wrapper::Set_VS_Constants(SM3_VS_FEATURE_BASE + 8, &misc, 1);
	Vector4 shroudUV(0.0f, 0.0f, 0.0f, 0.0f);
	if (shroudTex != nullptr)
	{
		const Real cw = shroud->getCellWidth(), chh = shroud->getCellHeight();
		shroudUV.Set(-(float)shroud->getDrawOriginX() + cw, -(float)shroud->getDrawOriginY() + chh,
			1.0f / (cw * shroud->getTextureWidth()), 1.0f / (chh * shroud->getTextureHeight()));
	}
	DX8Wrapper::Set_VS_Constants(SM3_VS_FEATURE_BASE + 9, &shroudUV, 1);

	// ---- light inputs as TerrainSM3PS, evaluated per vertex (GroundCoverVS c46-c54) ----
	Vector4 vl[9];
	vl[0].Set(TheGlobalData->m_terrainAmbient[0].red, TheGlobalData->m_terrainAmbient[0].green, TheGlobalData->m_terrainAmbient[0].blue, 1.0f);
	for (Int i = 0; i < 3; ++i)
	{
		if (i < TheGlobalData->m_numGlobalLights)
		{
			const Coord3D &pos = TheGlobalData->m_terrainLightPos[i];
			const RGBColor &diffuse = TheGlobalData->m_terrainDiffuse[i];
			vl[1 + i].Set(-pos.x, -pos.y, -pos.z, 0.0f);
			vl[4 + i].Set(diffuse.red, diffuse.green, diffuse.blue, 0.0f);
		}
		else
		{
			vl[1 + i].Set(0.0f, 0.0f, 1.0f, 0.0f);
			vl[4 + i].Set(0.0f, 0.0f, 0.0f, 0.0f);
		}
	}
	vl[7].Set(0.4f, s_tune.wrap, s_tune.trans, 0.0f);	// hemi strength as TerrainShaderSM3 c16.w
	vl[8].Set(eye.X, eye.Y, eye.Z, 1.0f);
	DX8Wrapper::Set_VS_Constants(SM3_VS_FEATURE_BASE + 10, vl, 9);
	// ---- pixel constants ----
	Vector4 ps[2];
	const DWORD fogColor = DX8Wrapper::Get_DX8_Render_State(D3DRS_FOGCOLOR);
	ps[0].Set(((fogColor >> 16) & 0xff) / 255.0f, ((fogColor >> 8) & 0xff) / 255.0f, (fogColor & 0xff) / 255.0f, 1.0f);
	DX8Wrapper::Set_PS_Constants(SM3_PS_FOG_COLOR, &ps[0], 1);
	// wet darkening: WeatherWetPS soaks G-buffer meshes (class 0.7) at 70 % of the terrain; the scatter lies on the
	// terrain, so the missing 30 % of its darkening (0.32 x wetness) is applied here
	ps[1].Set(shroudTex != nullptr ? 1.0f : 0.0f, 0.3f * 0.32f * W3DWeather::wetness(), 0.0f, 0.0f);
	DX8Wrapper::Set_PS_Constants(SM3_PS_FEATURE_BASE, &ps[1], 1);
	if (shadows)
		SunShadowMapClass::Apply_Receiver();

	IDirect3DDevice8 *dev = DX8Wrapper::_Get_D3D_Device8();
	// ---- GeneralsX @feature dhaap 28/12/2026 ModernCoverGrounding: contact shade on the terrain, before the scatter ----
	// One shade mesh per kind with the kind's instance stream, multiplied into the terrain colour (GroundCoverShadeVS / PS).
	ShaderProgramClass *shade = grounding ? shadeProgram(shadows) : nullptr;
	if (shade != nullptr && !shade->Has_Failed())
	{
		ShaderClass ss(ShaderClass::_PresetOpaqueShader);
		ss.Set_Cull_Mode(ShaderClass::CULL_MODE_DISABLE);
		ss.Set_Depth_Mask(ShaderClass::DEPTH_WRITE_DISABLE);
		ss.Set_Src_Blend_Func(ShaderClass::SRCBLEND_ZERO);
		ss.Set_Dst_Blend_Func(ShaderClass::DSTBLEND_SRC_COLOR);
		ss.Set_Texturing(ShaderClass::TEXTURING_DISABLE);
		DX8Wrapper::Set_Shader(ss);
		if (DX8Wrapper::Set_Program(shade))
		{
			DX8Wrapper::Apply_Render_State_Changes();
			if (DX8Wrapper::Get_Program() == shade)
			{
				const Vector4 sp(s_tune.shadeSun, s_tune.shadeAmb, ShaderProgramClass::Is_HDR_Linear() ? 1.0f : 1.0f / 2.2f, 0.0f);
				DX8Wrapper::Set_PS_Constants(SM3_PS_FEATURE_BASE, &sp, 1);
				if (shadows)
					SunShadowMapClass::Apply_Receiver();
				dev->SetStreamSource(0, s.meshVB, sizeof(MeshVtx));
				for (Int k = 0; k < K_COUNT; ++k)
				{
					if (counts[k] == 0 || s.shadeTris[k] == 0 || !(s_kindMask & (1u << k)))
						continue;
					const Vector4 sv(s_kind[k].sink, s_tune.shadeLen, 0.06f, 1.2e-5f);
					DX8Wrapper::Set_VS_Constants(SM3_VS_FEATURE_BASE + 19, &sv, 1);
					dev->SetIndices(s.meshIB, (UINT)s.shadeBase[k]);
					dev->SetStreamSource(1, s.instVB[k], sizeof(Inst));
					if (!GXBridge::Set_Instancing((unsigned)counts[k]))
						break;
					dev->DrawIndexedPrimitive(D3DPT_TRIANGLELIST, 0, (UINT)s.shadeVerts[k], (UINT)s.shadeStart[k], (UINT)s.shadeTris[k]);
					GXBridge::Clear_Instancing();
				}
				GXBridge::Clear_Instancing();
			}
		}
		// back to the scatter program and its pixel constants
		DX8Wrapper::Set_Shader(shader);
		if (!DX8Wrapper::Set_Program(prog))
		{
			DX8Wrapper::Clear_Program();
			return;
		}
		DX8Wrapper::Apply_Render_State_Changes();
		if (DX8Wrapper::Get_Program() != prog)
		{
			DX8Wrapper::Clear_Program();
			return;
		}
		DX8Wrapper::Set_PS_Constants(SM3_PS_FEATURE_BASE, &ps[1], 1);
		if (shadows)
			SunShadowMapClass::Apply_Receiver();
	}

	// ---- instanced draws (raw d3d8 streams + d3d9 stream frequency) ----
	dev->SetStreamSource(0, s.meshVB, sizeof(MeshVtx));
	for (Int k = 0; k < K_COUNT; ++k)
	{
		if (counts[k] == 0 || s.meshTris[k] == 0 || !(s_kindMask & (1u << k)))
			continue;
		dev->SetIndices(s.meshIB, (UINT)s.meshBase[k]);
		dev->SetStreamSource(1, s.instVB[k], sizeof(Inst));
		if (!GXBridge::Set_Instancing((unsigned)counts[k]))
			break;
		dev->DrawIndexedPrimitive(D3DPT_TRIANGLELIST, 0, (UINT)s.meshVerts[k], (UINT)s.meshStart[k], (UINT)s.meshTris[k]);
		GXBridge::Clear_Instancing();
	}
	GXBridge::Clear_Instancing();
	dev->SetStreamSource(1, nullptr, 0);
	dev->SetStreamSource(0, nullptr, 0);
	dev->SetIndices(nullptr, 0);

	DX8Wrapper::Clear_Program();
	DX8Wrapper::Set_Texture(0, nullptr);
	ShaderClass::Invalidate();
}
