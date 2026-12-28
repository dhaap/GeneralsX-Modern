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

// FILE: W3DFireLights.h //////////////////////////////////////////////////////
// GeneralsX @feature dhaap 08/12/2026 ModernFireLights.
// Burning buildings / damage fires (long-lived additive fire / flame particle systems, clustered) and W3D muzzle
// flash sub-objects become short-lived point lights in the RTS3DScene dynamic light list, i.e. the same path as the
// explosion lights: terrain vertex lighting, MeshLit point lights, lit particles and the ground glow splats.
// Fires flicker steadily while burning and fade out when the fire ends; flashes are a 3 frame pulse. Capped at
// MAX_FIRE_LIGHTS + MAX_FLASH_LIGHTS, nearest the camera first. Client-side visuals only (reads particle systems
// and render objects, never game logic).

#pragma once

class RTS3DScene;
class CameraClass;
class Vector3;
class ParticleSystem;

class W3DFireLights
{
public:
	enum { MAX_FIRE_LIGHTS = 8, MAX_FLASH_LIGHTS = 8, MAX_MOTOR_LIGHTS = 6 };

	/// once per rendered frame, before the views are drawn
	static void update(RTS3DScene *scene, CameraClass *camera);
	/// a muzzle flash sub-object was shown this frame at this world position (scale ~ 0.5 infantry .. 1.5 big guns)
	static void addMuzzleFlash(const Vector3 &pos, float scale, bool red = false);	// GeneralsX @bugfix dhaap 25/12/2026 heroic red: red
	/// GeneralsX @feature dhaap 17/12/2026 ModernProjectiles: a burning rocket motor at this world position this frame (call every
	/// frame while it burns; intensity ~0.5 small rockets .. 1.5 ballistic missiles, already flickered). Own small pool, nearest first.
	/// GeneralsX @feature dhaap 27/12/2026 ModernCookOff: reach scales its range, glow adds a ground splat (a jet of flame standing on a wreck)
	static void addMotorLight(const Vector3 &pos, float intensity, bool red = false, float reach = 1.0f, float glow = 0.0f);
	/// map unload: release every light
	static void reset();
	static void dropPending();	///< GeneralsX @perf dhaap 26/12/2026 forgets the flashes asked for since the last update
	static bool isActive();
	/// GeneralsX @feature dhaap 08/12/2026 ModernHeatHaze: the same lasting fire / flame classification (cached per template)
	static bool isFireParticleSystem(ParticleSystem *sys);
};
