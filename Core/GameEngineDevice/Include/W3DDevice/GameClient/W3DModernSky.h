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


// FILE: W3DModernSky.h ///////////////////////////////////////////////////////
// GeneralsX @feature dhaap 08/12/2026 ModernSky.
// Gradient atmosphere sky with a sun-aware horizon glow and a moving cloud layer, replacing the black clear colour /
// old skybox behind the world and the flat sky colour reflected by the SM3 water. Colours come from the map's time of
// day lighting (the same haze colour as ModernAtmosphere / ModernHeightFog, so the far terrain melts into the horizon),
// its D3D fog colour and the water's sky plane colour. The cloud layer is the ModernCloudShadows density field with the
// same wind scroll and coverage, so the clouds and their shadows agree. update() packs the constants once per rendered
// frame (SkyCommon.hlsli c63-c70); W3DPostProcess::renderModernSky (SkyPS) and the water read them.

#pragma once

class Vector4;

class W3DModernSky
{
public:
	enum { CONSTANT_REG = 63, CONSTANT_COUNT = 8 };
	/// once per rendered frame, after W3DCloudShadows::update
	static void update();
	/// true when this frame's sky constants are valid (option on, SM3 + bridge, cloud field ready)
	static bool isActive();
	/// c63-c70 (SkyCommon.hlsli); c63.w = 0 when inactive
	static const Vector4 *getConstants();
	/// bind the cloud field on s8 for a draw that uses SkyCommon.hlsli
	static void bindCloudTexture();
};
