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

// FILE: W3DLightSplat.cpp ////////////////////////////////////////////////////
// GeneralsX @feature dhaap 27/11/2026 Explosion light splats (Phase 3A-1), see W3DLightSplat.h.
// Client-side visuals only: reads the dynamic light list, never game logic.

#include "W3DDevice/GameClient/W3DLightSplat.h"

#include <math.h>

#include "Common/Debug.h"
#include "Common/GameMemory.h"
#include "Common/GameType.h"
#include "Common/GlobalData.h"
#include "Common/MapObject.h"
#include "W3DDevice/GameClient/W3DDynamicLight.h"
#include "W3DDevice/GameClient/WorldHeightMap.h"
#include "WW3D2/dx8wrapper.h"
#include "WW3D2/dx8vertexbuffer.h"
#include "WW3D2/dx8indexbuffer.h"
#include "WW3D2/shader.h"
#include "WW3D2/surfaceclass.h"
#include "WW3D2/texture.h"
#include "WW3D2/vertmaterial.h"
#include "WW3D2/ww3d.h"

namespace
{
	// Tuning
	const Int SPLAT_TEXTURE_SIZE = 64;
	// GeneralsX @feature dhaap 30/11/2026 tuned on GX_TEST_FX captures: at 0.8 / 150 a Daisy Cutter or MOAB
	// covered the view with an evenly lit orange disc (worst over a black scorch); smaller, with a peaked profile
	// (texture below) and a faster fading tail (intensity^1.5) it reads as a hot centre fading into the ground.
	const Real SPLAT_RADIUS_SCALE = 0.6f;	///< splat radius relative to the light's current attenuation range
	const Real SPLAT_MIN_RADIUS = 15.0f;
	const Real SPLAT_MAX_RADIUS = 120.0f;	///< keeps one splat at <= 33x33 vertices
	const Real SPLAT_GAIN = 0.8f;	///< peak additive brightness
	const Real SPLAT_MIN_INTENSITY = 0.01f;
	const Real SPLAT_TINT_WARMTH = 0.55f;	///< 0 = pure light colour, 1 = pure warm orange
	// GeneralsX @feature dhaap 30/11/2026 ModernExplosionPunch: a small, hot, near-white core splat during the first
	// FLASH_MS of a pulse. It pushes the ground under the blast above the bloom extract threshold (luma 0.7), so the
	// bloom shows a short flash instead of only a warm tint.
	const Real FLASH_MS = 160.0f;
	const Real FLASH_RADIUS_SCALE = 0.22f;	///< of the light's attenuation range
	const Real FLASH_MIN_RADIUS = 10.0f;
	const Real FLASH_MAX_RADIUS = 35.0f;
	const Real FLASH_GAIN = 1.0f;
	const Int MAX_SPLAT_VERTEX = 32768;
	const Int MAX_SPLAT_INDEX = 65535;

	struct SplatInfo
	{
		Real x;
		Real y;
		Real radius;
		Real weight;	///< sort key and brightness (0..1)
		UnsignedInt diffuse;
	};

	TextureClass *s_splatTexture = nullptr;
	Bool s_splatTextureFailed = false;

