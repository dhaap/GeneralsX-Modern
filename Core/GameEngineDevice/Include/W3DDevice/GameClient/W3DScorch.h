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

#pragma once

#include <deque>

#include "WWMath/vector3.h"
#include "Common/GameType.h"

struct VertexFormatXYZDUV1;
class TextureClass;
class DX8IndexBufferClass;
class DX8VertexBufferClass;
class WorldHeightMap;

class W3DScorchInterface
{
public:
	virtual ~W3DScorchInterface() {}

	virtual void allocateBuffers() = 0;
	virtual void freeBuffers() = 0;
	virtual void clearAllScorches() = 0;
	virtual void invalidateBuffers() = 0;
	virtual void invalidateTexture() = 0;
	virtual void addScorch(Vector3 location, Real radius, Scorches type) = 0;
	virtual void drawScorches(WorldHeightMap& map) = 0;
	virtual void keepScorches(Bool restore) = 0;	///< GeneralsX @perf dhaap 26/12/2026 FALSE: remember the marks; TRUE: back to those (hidden pass of the load)
};

class W3DScorch : public W3DScorchInterface
{
public:
	W3DScorch(bool deduplicateScorches);
	virtual ~W3DScorch() override;

	virtual void allocateBuffers() override;    ///< allocate static buffers for drawing scorch marks.
	virtual void freeBuffers() override;    ///< frees up scorch buffers.
	virtual void clearAllScorches() override;
	virtual void invalidateBuffers() override;
	virtual void invalidateTexture() override;
	virtual void addScorch(Vector3 location, Real radius, Scorches type) override;
	/// GeneralsX @feature dhaap 27/12/2026 fuel-air blast: while stockRadius >= 0 the scorches added are burnt ground only (no crater,
	/// drawn as given) and the classic view draws them with stockRadius (0 = not at all); < 0 = as usual
	static void setBurnOnly(Real stockRadius) { s_burnOnlyStock = stockRadius; }
	virtual void drawScorches(WorldHeightMap& map) override;    ///< Draws the scorch mark polygons in m_vertexScorch.
	virtual void keepScorches(Bool restore) override;

private:
	static Real s_burnOnlyStock;
	typedef struct
	{
		Vector3 location;
		Real radius;
		Int scorchType;
		Bool overCrater;	///< GeneralsX @feature dhaap 11/12/2026 ModernCraters: drawn thinner, the relief shows through
		Real stockRadius;	///< GeneralsX @feature dhaap 24/12/2026 GraphicsMaster: radius in the classic view
	} TScorch;

	enum
	{
		MAX_SCORCH_VERTEX = 32768,
		MAX_SCORCH_INDEX = 65535,
		MAX_SCORCH_MARKS = 500,
		SCORCH_MARKS_IN_TEXTURE = 9,
		SCORCH_PER_ROW = 3,
	};

	enum WriteScorchResult
	{
		SCORCH_WRITTEN,
		SCORCH_SKIPPED,
		SCORCH_BUFFER_FULL,
	};

	TScorch *findDuplicate(const TScorch& scorch);	///< a mark of the same type and size at the same spot
	void updateScorches(WorldHeightMap& map);    ///< Update m_vertexScorch and m_indexScorch so all scorches will be drawn.
	WriteScorchResult writeScorchToBuffer(const TScorch& scorch, WorldHeightMap& map, UnsignedInt diffuse,
	                                      VertexFormatXYZDUV1* curVb, UnsignedShort* curIb);

	// GeneralsX @feature dhaap 11/12/2026 ModernCraters: lit crater decals under big blast scorches (visual only; the height
	// map, pathing and line of sight are never touched). A CPU-baked lighting texture (bowl, raised rim, ejecta, debris; 2 depths
	// x 2 shapes) is multiplied 2x onto the terrain already drawn, so the crater takes the material underneath.
	struct TCrater
	{
		Vector3 location;
		Real radius;
		Int cell;
	};
	enum
	{
		MAX_CRATERS = 64,
		MAX_CRATER_VERTEX = 16384,
		MAX_CRATER_INDEX = 65535,
	};
	Bool addCrater(const Vector3 &location, Real scorchRadius);	///< true when the scorch got a crater
	void drawCraters(WorldHeightMap &map);
	void updateCraters(WorldHeightMap &map, Bool sm3);
	Bool bakeCraterTexture();
	// GeneralsX @feature dhaap 12/12/2026 ModernCraters per-pixel lighting (SM3): relief texture (normal, sky visibility,
	// height) lit in CraterPS by the sun, the sun shadow map and a height-field self shadow; the baked texture is the
	// fixed-function fallback.
	Bool bakeCraterRelief();
	Bool craterProgramReady();
	Bool drawCratersSM3();
	TextureClass* m_craterRelief;
	Bool m_craterVertsSM3;	///< the vertex buffer holds the SM3 layout (raw decal coordinates, cell in the vertex alpha)
	std::deque<TCrater> m_craters;
	DX8VertexBufferClass* m_vertexCrater;
	DX8IndexBufferClass* m_indexCrater;
	TextureClass* m_craterTexture;
	Int m_curNumCraterVertices;
	Int m_curNumCraterIndices;
	Bool m_needCraterRecompute;
	Vector3 m_craterSunDir;		///< sun direction the texture was baked for

	DX8VertexBufferClass* m_vertexScorch;    ///< Scorch vertex buffer.
	DX8IndexBufferClass* m_indexScorch;    ///< indices defining a triangles for the scorch drawing.
	TextureClass* m_scorchTexture;    ///< Scorch mark texture
	Int m_curNumScorchVertices;    ///< number of vertices used in m_vertexScorch.
	Int m_curNumScorchIndices;    ///< number of indices used in m_indexScorch.
	std::deque<TScorch> m_scorches;
	std::deque<TScorch> m_keptScorches;	///< GeneralsX @perf dhaap 26/12/2026 see keepScorches
	std::deque<TCrater> m_keptCraters;
	Bool m_needBufferRecompute;
	Bool m_builtClassic = FALSE;	///< GeneralsX @feature dhaap 24/12/2026 GraphicsMaster: view the scorch buffers were built for
	Bool m_deduplicateScorches;
};

class W3DScorchDummy : public W3DScorchInterface
{
public:
	virtual void allocateBuffers() override {}
	virtual void freeBuffers() override {}
	virtual void clearAllScorches() override {}
	virtual void invalidateBuffers() override {}
	virtual void invalidateTexture() override {}
	virtual void addScorch(Vector3, Real, Scorches) override {}
	virtual void drawScorches(WorldHeightMap&) override {}
	virtual void keepScorches(Bool) override {}
};
