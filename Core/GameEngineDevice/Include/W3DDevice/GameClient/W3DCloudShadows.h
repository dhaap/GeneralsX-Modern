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


// FILE: W3DCloudShadows.h ////////////////////////////////////////////////////
// GeneralsX @feature dhaap 08/12/2026 ModernCloudShadows.
// Moving cloud shadows on the sun term of every SM3 sun receiver. A tiling cloud density texture is generated once
// (periodic domain-warped gradient noise, histogram-equalized so the coverage is a pure shader threshold) and handed to
// the D3D9 bridge (sampler s8). Each rendered frame the scroll offset advances along the map breeze (ScriptEngine, the
// same wind as ModernWind) and the constants (CloudShadow.hlsli c60-c62) go to SunShadowMapClass, which uploads them
// with every receiver. Needs the sun shadow map (the receivers' sun / ambient split); while it is active the static
// scrolling cloud map of the terrain / roads / bridges is turned off (BaseHeightMapRenderObjClass::useCloud) so the
// ground is never darkened twice.

#pragma once

class W3DCloudShadows
{
public:
	/// once per rendered frame, before the views are drawn
	static void update();
	/// true when this frame's receivers get the moving cloud shade (static terrain cloud map off)
	static bool isActive();
	/// GeneralsX @feature dhaap 11/12/2026 ModernCloudGaps: sun lost in the air under the broken deck (SunShaftsMaskPS marches
	/// the cloud shade per sample, so lit columns stand under the gaps); 0 when gaps or cloud shadows are off
	static float gapAirShade();
	/// GeneralsX @feature dhaap 08/12/2026 ModernSky: the cloud field of this frame (texture on the bridge, uv = world.xy *
	/// uvPerUnit + offset, coverage smoothstep lo..hi, shadow layer height); false when the texture is not ready
	static bool getLayer(float &uvPerUnit, float &offsetX, float &offsetY, float &lo, float &hi, float &height);
};
