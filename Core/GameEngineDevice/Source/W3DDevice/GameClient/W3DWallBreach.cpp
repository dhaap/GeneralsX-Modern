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

// FILE: W3DWallBreach.cpp ////////////////////////////////////////////////////
// GeneralsX @feature dhaap 24/12/2026 ModernWallBreach, see W3DWallBreach.h.

#include "W3DDevice/GameClient/W3DWallBreach.h"
#include <bit>
#include <math.h>
#include <stdlib.h>
#include <algorithm>
#include "Common/GlobalData.h"
#include "GameClient/ClientRandomValue.h"
#include "WWMath/matrix3d.h"
#include "WWMath/matrix4.h"
#include "WWMath/sphere.h"
#include "WW3D2/camera.h"
#include "WW3D2/dx8wrapper.h"
#include "WW3D2/dx8vertexbuffer.h"
#include "WW3D2/dx8indexbuffer.h"
#include "WW3D2/shader.h"
#include "WW3D2/shaderprogram.h"
#include "W3DDevice/GameClient/W3DShaderBytecode.h"

namespace
{
	struct Item { const W3DWallBreach::Room *room; Matrix3D tm; Vector3 pos, nrm; float radius; };
	std::vector<Item> s_items;
	ShaderProgramClass *s_programs[4] = {};	// [gbuf * 2 + hdr]

	Real rnd(Real a, Real b) { return GameClientRandomValueReal(a, b); }

	unsigned pack(Real r, Real g, Real b, Bool room)
	{
		auto c = [](Real v) { return (unsigned)std::min(255.0f, std::max(0.0f, v * 255.0f)); };
		return (room ? 0xff000000u : 0u) | (c(r) << 16) | (c(g) << 8) | c(b);
	}
	unsigned grey(Real v) { return pack(v, v * 0.96f, v * 0.89f, true); }

	void quad(W3DWallBreach::Room &out, const Vector3 &a, const Vector3 &b, const Vector3 &c, const Vector3 &d, const Vector3 &n, unsigned col)
	{
		const Vector3 *p[6] = { &a, &b, &c, &a, &c, &d };
		for (const Vector3 *v : p)
			out.push_back({ *v, n, col });
	}

	/// box around c with half axes x, y, z (the pixel shader turns the normals to the viewer: rooms and solids alike)
	void box(W3DWallBreach::Room &out, const Vector3 &c, const Vector3 &x, const Vector3 &y, const Vector3 &z, unsigned col, unsigned colZ)
	{
		const Vector3 *ax[3] = { &x, &y, &z };
		for (Int i = 0; i < 3; ++i)
		{
			const Vector3 &u = *ax[(i + 1) % 3], &v = *ax[(i + 2) % 3];
			Vector3 n = *ax[i];
			n.Normalize();
			for (Int s = -1; s <= 1; s += 2)
			{
				const Vector3 m = c + *ax[i] * (Real)s;
				quad(out, m - u - v, m + u - v, m + u + v, m - u + v, n * (Real)s, i == 2 ? colZ : col);
			}
		}
	}

	void bar(W3DWallBreach::Room &out, const Vector3 &a, const Vector3 &b, Real half, unsigned col)
	{
		Vector3 d = b - a;
		const Real len = d.Length();
		if (len < 0.01f)
			return;
		d /= len;
		Vector3 u, v;
		Vector3::Cross_Product(d, fabs(d.Z) < 0.9f ? Vector3(0.0f, 0.0f, 1.0f) : Vector3(1.0f, 0.0f, 0.0f), &u);
		u.Normalize();
		Vector3::Cross_Product(d, u, &v);
		box(out, (a + b) * 0.5f, u * half, v * half, d * (len * 0.5f), col, col);
	}
}

