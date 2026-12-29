/*
**	Command & Conquer Generals Zero Hour(tm)
**	Copyright 2026 Electronic Arts Inc.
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

// FILE: gxeffekseer.h ////////////////////////////////////////////////////////
// GeneralsX @feature dhaap 27/12/2026 ModernEffekseer stage 1: the only door between the game and the Effekseer
// runtime (MIT, built by cmake/effekseer.cmake as the gx_effekseer library with its Direct3D 9 renderer).
//
// This header uses plain types only: no Effekseer, Direct3D or engine headers. Everything here is client-side and
// single-threaded (no worker threads are launched); it never touches game logic and has a random stream of its own.
// When the library is not built (GX_EFFEKSEER undefined: WebGPU build) do not include it; see W3DEffekseer.h.
//////////////////////////////////////////////////////////////////////////////

#pragma once

#include <stddef.h>

namespace GXEffekseer
{
	// Reads a whole file (effect or texture, forward slashes) into memory from wherever the game keeps its data.
	// Returns a malloc'ed block in *data (released with free() by the library) or false.
	typedef bool (*ReadFileFunc)(const char *path, void **data, size_t *size);

	struct DrawParams
	{
		const float *view;			// 16 floats, Direct3D view matrix (row vectors) of a right-handed camera: looks down -z
		const float *projection;	// 16 floats, Direct3D projection matrix for it (w = -z, depth 0..1)
		bool linearTarget;			// true: the render target holds linear light (RGBA16F scene); colours are converted
		// Multiplies the colour of every effect, in the (gamma) space it was authored in; 1 = as authored. Used to
		// lift effects authored for an 8-bit picture to the level of the HDR scene (see W3DEffekseer.cpp).
		float intensity;
		// Scene light for effect nodes that use the "Lighting" material (smoke, dust): unit vector towards the sun in
		// world space, sun colour and ambient colour, each 0..1. Nodes with the default material ignore it (fire).
		float sunDirection[3];
		float sunColor[3];
		float ambientColor[3];
		// Stage 2: soft particles. IDirect3DTexture9* with the projected depth z / w of the scene (null: hard edges).
		void *depthTexture;
	};

	// device9 = IDirect3DDevice9*. False when the renderer could not be created (the library then stays shut down).
	bool Init(void *device9, ReadFileFunc readFile);
	void Shutdown();				// stops everything, releases every Direct3D object
	bool Is_Ready();
	void *Get_Device();				// the device given to Init, null when shut down

	// Device reset: release / recreate the DEFAULT-pool buffers. Playing effects survive.
	void On_Lost_Device();
	void On_Reset_Device();

	// Plays an effect file at a world position (game space: z up). scale multiplies its size. Returns a handle (>= 0)
	// or -1 (not ready, file missing, bad file). Loaded effects are cached by path until Shutdown / Forget_Effects.
	int Play(const char *path, float x, float y, float z, float scale);
	// A playing effect: colour multiplier (0..1) / hidden but still running.
	void Set_Tint(int handle, float r, float g, float b);
	void Set_Shown(int handle, bool shown);
	void Stop(int handle);
	void Stop_All();
	bool Exists(int handle);
	void Forget_Effects();			// drops the effect cache (files are read again at the next Play)

	// frames = elapsed time in 1/60 s units (0 = hold). Once per rendered frame.
	void Update(float frames);
	// Draws every playing effect into the current render target with the current depth buffer (tested, not written).
	// The caller owns the state hygiene around it (see W3DEffekseer.cpp); all effect state the renderer sets itself is
	// restored by it.
	void Draw(const DrawParams &params);

	int Get_Instance_Count();		// live particle instances
	int Get_Effect_Count();			// playing effects
	const char *Get_Last_Error();	// reason of the last failed Init / Play ("" when none)
}
