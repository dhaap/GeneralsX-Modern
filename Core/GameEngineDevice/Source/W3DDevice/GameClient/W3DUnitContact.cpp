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

// FILE: W3DUnitContact.cpp ///////////////////////////////////////////////////
// GeneralsX @feature dhaap 30/11/2026 ModernUnitContact contact occlusion blobs, see W3DUnitContact.h.
// Reads drawables and their objects' geometry; never changes game logic.

#include "W3DDevice/GameClient/W3DUnitContact.h"

#include <math.h>

#include "Common/Debug.h"
#include "Common/GameMemory.h"
#include "Common/GameType.h"
#include "Common/GlobalData.h"
#include "Common/MapObject.h"
#include "GameClient/Drawable.h"
#include "GameClient/GameClient.h"
#include "GameLogic/Object.h"
#include "W3DDevice/GameClient/WorldHeightMap.h"
#include "WW3D2/dx8wrapper.h"
#include "WW3D2/dx8vertexbuffer.h"
#include "WW3D2/dx8indexbuffer.h"
#include "WW3D2/shader.h"
#include "WW3D2/surfaceclass.h"
#include "WW3D2/texture.h"
#include "WW3D2/vertmaterial.h"

namespace
{
	// Tuning (world units). The blob's radii are the footprint's times FOOTPRINT_SCALE, so the occlusion reaches a
	// little past the hull and fades out softly; the profile (texture) is strongest under and right at the hull edge.
	const Int BLOB_TEXTURE_SIZE = 64;
	const Real FOOTPRINT_SCALE = 1.55f;
	const Real MIN_RADIUS = 4.0f;
	const Real MAX_RADIUS = 60.0f;
	const Real VEHICLE_STRENGTH = 0.7f;
	const Real INFANTRY_STRENGTH = 0.55f;
	const Real INFANTRY_MIN_RADIUS = 5.5f;	///< infantry footprints are tiny; keep a readable puddle under the feet
	// aircraft / anything above the ground: the blob widens and fades with height
	const Real AIR_GROW_HEIGHT = 90.0f;	///< radius doubles at this height
	const Real AIR_FADE_HEIGHT = 220.0f;	///< gone at this height
	const Real AIR_STRENGTH = 0.55f;
	const Real GROUND_MAX_HEIGHT = 6.0f;	///< non-aircraft higher than this (bridges, roofs, carried) get no blob
	const Real MIN_OPACITY = 0.02f;
	const Int MAX_VERTEX = 32768;
	const Int MAX_INDEX = 65535;

	struct BlobInfo
	{
		Real x;
		Real y;
		Real ra;	///< radius along the facing
		Real rb;	///< radius across
		Real cs;	///< facing cos / sin
		Real sn;
		Real opacity;
	};

	BlobInfo s_blobs[W3DUnitContacts::MAX_UNIT_CONTACTS];
	TextureClass *s_blobTexture = nullptr;
	Bool s_blobTextureFailed = false;