void W3DWallBreach::build(Room &room, const Vector3 &pos, const Vector3 &nrm, float radius, float depth)
{
	const Real STOREY = 11.0f;
	room.clear();
	const Bool roof = fabs(nrm.Z) > 0.7f;
	const Real thick = thickness(radius);
	// in: into the building, up: up the wall (roof: any direction along it), side: across
	const Vector3 in = -nrm;
	Vector3 side, up;
	Vector3::Cross_Product(roof ? Vector3(0.0f, 1.0f, 0.0f) : Vector3(0.0f, 0.0f, 1.0f), nrm, &side);
	side.Normalize();
	Vector3::Cross_Product(nrm, side, &up);
	auto at = [&](Real s, Real u, Real d) { return pos + side * s + up * u + in * d; };

	if (depth > 2.5f)
	{
		const Real d0 = thick + 0.05f, d1 = std::max(d0 + 1.5f, std::min(depth, 14.0f));
		const Real w = radius * 1.7f + 3.5f;
		Real lo, hi;
		if (roof) { lo = -w; hi = w; }
		else
		{
			// whole storeys around the hole, not below the ground
			lo = floorf((pos.Z - radius * 0.9f) / STOREY) * STOREY - pos.Z;
			hi = (floorf((pos.Z + radius * 0.9f) / STOREY) + 1.0f) * STOREY - pos.Z;
		}
		const Real mid = 0.5f * (lo + hi), hh = 0.5f * (hi - lo), dm = 0.5f * (d0 + d1), dh = 0.5f * (d1 - d0);
		// the room's shell; the side towards the hole stays open
		quad(room, at(-w, lo, d1), at(w, lo, d1), at(w, hi, d1), at(-w, hi, d1), nrm, grey(roof ? 0.4f : 0.56f));	// back wall (roof: the floor below)
		for (Int s = -1; s <= 1; s += 2)
		{
			quad(room, at(w * s, lo, d0), at(w * s, lo, d1), at(w * s, hi, d1), at(w * s, hi, d0), side * (Real)-s, grey(0.52f));
			const Real e = s < 0 ? lo : hi;
			quad(room, at(-w, e, d0), at(w, e, d0), at(w, e, d1), at(-w, e, d1), up * (Real)-s, grey(s < 0 ? 0.4f : 0.5f));
		}
		if (!roof)
		{
			// storey slabs the hole runs across: broken off short of the wall, bars hanging out of them
			for (Real z = lo + STOREY; z < hi - 1.0f; z += STOREY)
			{
				const Int parts = 5;
				for (Int i = 0; i < parts; ++i)
				{
					const Real pw = w / (Real)parts, sx = -w + pw * (2.0f * i + 1.0f);
					const Real gone = std::max(0.0f, 1.0f - fabsf(sx) / (radius * 1.3f)) * std::min(0.6f * dh * 2.0f, radius * 0.7f) + rnd(0.1f, 1.0f);
					const Real f = std::min(d1 - 0.5f, d0 + gone);
					box(room, at(sx, z, 0.5f * (f + d1)), side * pw, in * (0.5f * (d1 - f)), up * 0.55f, grey(0.62f), grey(0.45f));
					for (Int k = 0; k < 2; ++k)
					{
						const Real bx = sx + rnd(-0.7f, 0.7f) * pw;
						bar(room, at(bx, z, f + 0.2f), at(bx + rnd(-0.2f, 0.2f), z - rnd(0.2f, 1.1f), f - rnd(0.5f, 1.3f)), 0.09f, pack(0.36f, 0.25f, 0.18f, true));
					}
				}
			}
			// a doorway and a partition, so the depth can be read
			const Real door = rnd(-0.6f, 0.6f) * w;
			quad(room, at(door - 1.7f, lo, d1 - 0.05f), at(door + 1.7f, lo, d1 - 0.05f), at(door + 1.7f, lo + 7.5f, d1 - 0.05f), at(door - 1.7f, lo + 7.5f, d1 - 0.05f), nrm, grey(0.06f));
			const Real px = (door > 0.0f ? -1.0f : 1.0f) * rnd(0.35f, 0.7f) * radius;
			box(room, at(px, mid, d1 - 0.3f * dh * 2.0f), side * 0.35f, in * (0.3f * dh * 2.0f), up * hh, grey(0.58f), grey(0.5f));
		}
		else
		{
			// roof joists across the opening, some snapped off
			for (Int i = -2; i <= 2; ++i)
			{
				const Real x = (Real)i * std::max(2.2f, radius * 0.55f) + rnd(-0.3f, 0.3f);
				for (Int s = -1; s <= 1; s += 2)
				{
					const Real from = fabsf(x) < radius ? rnd(0.1f, 0.8f) * radius : 0.0f;
					const Real half = 0.5f * (w - from);
					if (half > 0.3f)
						box(room, at(x, s * (from + half), d0 + 0.7f), side * 0.25f, in * 0.55f, up * half, grey(0.4f), grey(0.5f));
				}
			}
		}
		// rubble that fell in: on the floor below the hole
		const Int n = 12 + (Int)(radius * 2.0f);
		for (Int i = 0; i < n; ++i)
		{
			const Real s = rnd(0.25f, 0.8f) * (0.7f + 0.06f * radius), a = rnd(0.0f, 3.14f), tilt = rnd(-0.6f, 0.6f);
			Vector3 e0 = side * cosf(a) + (roof ? up : in) * sinf(a), e2 = (roof ? in : up);
			Vector3 e1;
			Vector3::Cross_Product(e2, e0, &e1);
			const Vector3 e0t = e0 * cosf(tilt) + e2 * sinf(tilt), e2t = e2 * cosf(tilt) - e0 * sinf(tilt);
			const Real t = rnd(0.0f, 1.0f);
			const Vector3 c = roof ? at(rnd(-1.0f, 1.0f) * radius, rnd(-1.0f, 1.0f) * radius, d1 - 0.5f * s) : at(rnd(-1.1f, 1.1f) * radius, lo + 0.5f * s, d0 + t * t * dh * 1.6f);
			box(room, c, e0t * s, e1 * (s * rnd(0.5f, 1.0f)), e2t * (s * rnd(0.35f, 0.7f)), grey(rnd(0.5f, 0.68f)), grey(rnd(0.5f, 0.68f)));
		}
		(void)dm;
	}

	// reinforcement torn out of the broken edge: starts inside the wall, reaches into the opening and bends out or in
	const Int bars = 5 + (Int)(radius * 0.9f);
	for (Int i = 0; i < bars; ++i)
	{
		const Real a = (i + rnd(-0.3f, 0.3f)) * 6.2832f / bars;
		// bars run up / down and across the wall, not radially: snap the direction to the nearer of the two
		const Real ca = cosf(a), sa = sinf(a);
		const Bool vertical = fabsf(sa) > fabsf(ca);
		const Vector3 dir = vertical ? up * (sa > 0.0f ? -1.0f : 1.0f) : side * (ca > 0.0f ? -1.0f : 1.0f);
		const Vector3 p0 = at(ca * radius * 1.3f, sa * radius * 1.3f, thick * 0.5f);
		const Real len = radius * rnd(0.4f, 0.8f) + 0.3f, bend = rnd(-0.6f, 0.9f);
		const Vector3 p1 = p0 + dir * (len * 0.7f), p2 = p1 + dir * (len * 0.35f) + nrm * (bend * len * 0.3f);
		const Vector3 p3 = p2 + dir * (len * 0.2f) + nrm * (bend * len * 0.45f) - Vector3(0.0f, 0.0f, 0.1f * len);
		const unsigned rust = pack(0.36f, 0.25f, 0.18f, false);
		bar(room, p0, p1, 0.09f, rust);
		bar(room, p1, p2, 0.09f, rust);
		bar(room, p2, p3, 0.08f, rust);
	}
}

