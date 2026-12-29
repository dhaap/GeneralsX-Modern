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

// FILE: W3DDevControl.h //////////////////////////////////////////////////////
// GeneralsX @feature dhaap 08/12/2026 GXDevControl: developer command file for iterating on one running game
// (env GX_DEV=1 only; nothing happens otherwise). The game polls <UserData>/gxdev/cmd.txt, runs new lines in order and
// appends one result line per command to gxdev/ack.txt.
///////////////////////////////////////////////////////////////////////////////

#pragma once

#include "Lib/BaseType.h"

// Once per rendered frame, after the scene and UI are drawn and before Present (W3DDisplay::draw).
void W3DDevControl_Update();

// Implemented in W3DDisplay.cpp (the GX_AUTOCAMERA / GX_TEST_FX code).
void W3DDisplay_DevSetCamera(Real fx, Real fy, Real zoom, Bool hasPitch, Real pitchDeg, Real yawDeg);
Bool W3DDisplay_DevSetCameraPan(Real dfx, Real dfy, Real yawDegPerSec, Real zoomPerSec);	// GeneralsX @feature dhaap 27/12/2026 ModernMotionBlur checks ("campan"); FALSE: no "camera" given yet
void W3DDisplay_DevReleaseCamera();	// "camera off"
Bool W3DDisplay_DevSetFollow(const char *kind);
Bool W3DDisplay_DevAttackSpawned(Real fx, Real fy, Int weapon = 0);	// weapon: 0 default, 1 secondary, 2 secondary + player upgrade (24/12/2026)	// GeneralsX @feature dhaap 18/12/2026 ModernProjectiles "attack"
void W3DDisplay_DevLookAtPoint(Real x, Real y);	// GeneralsX @feature dhaap 18/12/2026 ModernProjectiles "catch muzzle|impact"
void W3DDisplay_DevFollowDrawable(UnsignedInt drawableID);	// GeneralsX @feature dhaap 17/12/2026 ModernProjectiles "catch": pin the follow camera
Bool W3DDisplay_DevPlayFx(const char *name, Bool onUnit, Bool air = FALSE);	// GeneralsX @feature dhaap 24/12/2026 air: 70 units up
// GeneralsX @bugfix dhaap 09/12/2026 dev aid: create a <Thing> at the terrain under the screen centre for a player
// (index, < 0 = observed / local player). Changes game logic: replays desync (-ignoreReplaySyncErrors).
Bool W3DDisplay_DevSpawn(const char *name, Int playerIndex, Int count = 1, Real spacing = 40.0f);	// GeneralsX @perf dhaap 27/12/2026 grid of count objects
// GeneralsX @feature dhaap 10/12/2026 dev aid: move the last spawned object to map fractions fx, fy (wake checks)
Bool W3DDisplay_DevPromoteSpawned(Int level);	// GeneralsX @bugfix dhaap 25/12/2026 heroic red checks
Bool W3DDisplay_DevPowerSpawned(const char *power, Real fx, Real fy);	///< GeneralsX @feature dhaap 26/12/2026 dev: special power of the last spawned object, ready or not
Bool W3DDisplay_DevSteerSpawned(Real fx, Real fy);	///< GeneralsX @feature dhaap 28/12/2026 dev: drives the running strike of the last spawned object
Bool W3DDisplay_DevMoveSpawned(Real fx, Real fy);
Bool W3DDisplay_DevHurtSpawned(Real fraction, Bool flame);	// GeneralsX @feature dhaap 22/12/2026 ModernBuildingDamage checks
Bool W3DDisplay_DevHitSpawned(Int weaponClass, const Real *at = nullptr);
Bool W3DDisplay_DevFireAtSpawned(const char *name, Int playerIndex, Real distance, Real angleDeg);	// GeneralsX @feature dhaap 24/12/2026
void W3DDisplay_DevDespawn(Bool unitsOnly);	// GeneralsX @feature dhaap 22/12/2026 ModernBuildingDamage checks
Bool W3DDisplay_DevKillSpawned(Int nearestStructure);	// 0 last spawn, 1 player structure, 2 civilian (neutral) structure;	// GeneralsX @feature dhaap 11/12/2026 GX_DEV "kill" (ModernDestruction checks)
// GeneralsX @feature dhaap 11/12/2026 ModernMotion check: drawn world position of the last spawned object
Bool W3DDisplay_DevSpawnedDrawnPos(Real &x, Real &y, Real &z, Real &phase, UnsignedInt &frame, Real &turret);
// GeneralsX @feature dhaap 08/12/2026 ModernShroud test aid: local player shroud (reset | unobserve | reveal | look fx fy r | unlook fx fy r)
Bool W3DDisplay_DevShroud(const char *op, Real fx, Real fy, Real radius);
