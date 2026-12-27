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

// FILE: W3DTimeOfDay.h ///////////////////////////////////////////////////////
// GeneralsX @feature dhaap 08/12/2026 ModernTimeOfDay.
// One place that turns the map's time of day (TimeOfDay + its lighting set) into the look of the modern path, so the
// consumers agree: ModernAtmosphere / ModernHeightFog haze and sun scatter, ModernSky colours / moon / stars,
// ModernSunShafts strength, ModernCloudShadows strength (faint moon cloud shade at night), HDR exposure key and the
// night / dusk grade. Night extras: vehicle headlights (point lights ahead of moving ground vehicles in the RTS3DScene
// dynamic light list, like ModernFireLights) and warm window glow from the buildings' night textures
// (DX8MeshRendererClass::Set_Night_Windows). Weights ease over ~2 s when a script changes the time of day.
// Client-side visuals only.

#pragma once

class RTS3DScene;
class CameraClass;
class Vector3;

class W3DTimeOfDay
{
public:
	enum { MAX_HEADLIGHTS = 10 };

	/// once per rendered frame, before the views are drawn (before W3DCloudShadows / W3DModernSky update)
	static void update(RTS3DScene *scene, CameraClass *camera);
	/// map unload: release the headlights
	static void reset();
	static bool isActive();
	/// 0 day .. 1 night, 0 .. 1 dusk (evening 1, morning ~0.5)
	static float night();
	static float dusk();

	/// ModernAtmosphere / ModernSky / ModernHeightFog: shape the haze colour and the warm sun scatter colour
	static void shapeHaze(Vector3 &haze, Vector3 &sunTint);
	/// ModernSky: zenith, moon / sun colours and strengths, cloud colours, star strength
	static void shapeSky(Vector3 &zenith, const Vector3 &horizon, Vector3 &sunCol, float &halo, float &glow,
		Vector3 &cloudLit, Vector3 &cloudDark, float &stars);
	/// ModernSunShafts strength multiplier
	static float shaftScale();
	/// ModernCloudShadows strength multiplier (moon cloud shade at night)
	static float cloudShadowScale();
	/// HDR auto exposure: added to the reference log2 luminance and to the upward range
	static void matchLightTint();	///< per frame, after SunShadowMapClass::Set_Sun_Strength
	static void exposure(float &refLogAdd, float &rangeUpAdd);
	/// HDR grade: lift / gain adjustments (multiplied / added in place), night look constants c7 / c8
	static void grade(float lift[4], float gain[4], float nightP[4], float nightTint[4]);
};
