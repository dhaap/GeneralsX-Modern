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
// GeneralsX @feature dhaap 28/12/2026 ModernParticleCannon: see W3DParticleCannonFX.cpp.

#pragma once

#include "Lib/BaseType.h"

class CameraClass;
class W3DLaserDraw;
struct SoftParticleLightingStruct;

class W3DParticleCannonFX
{
public:
	static void update(CameraClass *camera);	///< once per rendered frame, before the views are drawn
	static void reset();						///< map unload
	static void warm();							///< first-frame warm-up: sprites, textures and shaders are used once behind the loading screen
	static void endWarm();
	static float flashEV();						///< exposure offset of the first contact (EV)

	/// W3DLaserDraw tells its birth and death; only the orbital beams of particle cannons are kept
	static void addLaser(W3DLaserDraw *draw);
	static void removeLaser(W3DLaserDraw *draw);
	/// the strikes light the smoke and dust round them
	static void addParticleLights(const CameraClass &camera, SoftParticleLightingStruct &lit);
};
