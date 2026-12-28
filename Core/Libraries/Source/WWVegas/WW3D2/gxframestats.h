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


// FILE: gxframestats.h ///////////////////////////////////////////////////////
// GeneralsX @perf dhaap 29/11/2026 Dev frame-time metric. GX_FRAMESTATS=<seconds> logs every window:
//   [FRAMESTATS] frames=N avg_ms=.. p95_ms=.. max_ms=.. fps=.. | cpu ms/frame: draw=.. shadow=.. ...
// Frame time = interval between W3DDisplay::draw calls (logic + render + present + frame limiter).
// Section timings are CPU-side only (DXVK records/submits on a worker thread, so they show submission cost,
// not GPU time); "present" blocking in End_Render is the best CPU-visible proxy for a GPU-bound frame.
// Unset or 0: Enabled() is a cached false and every scope is a single branch.
///////////////////////////////////////////////////////////////////////////////

#pragma once

#include <chrono>

enum GXFrameSection
{
	GXFS_DRAW = 0,		// whole W3DDisplay::draw
	GXFS_PRERENDER,		// water / projected shadow render targets before the main scene
	GXFS_SHADOW,		// sun shadow map depth pass
	GXFS_TERRAIN,		// HeightMapRenderObjClass::Render
	GXFS_MESH,			// DX8MeshRendererClass::Flush (MeshLit + legacy meshes; includes the shadow caster flush)
	GXFS_POST,			// post-process chain (MSAA resolve, grade, bloom, composite, FXAA)
	GXFS_UI,			// in-game UI
	GXFS_PRESENT,		// WW3D::End_Render (pillarbox blit + Present)
	GXFS_SCENEDEPTH,	// GeneralsX @feature dhaap 30/11/2026 ModernAO camera depth prepass (SceneDepthClass)
	GXFS_COUNT
};

class GXFrameStats
{
public:
	static bool Enabled()
	{
		if (s_enabled < 0)
			Init();
		return s_enabled > 0;
	}
	static void Add(GXFrameSection section, double ms) { s_sectionMs[section] += ms; s_totalMs[section] += ms; }
	// GeneralsX @perf dhaap 27/12/2026 running total since start (never reset), for the GX_DEV "stats" command
	static double Total(GXFrameSection section) { return s_totalMs[section]; }
	static const char *Name(GXFrameSection section);
	// Call once per displayed frame (start of W3DDisplay::draw).
	static void Frame();

private:
	static void Init();
	static int s_enabled;
	static double s_sectionMs[GXFS_COUNT];
	static double s_totalMs[GXFS_COUNT];
};

class GXFrameStatsScope
{
public:
	explicit GXFrameStatsScope(GXFrameSection section) : m_section(section), m_on(GXFrameStats::Enabled())
	{
		if (m_on)
			m_start = std::chrono::steady_clock::now();
	}
	~GXFrameStatsScope()
	{
		if (m_on)
			GXFrameStats::Add(m_section, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - m_start).count());
	}

private:
	GXFrameSection m_section;
	bool m_on;
	std::chrono::steady_clock::time_point m_start;
};
