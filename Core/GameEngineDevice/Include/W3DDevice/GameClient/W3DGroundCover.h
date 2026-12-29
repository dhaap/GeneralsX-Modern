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

// FILE: W3DGroundCover.h ////////////////////////////////////////////////////
// GeneralsX @feature dhaap 10/12/2026 ModernGroundCover: procedural ground scatter.
// Grass tufts, scrub, pebbles, small rocks and dry twigs over the terrain, so empty plains stop looking bare.
//  - Meshes are generated in code at first use (tapered blade clusters, noise-displaced low-poly rocks, twig prisms).
//  - Placement per height map cell from the terrain type of the cell (texture class -> material set of
//    gxtm_materials.txt, the same table as ModernTerrainMaterials / the s15 material id map; keyword fallback without
//    it), the slope and a deterministic hash of the cell; a low-frequency clump noise makes patches, densities are
//    interpolated between cells so patch borders do not follow the cell grid. Kept clear of water, roads (map road
//    segments), structures and other immobile non-plant objects (their footprints, refreshed about once a second).
//  - Per frame: chunks in the view, density LOD by distance (a stable random rank per instance, instances shrink out
//    instead of popping), SM3 stream-frequency instancing (one draw per mesh kind), wind sway from the ModernWind
//    breeze (TreeWind.hlsli constants), terrain lights, sun shadow map + cloud shade, fog, shroud, G-buffer twin.
// Client-side visuals only: reads the height map, map objects and drawables, never writes game logic.
//////////////////////////////////////////////////////////////////////////////

#pragma once

class CameraClass;
class BaseHeightMapRenderObjClass;

class W3DGroundCover
{
public:
	/// main scene, after the terrain / roads / props (opaque, inside the G-buffer phase). No-op unless the option is on.
	static void draw(CameraClass &camera, BaseHeightMapRenderObjClass &terrain);
	/// map unload: drop the placement (rebuilt for the next map on first draw)
	static void reset();
	/// GeneralsX @feature dhaap 28/12/2026 the cover inside this circle is burnt off for the rest of the match (nuclear and fuel-air blasts)
	static void burnOff(Real x, Real y, Real radius);
	/// device reset / shutdown: dynamic and static vertex buffers
	static void releaseResources();
};
