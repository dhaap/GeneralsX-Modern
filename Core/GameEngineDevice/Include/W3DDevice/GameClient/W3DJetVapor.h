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

// FILE: W3DJetVapor.h ////////////////////////////////////////////////////////
// GeneralsX @feature dhaap 10/12/2026 ModernJetVapor (Section E follow-up).
// Jets in a hard turn or pull-up sometimes show a vapor blanket over the wings (condensation in the low pressure
// above the wing); the wingtip vortex streaks are the stock jet contrails. Per jet: a manoeuvre load estimate from the
// change of the velocity vector per logic frame; above a threshold a random roll (per manoeuvre, with a cooldown)
// decides whether vapor forms, so it shows only sometimes. While active, a client-side particle system (an instance
// of the stock Steam template with its per-instance parameters rewritten) is attached to the drawable: soft white
// puffs over the wing area that drift with the jet (they stay on the wing and shed off the trailing edge), drawn
// with a short soft-particle fade so they are not faded out against the wing just below. Fade in / out with the
// load. Client-side visuals only: reads drawables / physics, never writes game logic, systems are not saved.

#pragma once

class CameraClass;

class W3DJetVapor
{
public:
	enum { MAX_JETS = 8 };

	/// once per rendered frame (after the particle DRAW)
	static void update(CameraClass *camera);
	/// map unload: forget every emitter (the particle manager deletes the systems itself)
	static void reset();
};
