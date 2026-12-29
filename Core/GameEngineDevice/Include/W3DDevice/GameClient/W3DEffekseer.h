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

// FILE: W3DEffekseer.h ///////////////////////////////////////////////////////
// GeneralsX @feature dhaap 27/12/2026 ModernEffekseer stage 1: Effekseer particle effects in the 3D scene.
//
// The Effekseer runtime (MIT; gx_effekseer library, Core/Libraries/Source/GXEffekseer) draws with its own Direct3D 9
// renderer on the IDirect3DDevice9 behind the game's d3d8 device (D3D9 bridge of the GeneralsX DXVK fork). Effects are
// .efkefc files in the game data (generalsx.big: Data/Effekseer/, textures beside them).
//
// Client-only by construction: effects are played from render code, timed by the render clock (WW3D sync time, so they
// stop with the game pause / dev freeze and follow the game speed), use a random stream of their own and never read or
// write game logic. Stage 2 (29/12/2026): burst() adds flying streaks, a shock ring and EMP
// discharges to the game's explosions (W3DProjectileFX); soft edges from the scene depth, hidden under the fog of war.
//
// Off (every function a cheap no-op) unless GlobalData::isModernEffekseer() and the bridge is available; compiled to
// stubs without GX_EFFEKSEER (WebGPU build). The classic view of the graphics master switch draws nothing.
//////////////////////////////////////////////////////////////////////////////

#pragma once

#include "Lib/BaseType.h"

class CameraClass;
struct RGBColor;

class W3DEffekseer
{
public:
	/// compiled in, option on, bridge there (does not create anything)
	static Bool isAvailable();
	/// plays Data/Effekseer/<name>.efkefc (or a full game path with an extension) at a world position; -1 = failed, see lastError()
	static Int play(const char *name, const Coord3D &pos, Real scale = 1.0f);
	/// GeneralsX @feature dhaap 29/12/2026 stage 2: effects of the game (nothing under the fog of war, in the classic view, or beyond 40 at once).
	/// scale 1 = a tank dying. tint: colour of the ground dust (ring)
	enum Look { LOOK_STREAKS, LOOK_CHIPS, LOOK_RING, LOOK_EMP };
	static void burst(Look look, const Coord3D &pos, Real scale, const RGBColor *tint = nullptr);
	static void warm();	///< loading screen: first use of the files and shaders
	static void stop(Int handle);
	static void stopAll();
	/// once per rendered frame (W3DDisplay::draw): advances the effects by the render clock
	static void update();
	/// inside the scene, after the engine's own particles (RTS3DScene::Flush): draws into the current scene target
	static void render(CameraClass &camera);
	/// map unload: stop everything, drop the cached effect files
	static void reset();
	static Int effectCount();
	static Int instanceCount();
	static const char *lastError();
	static void devAdvance(Real frames);	///< GX_DEV "efk step <frames>": advances the effects while the game is frozen (before / during / after shots of one frame)
	static void devSetHdrIntensity(Real value);	///< GX_DEV "efk hdr <value>": the HDR colour multiplier (tuning)
};
