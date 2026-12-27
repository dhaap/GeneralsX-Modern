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

// FILE: W3DDirector.h ////////////////////////////////////////////////////////
// GeneralsX @feature dhaap 09/12/2026 Showcase: automatic cinematic "director" camera for the tactical view (env
// GX_DIRECTOR=1, meant for the side-by-side MODERN window; the STOCK window mirrors it through GX_CAMERA_SYNC).
// It keeps a decaying heat map of the action (explosion light pulses, units firing / attacking, burning objects,
// damaged structures) and frames the hottest area in shots of 6-10 s (slow orbit, sideways dolly, push-in, and now
// and then a wide establishing shot), with eased motion, hard cuts between shots and no target change mid-shot.
// Client only: it reads game state and only writes the camera. GX_DIRECTOR_SEED=<n> varies the shot choices.
///////////////////////////////////////////////////////////////////////////////

#pragma once

#include "Lib/BaseType.h"

struct W3DDirectorShot
{
	Real x, y;			///< look-at point on the ground (world units)
	Real yawRad;		///< camera yaw (View::m_angle convention)
	Real pitchRad;		///< camera elevation above the horizon
	Real distance;		///< camera to look-at point distance (world units)
};

Bool W3DDirector_Enabled();
void W3DDirector_NoteExplosion(const Coord3D &pos, Real radius);
/// Advances the director by dt seconds of render (wall-clock) time, kept in step with the game clock; fills the wanted camera. FALSE = nothing to do (not in a match).
Bool W3DDirector_Update(Real dt, W3DDirectorShot &shot);