	Real clamp01(Real v)
	{
		return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v);
	}

	Real smoothstep(Real e0, Real e1, Real x)
	{
		const Real t = clamp01((x - e0) / (e1 - e0));
		return t * t * (3.0f - 2.0f * t);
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

	// Occlusion profile in alpha (rgb black): flat-ish core under the hull, soft shoulder past the footprint edge
	// (r = 1 / FOOTPRINT_SCALE), zero at the rim so CLAMP addressing is safe.
	TextureClass *getBlobTexture()
	{
		if (s_blobTexture != nullptr || s_blobTextureFailed)
			return s_blobTexture;

		TextureClass *tex = NEW_REF(TextureClass, (BLOB_TEXTURE_SIZE, BLOB_TEXTURE_SIZE, WW3D_FORMAT_A8R8G8B8, MIP_LEVELS_1));
		SurfaceClass *surface = tex ? tex->Get_Surface_Level() : nullptr;
		if (surface == nullptr || surface->Get_Bytes_Per_Pixel() != 4)
		{
			REF_PTR_RELEASE(surface);
			REF_PTR_RELEASE(tex);
			s_blobTextureFailed = true;
			DEBUG_LOG(("[UNIT_CONTACT] Unable to create the contact blob texture, blobs disabled"));
			return nullptr;
		}
		int pitch = 0;
		UnsignedByte *bits = (UnsignedByte *)surface->Lock(&pitch);
		if (bits == nullptr)
		{
			REF_PTR_RELEASE(surface);
			REF_PTR_RELEASE(tex);
			s_blobTextureFailed = true;
			return nullptr;
		}
		const Real half = BLOB_TEXTURE_SIZE * 0.5f;
		const Real rimRadius = half - 1.0f;
		for (Int y = 0; y < BLOB_TEXTURE_SIZE; ++y)
		{
			UnsignedInt *row = (UnsignedInt *)(bits + y * pitch);
			for (Int x = 0; x < BLOB_TEXTURE_SIZE; ++x)
			{
				const Real dx = (x + 0.5f - half) / rimRadius;
				const Real dy = (y + 0.5f - half) / rimRadius;
				const Real r = sqrtf(dx * dx + dy * dy);
				Real f = 1.0f - smoothstep(0.45f, 1.0f, r);
				f = f * sqrtf(f);
				const UnsignedInt a = (UnsignedInt)(clamp01(f) * 255.0f + 0.5f);
				row[x] = (a << 24);
			}
		}
		surface->Unlock();
		REF_PTR_RELEASE(surface);

		tex->Get_Filter().Set_U_Addr_Mode(TextureFilterClass::TEXTURE_ADDRESS_CLAMP);
		tex->Get_Filter().Set_V_Addr_Mode(TextureFilterClass::TEXTURE_ADDRESS_CLAMP);
		tex->Get_Filter().Set_Mip_Mapping(TextureFilterClass::FILTER_TYPE_NONE);
		s_blobTexture = tex;
		return s_blobTexture;
	}

	// Vertex range covered by a blob (border-relative cell coordinates, max exclusive), clamped like W3DScorch.
	Bool getBlobExtent(const WorldHeightMap &map, const BlobInfo &b, Int &minX, Int &minY, Int &maxX, Int &maxY)
	{
		const Real r = (b.ra > b.rb) ? b.ra : b.rb;
		minX = REAL_TO_INT_FLOOR((b.x - r) / MAP_XY_FACTOR);
		minY = REAL_TO_INT_FLOOR((b.y - r) / MAP_XY_FACTOR);
		maxX = REAL_TO_INT_CEIL((b.x + r) / MAP_XY_FACTOR) + 1;
		maxY = REAL_TO_INT_CEIL((b.y + r) / MAP_XY_FACTOR) + 1;
		const Int border = map.getBorderSizeInline();
		if (minX < -border) minX = -border;
		if (minY < -border) minY = -border;
		if (maxX > map.getXExtent() - border) maxX = map.getXExtent() - border;
		if (maxY > map.getYExtent() - border) maxY = map.getYExtent() - border;
		return (maxX - minX) >= 2 && (maxY - minY) >= 2;
	}
}

void W3DUnitContacts::releaseResources()
{
	REF_PTR_RELEASE(s_blobTexture);
	s_blobTextureFailed = false;
}

