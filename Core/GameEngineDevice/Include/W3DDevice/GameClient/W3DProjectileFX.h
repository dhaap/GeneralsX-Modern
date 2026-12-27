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

// FILE: W3DProjectileFX.h ////////////////////////////////////////////////////
// GeneralsX @feature dhaap 17/12/2026 ModernProjectiles: Client-side looks for projectiles in flight, placed on the drawn
// (ModernMotion-interpolated) transform every render frame:
// - missiles: a small flickering motor flame core, a motor point light (ModernFireLights pool) and a lit, soft smoke trail
//   emitted at render rate along the path the drawn nozzle covered, widening, lingering and drifting with the breeze; the
//   stock exhaust (additive contrail streak + lens-flare slave) is stopped while ours runs.
// Reads drawables / objects only, never writes game logic; particle systems are client-only and not saved.

#pragma once

class CameraClass;
class RTS3DScene;
class Object;
class Matrix3D;

class W3DProjectileFX
{
public:
	/// once per rendered frame, after the particle draw and before W3DFireLights::update
	static void update(CameraClass *camera);
	/// map unload: forget every tracked projectile (the particle manager deletes the systems itself)
	static void reset();
	static void beginWarmPass(RTS3DScene *scene);	///< GeneralsX @perf dhaap 26/12/2026 puts a blast and its light in view for one hidden pass of the load (pipelines)
	static void endWarmPass();	///< and takes them away
	static bool heroicMuzzle(const Object *shooter, int slot, const Matrix3D &muzzle, float scale);	///< draws the red flash of such a shot; false = not one (the model's own flash shows)
	static bool isHeroicFire(const Object *shooter, int slot);	// GeneralsX @bugfix dhaap 25/12/2026 heroic red: this weapon has its own (red) fire effect at the shooter's level
	/// dev aid (GX_DEV "catch"): render frames the longest-decorated projectile of this kind (0 any, 1 missile, 2 shell) has been
	/// visible near the screen centre in the last update; 0 = none
	static int devCentreAge(int kind);
	static bool devCentrePoint(int kind, float &x, float &y);	///< kinds 3 (last artillery muzzle) and 4 (last artillery impact)
	static unsigned int devCentreID(int kind);	///< drawable of devCentreAge (0 = none)
	static void devMark(float x, float y, float z);	///< GeneralsX @feature dhaap 24/12/2026 ModernFireballs dev: "catch fx" counts from here (dev "fx")
	static void devSetProducer(unsigned int objectID);	///< GeneralsX @feature dhaap 25/12/2026 dev "catch spawned"
};
