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

// FILE: GXPeerSync.h /////////////////////////////////////////////////////////
// GeneralsX @feature dhaap 09/12/2026 SideBySide: client-only lock-step of two local replay viewers (modern vs stock
// look, scripts/tooling/side_by_side.sh). Two small files in <UserData>/gxdev/ carry the state between the processes:
//   sync_<instance id>.txt  current logic frame of each instance (GX_SYNC_PEER=<other instance id> enables the lock;
//                           the instance that is ahead holds its game logic until the other one has caught up; the
//                           higher id trails by 0..1 frame and lands on the same frame when the lower id pauses)
//   camera_sync.txt         the leader's tactical camera (GX_CAMERA_SYNC=lead writes it, =follow applies it each frame)
// Nothing happens while the env vars are unset. Holding only delays logic steps, so replay determinism is unaffected.
///////////////////////////////////////////////////////////////////////////////

#pragma once

#include "Lib/BaseType.h"

enum GXCameraSyncMode
{
	GX_CAMERA_SYNC_OFF = 0,
	GX_CAMERA_SYNC_LEAD,
	GX_CAMERA_SYNC_FOLLOW
};

enum { GX_CAMERA_SYNC_VALUES = 9 };	///< pos x y z, angle, pitch, zoom, height above ground, FOV, FX pitch

// Called once per engine update before the logic step decision. TRUE = skip the logic step this update.
Bool GXPeerSync_HoldLogic();

GXCameraSyncMode GXPeerSync_CameraMode();
void GXPeerSync_PublishCamera(const Real values[GX_CAMERA_SYNC_VALUES]);
Bool GXPeerSync_FetchCamera(Real values[GX_CAMERA_SYNC_VALUES]);