void W3DUnitContacts::drawUnitContacts(WorldHeightMap &map)
{
	if (TheGameClient == nullptr || map.getDataPtr() == nullptr)
		return;

	// 1. Collect the visible mobile units.
	Int numBlobs = 0;
	for (Drawable *draw = TheGameClient->firstDrawable(); draw != nullptr && numBlobs < MAX_UNIT_CONTACTS; draw = draw->getNextDrawable())
	{
		const Object *obj = draw->getObject();
		if (obj == nullptr || obj->isKindOf(KINDOF_STRUCTURE) || obj->isKindOf(KINDOF_PROJECTILE))
			continue;
		const Bool aircraft = obj->isKindOf(KINDOF_AIRCRAFT);
		const Bool infantry = obj->isKindOf(KINDOF_INFANTRY);
		if (!aircraft && !infantry && !obj->isKindOf(KINDOF_VEHICLE))
			continue;
		if (draw->isDrawableEffectivelyHidden() || draw->getFullyObscuredByShroud() || !draw->isVisible())
			continue;

		const GeometryInfo &geom = obj->getGeometryInfo();
		Real ra = geom.getMajorRadius();
		Real rb = (geom.getGeomType() == GEOMETRY_BOX) ? geom.getMinorRadius() : ra;
		if (ra <= 0.0f || rb <= 0.0f)
			continue;
		ra *= FOOTPRINT_SCALE;
		rb *= FOOTPRINT_SCALE;
		Real strength = VEHICLE_STRENGTH;
		if (infantry)
		{
			strength = INFANTRY_STRENGTH;
			if (ra < INFANTRY_MIN_RADIUS) ra = INFANTRY_MIN_RADIUS;
			if (rb < INFANTRY_MIN_RADIUS) rb = INFANTRY_MIN_RADIUS;
		}

		Real height = draw->getHeightAboveTerrain();
		if (height < 0.0f) height = 0.0f;
		if (aircraft)
		{
			const Real grow = 1.0f + height / AIR_GROW_HEIGHT;
			ra *= grow;
			rb *= grow;
			const Real fade = clamp01(1.0f - height / AIR_FADE_HEIGHT);
			// parked aircraft are vehicles on the ground; in the air the blob is a fainter, wider drop shadow
			strength = (height < GROUND_MAX_HEIGHT) ? VEHICLE_STRENGTH : AIR_STRENGTH * fade * fade;
		}
		else if (height > GROUND_MAX_HEIGHT)
		{
			continue;
		}
		if (strength < MIN_OPACITY)
			continue;
		if (ra < MIN_RADIUS) ra = MIN_RADIUS;
		if (rb < MIN_RADIUS) rb = MIN_RADIUS;
		if (ra > MAX_RADIUS) ra = MAX_RADIUS;
		if (rb > MAX_RADIUS) rb = MAX_RADIUS;

		const Coord3D *pos = draw->getPosition();
		const Real angle = draw->getOrientation();
		BlobInfo &b = s_blobs[numBlobs++];
		b.x = pos->x;
		b.y = pos->y;
		b.ra = ra;
		b.rb = rb;
		b.cs = cosf(angle);
		b.sn = sinf(angle);
		b.opacity = strength;
	}
	if (numBlobs == 0)
		return;

	TextureClass *texture = getBlobTexture();
	if (texture == nullptr)
		return;

	// 2. Size the dynamic buffers (drop what does not fit).
	Int totalVertices = 0;
	Int totalIndices = 0;
	for (Int s = 0; s < numBlobs; ++s)
	{
		Int minX, minY, maxX, maxY;
		if (!getBlobExtent(map, s_blobs[s], minX, minY, maxX, maxY))
		{
			s_blobs[s].opacity = -1.0f;
			continue;
		}
		const Int verts = (maxX - minX) * (maxY - minY);
		const Int indices = 6 * (maxX - minX - 1) * (maxY - minY - 1);
		if (totalVertices + verts > MAX_VERTEX || totalIndices + indices > MAX_INDEX)
		{
			s_blobs[s].opacity = -1.0f;
			continue;
		}
		totalVertices += verts;
		totalIndices += indices;
	}
	if (totalIndices == 0)
		return;

	// 3. Terrain-conforming grids (same vertices and triangle split as the terrain, see W3DScorch); the texture
	// coordinates are the vertex position in the blob's rotated, normalised ellipse frame.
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

		const Real amtToFloat = MAP_HEIGHT_SCALE / 8;	// scorches float MAP_HEIGHT_SCALE/10, light splats /5
		const Int border = map.getBorderSizeInline();
		for (Int s = 0; s < numBlobs; ++s)
		{
			const BlobInfo &blob = s_blobs[s];
			if (blob.opacity < 0.0f)
				continue;
			Int minX, minY, maxX, maxY;
			if (!getBlobExtent(map, blob, minX, minY, maxX, maxY))
				continue;

			const Int startVertex = numVertices;
			const Real invA = 0.5f / blob.ra;
			const Real invB = 0.5f / blob.rb;
			const UnsignedInt diffuse = ((UnsignedInt)(clamp01(blob.opacity) * 255.0f + 0.5f) << 24) | 0x00ffffff;
			for (Int j = minY; j < maxY; ++j)
			{
				for (Int i = minX; i < maxX; ++i)
				{
					const Real X = i * MAP_XY_FACTOR;
					const Real Y = j * MAP_XY_FACTOR;
					const Real dx = X - blob.x;
					const Real dy = Y - blob.y;
					vb->x = X;
					vb->y = Y;
					vb->z = getMapHeight(map, i, j) + amtToFloat;
					vb->nx = 0.0f;
					vb->ny = 0.0f;
					vb->nz = 1.0f;
					vb->diffuse = diffuse;
					vb->u1 = 0.5f + (dx * blob.cs + dy * blob.sn) * invA;
					vb->v1 = 0.5f + (dy * blob.cs - dx * blob.sn) * invB;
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

	// 4. dest * (1 - alpha): depth-tested, no depth write; no fog (the fragment colour does not reach the target).
	if (DX8Wrapper::Get_Program() != nullptr)
		DX8Wrapper::Clear_Program();
	ShaderClass::Invalidate();
	DX8Wrapper::Set_Index_Buffer(ibAccess, 0);
	DX8Wrapper::Set_Vertex_Buffer(vbAccess);
	VertexMaterialClass *vmat = VertexMaterialClass::Get_Preset(VertexMaterialClass::PRELIT_DIFFUSE);
	DX8Wrapper::Set_Material(vmat);
	REF_PTR_RELEASE(vmat);
	ShaderClass shader = ShaderClass::_PresetAlphaShader;
	shader.Set_Src_Blend_Func(ShaderClass::SRCBLEND_ZERO);
	shader.Set_Dst_Blend_Func(ShaderClass::DSTBLEND_ONE_MINUS_SRC_ALPHA);
	shader.Set_Fog_Func(ShaderClass::FOG_DISABLE);
	DX8Wrapper::Set_Shader(shader);
	DX8Wrapper::Set_Texture(0, texture);
	DX8Wrapper::Set_Texture(1, nullptr);
	DX8Wrapper::Draw_Triangles(0, numIndices / 3, 0, numVertices);
}