	Real clamp01(Real v)
	{
		return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v);
	}

	// Heightmap vertex height; x/y are border-relative cell coordinates (as in W3DScorch).
	Real getMapHeight(WorldHeightMap &map, Int x, Int y)
	{
		x += map.getBorderSizeInline();
		y += map.getBorderSizeInline();
		if (x < 0) x = 0;
		if (y < 0) y = 0;
		if (x > map.getXExtent() - 1) x = map.getXExtent() - 1;
		if (y > map.getYExtent() - 1) y = map.getYExtent() - 1;
		return map.getDataPtr()[x + y * map.getXExtent()] * MAP_HEIGHT_SCALE;
	}

	// Radial glow: smooth (1 - r^2)^2 falloff, white-yellow core, warm rim. The vertex colour carries the
	// per-light tint and the current intensity; the border texels are black so CLAMP addressing is safe.
	TextureClass *getSplatTexture()
	{
		if (s_splatTexture != nullptr || s_splatTextureFailed)
			return s_splatTexture;

		TextureClass *tex = NEW_REF(TextureClass, (SPLAT_TEXTURE_SIZE, SPLAT_TEXTURE_SIZE, WW3D_FORMAT_A8R8G8B8, MIP_LEVELS_1));
		SurfaceClass *surface = tex ? tex->Get_Surface_Level() : nullptr;
		if (surface == nullptr || surface->Get_Bytes_Per_Pixel() != 4)
		{
			REF_PTR_RELEASE(surface);
			REF_PTR_RELEASE(tex);
			s_splatTextureFailed = true;
			DEBUG_LOG(("[LIGHT_SPLAT] Unable to create the light splat texture, splats disabled"));
			return nullptr;
		}

		int pitch = 0;
		UnsignedByte *bits = (UnsignedByte *)surface->Lock(&pitch);
		if (bits == nullptr)
		{
			REF_PTR_RELEASE(surface);
			REF_PTR_RELEASE(tex);
			s_splatTextureFailed = true;
			return nullptr;
		}
		const Real half = SPLAT_TEXTURE_SIZE * 0.5f;
		const Real rimRadius = half - 1.0f;
		for (Int y = 0; y < SPLAT_TEXTURE_SIZE; ++y)
		{
			UnsignedInt *row = (UnsignedInt *)(bits + y * pitch);
			for (Int x = 0; x < SPLAT_TEXTURE_SIZE; ++x)
			{
				const Real dx = (x + 0.5f - half) / rimRadius;
				const Real dy = (y + 0.5f - half) / rimRadius;
				const Real r2 = dx * dx + dy * dy;
				Real f = 1.0f - r2;
				f = (f > 0.0f) ? f * f * f : 0.0f;	// GeneralsX @feature dhaap 30/11/2026 cubed (was squared): peaked, softer shoulder
				// core -> white-yellow, rim -> warm orange
				const Real core = f * f;
				const Real red = f;
				const Real green = f * (0.62f + 0.33f * core);
				const Real blue = f * (0.30f + 0.45f * core);
				const UnsignedInt a = (UnsignedInt)(f * 255.0f + 0.5f);
				const UnsignedInt cr = (UnsignedInt)(clamp01(red) * 255.0f + 0.5f);
				const UnsignedInt cg = (UnsignedInt)(clamp01(green) * 255.0f + 0.5f);
				const UnsignedInt cb = (UnsignedInt)(clamp01(blue) * 255.0f + 0.5f);
				row[x] = (a << 24) | (cr << 16) | (cg << 8) | cb;
			}
		}
		surface->Unlock();
		REF_PTR_RELEASE(surface);

		tex->Get_Filter().Set_U_Addr_Mode(TextureFilterClass::TEXTURE_ADDRESS_CLAMP);
		tex->Get_Filter().Set_V_Addr_Mode(TextureFilterClass::TEXTURE_ADDRESS_CLAMP);
		tex->Get_Filter().Set_Mip_Mapping(TextureFilterClass::FILTER_TYPE_NONE);
		s_splatTexture = tex;
		return s_splatTexture;
	}

	// Vertex range covered by a splat (border-relative cell coordinates, max exclusive), clamped like W3DScorch.
	Bool getSplatExtent(const WorldHeightMap &map, const SplatInfo &s, Int &minX, Int &minY, Int &maxX, Int &maxY)
	{
		minX = REAL_TO_INT_FLOOR((s.x - s.radius) / MAP_XY_FACTOR);
		minY = REAL_TO_INT_FLOOR((s.y - s.radius) / MAP_XY_FACTOR);
		maxX = REAL_TO_INT_CEIL((s.x + s.radius) / MAP_XY_FACTOR) + 1;
		maxY = REAL_TO_INT_CEIL((s.y + s.radius) / MAP_XY_FACTOR) + 1;
		const Int border = map.getBorderSizeInline();
		if (minX < -border) minX = -border;
		if (minY < -border) minY = -border;
		if (maxX > map.getXExtent() - border) maxX = map.getXExtent() - border;
		if (maxY > map.getYExtent() - border) maxY = map.getYExtent() - border;
		return (maxX - minX) >= 2 && (maxY - minY) >= 2;
	}
}

void W3DLightSplats::releaseResources()
{
	REF_PTR_RELEASE(s_splatTexture);
	s_splatTextureFailed = false;
}