void W3DWallBreach::beginFrame()
{
	s_items.clear();
}

void W3DWallBreach::submit(const Room *room, const Matrix3D &tm, const Vector3 &worldPos, const Vector3 &worldNrm, float radius)
{
	if (room != nullptr && !room->empty())
		s_items.push_back({ room, tm, worldPos, worldNrm, radius });
}

void W3DWallBreach::render(CameraClass &camera)
{
	if (s_items.empty() || TheGlobalData == nullptr || !DX8Wrapper::Supports_SM3())
		return;
	const Vector3 eye = camera.Get_Position();
	// seen from its front and in view
	std::vector<const Item *> draw;
	for (const Item &it : s_items)
		if (Vector3::Dot_Product(eye - it.pos, it.nrm) > 0.0f && !camera.Cull_Sphere(SphereClass(it.pos, it.radius * 2.0f)))
			draw.push_back(&it);
	if (draw.empty())
		return;
	const Bool hdr = ShaderProgramClass::Is_HDR_Linear(), gbuf = ShaderProgramClass::Is_GBuffer();
	const Int v = (gbuf ? 2 : 0) + (hdr ? 1 : 0);
	if (s_programs[v] == nullptr)
	{
		static const char *const names[4] = { "WallBreach", "WallBreachHDR", "WallBreachGBuf", "WallBreachHDRGBuf" };
		static const DWORD *const pss[4] = { W3DShaderBytecode::WallBreachPS, W3DShaderBytecode::WallBreachHDRPS, W3DShaderBytecode::WallBreachGBufPS, W3DShaderBytecode::WallBreachHDRGBufPS };
		s_programs[v] = ShaderProgramClass::Create(names[v], W3DShaderBytecode::MeshLitVS, pss[v]);
		if (s_programs[v] != nullptr && gbuf)
			s_programs[v]->Set_GBuffer_Writer(true);
	}
	ShaderProgramClass *prog = s_programs[v];
	if (prog == nullptr || prog->Has_Failed())
		return;
	ShaderClass shader(ShaderClass::_PresetOpaqueShader);
	shader.Set_Cull_Mode(ShaderClass::CULL_MODE_DISABLE);
	shader.Set_Fog_Func(ShaderClass::FOG_ENABLE);
	static const Bool s_debug = getenv("GX_HOLE_DEBUG") != nullptr && atoi(getenv("GX_HOLE_DEBUG")) > 0;
	for (const Item *it : draw)
	{
		const Int n = std::min((Int)it->room->size(), 6000);
		DynamicVBAccessClass vb(BUFFER_TYPE_DYNAMIC_DX8, dynamic_fvf_type, (unsigned short)n);
		{
			DynamicVBAccessClass::WriteLockClass lock(&vb);
			VertexFormatXYZNDUV2 *o = lock.Get_Formatted_Vertex_Array();
			for (Int i = 0; i < n; ++i, ++o)
			{
				const Vert &s = (*it->room)[i];
				Vector3 p, nn;
				Matrix3D::Transform_Vector(it->tm, s.pos, &p);
				Matrix3D::Rotate_Vector(it->tm, s.nrm, &nn);
				o->x = p.X; o->y = p.Y; o->z = p.Z;
				o->nx = nn.X; o->ny = nn.Y; o->nz = nn.Z;
				o->diffuse = s.color;
				o->u1 = o->v1 = o->u2 = o->v2 = 0.0f;
			}
		}
		DynamicIBAccessClass ib(BUFFER_TYPE_DYNAMIC_DX8, (unsigned short)n);
		{
			DynamicIBAccessClass::WriteLockClass lock(&ib);
			unsigned short *o = lock.Get_Index_Array();
			for (Int i = 0; i < n; ++i)
				o[i] = (unsigned short)i;
		}
		DX8Wrapper::Set_Shader(shader);
		DX8Wrapper::Set_Material(nullptr);
		DX8Wrapper::Set_Texture(0, nullptr);
		DX8Wrapper::Set_Texture(1, nullptr);
		DX8Wrapper::Set_Transform(D3DTS_WORLD, Matrix3D(true));
		DX8Wrapper::Set_Vertex_Buffer(vb);
		DX8Wrapper::Set_Index_Buffer(ib, 0);
		if (!DX8Wrapper::Set_Program(prog))
			break;
		DX8Wrapper::Apply_Render_State_Changes();
		if (DX8Wrapper::Get_Program() != prog)
			break;
		Matrix4x4 view, proj, world(true);
		DX8Wrapper::Get_Transform(D3DTS_VIEW, view);
		DX8Wrapper::Get_Transform(D3DTS_PROJECTION, proj);
		const Bool fogOn = DX8Wrapper::Get_DX8_Render_State(D3DRS_FOGENABLE) != FALSE;
		const float fs = std::bit_cast<float>((unsigned)DX8Wrapper::Get_DX8_Render_State(D3DRS_FOGSTART));
		const float fe = std::bit_cast<float>((unsigned)DX8Wrapper::Get_DX8_Render_State(D3DRS_FOGEND));
		const Vector4 fog(fs, fe, fabsf(fe - fs) > 1e-6f ? 1.0f / (fe - fs) : 0.0f, fogOn ? 1.0f : 0.0f);
		const Vector4 mode(DX8Wrapper::Get_DX8_Render_State(D3DRS_RANGEFOGENABLE) ? 1.0f : 0.0f, 0.0f, 0.0f, 0.0f);
		DX8Wrapper::Set_VS_Matrix(SM3_VS_WORLD, world);
		DX8Wrapper::Set_VS_Matrix(SM3_VS_FEATURE_BASE, view);
		DX8Wrapper::Set_VS_Matrix(SM3_VS_FEATURE_BASE + 4, proj);
		DX8Wrapper::Set_VS_Constants(SM3_VS_FOG_PARAMS, &fog, 1);
		DX8Wrapper::Set_VS_Constants(SM3_VS_FEATURE_BASE + 8, &mode, 1);
		const DWORD fc = DX8Wrapper::Get_DX8_Render_State(D3DRS_FOGCOLOR);
		const Vector4 fogColor(((fc >> 16) & 0xff) / 255.0f, ((fc >> 8) & 0xff) / 255.0f, (fc & 0xff) / 255.0f, fogOn ? 1.0f : 0.0f);
		DX8Wrapper::Set_PS_Constants(SM3_PS_FOG_COLOR, &fogColor, 1);
		const Coord3D &lp = TheGlobalData->m_terrainLightPos[0];
		Vector3 sun(-lp.x, -lp.y, -lp.z);
		sun.Normalize();
		const RGBColor &sd = TheGlobalData->m_terrainDiffuse[0], &am = TheGlobalData->m_terrainAmbient[0];
		Vector4 ps[6];
		ps[0].Set(it->pos.X, it->pos.Y, it->pos.Z, it->radius);
		ps[1].Set(it->nrm.X, it->nrm.Y, it->nrm.Z, thickness(it->radius));
		ps[2].Set(sun.X, sun.Y, sun.Z, 0.0f);
		ps[3].Set(sd.red, sd.green, sd.blue, 0.0f);
		ps[4].Set(eye.X, eye.Y, eye.Z, 1.0f);
		ps[5].Set(am.red, am.green, am.blue, s_debug ? 1.0f : 0.0f);
		DX8Wrapper::Set_PS_Constants(SM3_PS_FEATURE_BASE, ps, 6);
		DX8Wrapper::Draw_Triangles(0, (unsigned short)(n / 3), 0, (unsigned short)n);
	}
	DX8Wrapper::Clear_Program();
	DX8Wrapper::Set_Vertex_Buffer(nullptr);
	DX8Wrapper::Set_Index_Buffer(nullptr, 0);
	ShaderClass::Invalidate();
}
