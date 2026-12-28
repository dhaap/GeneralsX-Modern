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
// GeneralsX @feature dhaap 25/12/2026 ModernNuke: see W3DNukeFX.cpp.

#pragma once

class CameraClass;

class W3DNukeFX
{
public:
	/// once per rendered frame, before the views are drawn; also runs while the option is off, so that clouds already up age on
	static void update(CameraClass *camera);
	/// new game / map: forget everything (the particle manager deletes the systems)
	static void reset();
	/// extra exposure of this frame in EV (the flash; 0 = none), for the tonemap / grade pass
	static float flashEV();
	/// GeneralsX @perf dhaap 27/12/2026 draws one particle of every role (see W3DProjectileFX::beginWarmPass)
	static void warm();
};