void W3DLightSplats::drawLightSplats(WorldHeightMap &map, RefRenderObjListClass *dynamicLights)
{
	if (dynamicLights == nullptr || map.getDataPtr() == nullptr)
		return;

	// 1. Collect the brightest active modern pulses (insertion into a small sorted array).
	SplatInfo splats[MAX_LIGHT_SPLATS];
	Int numSplats = 0;
	const Vector3 warm(1.0f, 0.55f, 0.22f);
	const Bool punch = TheGlobalData && TheGlobalData->isModernExplosionPunch();
	const UnsignedInt nowMs = WW3D::Get_Logic_Time_Milliseconds();
	// keep the MAX_LIGHT_SPLATS heaviest
	auto insertSplat = [&](Real x, Real y, Real r, Real weight, UnsignedInt diffuse)
	{
		Int slot = numSplats;
		if (numSplats == MAX_LIGHT_SPLATS)
		{
			if (weight <= splats[numSplats - 1].weight)
				return;
			slot = numSplats - 1;
		}
		else
		{
			++numSplats;
		}
		while (slot > 0 && splats[slot - 1].weight < weight)
		{
			splats[slot] = splats[slot - 1];
			--slot;
		}
		splats[slot].x = x;
		splats[slot].y = y;
		splats[slot].radius = r;
		splats[slot].weight = weight;
		splats[slot].diffuse = diffuse;
	};
	RefRenderObjListIterator it(dynamicLights);
	for (it.First(); !it.Is_Done(); it.Next())
	{
		W3DDynamicLight *light = (W3DDynamicLight *)it.Peek_Obj();
		if (!light->isEnabled() || !light->isModernPulse())
			continue;
		const Real intensity = light->getPulseIntensity();
		if (intensity < SPLAT_MIN_INTENSITY)
			continue;

		const Vector3 pos = light->Get_Position();
		Real radius = light->Get_Attenuation_Range() * SPLAT_RADIUS_SCALE;
		if (radius < SPLAT_MIN_RADIUS) radius = SPLAT_MIN_RADIUS;
		if (radius > SPLAT_MAX_RADIUS) radius = SPLAT_MAX_RADIUS;

		// Lights high above the ground (air bursts) splat less.
		const Real groundZ = getMapHeight(map, REAL_TO_INT_FLOOR(pos.X / MAP_XY_FACTOR + 0.5f), REAL_TO_INT_FLOOR(pos.Y / MAP_XY_FACTOR + 0.5f));
		Real heightFade = 1.0f - (pos.Z - groundZ) / radius;
		// GeneralsX @feature dhaap 08/12/2026 ModernFireLights: a fire on a roof still glows on the ground around the building
		if (light->isExternalGlow())
			heightFade = 1.0f - 0.3f * (pos.Z - groundZ) / radius;
		heightFade = clamp01(heightFade);
		if (heightFade <= 0.0f)
			continue;

		// Tint: the INI pulse colour (normalised) pulled towards warm orange; dim pulse colours give dimmer splats.
		const Vector3 &base = light->getPulseColor();
		Real maxC = base.X;
		if (base.Y > maxC) maxC = base.Y;
		if (base.Z > maxC) maxC = base.Z;
		if (maxC <= 0.0f)
			continue;
		const Vector3 tint = (base / maxC) * (1.0f - SPLAT_TINT_WARMTH) + warm * SPLAT_TINT_WARMTH;
		const Real colorWeight = maxC < 0.35f ? 0.35f : (maxC > 1.0f ? 1.0f : maxC);
		const Real weight = intensity * sqrtf(intensity) * heightFade * colorWeight;	// GeneralsX @feature dhaap 30/11/2026 intensity^1.5
		const Real b = weight * SPLAT_GAIN;
		const UnsignedInt diffuse = DX8Wrapper::Convert_Color_Clamp(Vector4(tint.X * b, tint.Y * b, tint.Z * b, 1.0f));

		insertSplat(pos.X, pos.Y, radius, weight, diffuse);

		// GeneralsX @feature dhaap 30/11/2026 ModernExplosionPunch flash core (sorted above every glow while it lasts)
		if (punch && !light->isExternalGlow())	// GeneralsX @feature dhaap 08/12/2026 ModernFireLights: no flash core on fires
		{
			const UnsignedInt ageMs = nowMs - light->getPulseStartMs();
			if ((Real)ageMs < FLASH_MS)
			{
				const Real f = 1.0f - (Real)ageMs / FLASH_MS;
				const Real flash = f * f * heightFade * colorWeight * FLASH_GAIN;
				Real coreRadius = light->Get_Attenuation_Range() * FLASH_RADIUS_SCALE;
				if (coreRadius < FLASH_MIN_RADIUS) coreRadius = FLASH_MIN_RADIUS;
				if (coreRadius > FLASH_MAX_RADIUS) coreRadius = FLASH_MAX_RADIUS;
				const UnsignedInt coreDiffuse = DX8Wrapper::Convert_Color_Clamp(Vector4(flash, flash * 0.93f, flash * 0.8f, 1.0f));
				insertSplat(pos.X, pos.Y, coreRadius, 1.0f + flash, coreDiffuse);
			}
		}
	}
	if (numSplats == 0)
		return;

	TextureClass *texture = getSplatTexture();
	if (texture == nullptr)
		return;

	// 2. Size the dynamic buffers (brightest first, drop what does not fit).
	Int totalVertices = 0;
	Int totalIndices = 0;
	Int numDrawn = 0;
	for (Int s = 0; s < numSplats; ++s)
	{
		Int minX, minY, maxX, maxY;
		if (!getSplatExtent(map, splats[s], minX, minY, maxX, maxY))
		{
			splats[s].weight = -1.0f;	// skipped
			continue;
		}
		const Int verts = (maxX - minX) * (maxY - minY);
		const Int indices = 6 * (maxX - minX - 1) * (maxY - minY - 1);
		if (totalVertices + verts > MAX_SPLAT_VERTEX || totalIndices + indices > MAX_SPLAT_INDEX)
		{
			splats[s].weight = -1.0f;
			continue;
		}
		totalVertices += verts;
		totalIndices += indices;
		++numDrawn;
	}
	if (numDrawn == 0 || totalIndices == 0)
		return;

	// 3. Build terrain-conforming grids (same vertices and triangle split as the terrain, see W3DScorch),
	// floated slightly above the scorch marks.
	DynamicVBAccessClass vbAccess(BUFFER_TYPE_DYNAMIC_DX8, dynamic_fvf_type, (unsigned short)totalVertices);
	DynamicIBAccessClass ibAccess(BUFFER_TYPE_DYNAMIC_DX8, (unsigned short)totalIndices);
	Int numVertices = 0;
	Int numIndices = 0;
	{
		DynamicVBAccessClass::WriteLockClass vbLock(&vbAccess);
		DynamicIBAccessClass::WriteLockClass ibLock(&ibAccess);
		VertexFormatXYZNDUV2 *vb = vbLock.Get_Formatted_Vertex_Array();
		UnsignedShort *ib = ibLock.Get_Index_Array();
		if (vb == nullptr || ib == nullptr)
			return;

		const Real amtToFloat = MAP_HEIGHT_SCALE / 5;	// scorches float MAP_HEIGHT_SCALE/10
		const Int border = map.getBorderSizeInline();
		for (Int s = 0; s < numSplats; ++s)
		{
			const SplatInfo &splat = splats[s];
			if (splat.weight < 0.0f)
				continue;
			Int minX, minY, maxX, maxY;
			if (!getSplatExtent(map, splat, minX, minY, maxX, maxY))
				continue;

			const Int startVertex = numVertices;
			const Real invDiameter = 1.0f / (2.0f * splat.radius);
			for (Int j = minY; j < maxY; ++j)
			{
				for (Int i = minX; i < maxX; ++i)
				{
					const Real X = i * MAP_XY_FACTOR;
					const Real Y = j * MAP_XY_FACTOR;
					vb->x = X;
					vb->y = Y;
					vb->z = getMapHeight(map, i, j) + amtToFloat;
					vb->nx = 0.0f;
					vb->ny = 0.0f;
					vb->nz = 1.0f;
					vb->diffuse = splat.diffuse;
					vb->u1 = 0.5f + (X - splat.x) * invDiameter;
					vb->v1 = 0.5f + (Y - splat.y) * invDiameter;
					vb->u2 = 0.0f;
					vb->v2 = 0.0f;
					++vb;
					++numVertices;
				}
			}

			const Int stride = maxX - minX;
			for (Int j = 0; j < maxY - minY - 1; ++j)
			{
				for (Int i = 0; i < maxX - minX - 1; ++i)
				{
					const Int v0 = startVertex + j * stride + i;
					if (map.getFlipState(i + minX + border, j + minY + border))
					{
						*ib++ = v0 + 1;
						*ib++ = v0 + stride;
						*ib++ = v0;
						*ib++ = v0 + 1;
						*ib++ = v0 + 1 + stride;
						*ib++ = v0 + stride;
					}
					else
					{
						*ib++ = v0;
						*ib++ = v0 + 1 + stride;
						*ib++ = v0 + stride;
						*ib++ = v0;
						*ib++ = v0 + 1;
						*ib++ = v0 + 1 + stride;
					}
					numIndices += 6;
				}
			}
		}
	}
	if (numIndices == 0)
		return;

	// 4. Additive, depth-tested, no depth write; fog scales the fragment to black (correct for additive).
	if (DX8Wrapper::Get_Program() != nullptr)
		DX8Wrapper::Clear_Program();
	ShaderClass::Invalidate();
	DX8Wrapper::Set_Index_Buffer(ibAccess, 0);
	DX8Wrapper::Set_Vertex_Buffer(vbAccess);
	VertexMaterialClass *vmat = VertexMaterialClass::Get_Preset(VertexMaterialClass::PRELIT_DIFFUSE);
	DX8Wrapper::Set_Material(vmat);
	REF_PTR_RELEASE(vmat);
	ShaderClass shader = ShaderClass::_PresetAdditiveShader;
	shader.Set_Fog_Func(ShaderClass::FOG_SCALE_FRAGMENT);
	DX8Wrapper::Set_Shader(shader);
	DX8Wrapper::Set_Texture(0, texture);
	DX8Wrapper::Set_Texture(1, nullptr);
	DX8Wrapper::Draw_Triangles(0, numIndices / 3, 0, numVertices);
}
