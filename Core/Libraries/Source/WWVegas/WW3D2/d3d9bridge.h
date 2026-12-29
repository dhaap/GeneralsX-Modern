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

// FILE: d3d9bridge.h /////////////////////////////////////////////////////////
// GeneralsX @feature dhaap 07/12/2026 D3D9 bridge (first version 01/12/2026, rewritten for stage 1).
//
// The GeneralsX DXVK fork (generalsx-dxvk, src/d3d8/d3d8_generalsx_bridge.h) hands out the IDirect3DDevice9 that its
// d3d8 layer wraps (QueryInterface with a private GUID) and a small device extension that resets the d3d8 early-out
// caches. On any other d3d8 implementation (unpatched DXVK, WebGPU, a real d3d8.dll) the QueryInterface fails and
// Is_Available() is false: every consumer keeps its old path.
//
// This header deliberately does not include d3d8.h or d3d9.h (their types clash); d3d9bridge.cpp is the only game file
// that includes d3d9.h.
//
// Coherence contract (the d3d8 layer caches textures on stages 0-7, the FVF, RT0 / depth and the index base vertex):
//   1. RT0 and the depth-stencil are only ever set through d3d8. D3D9 binds RT1-3 only.
//   2. D3D9 SetTexture only on samplers 8-15 / vertex samplers; stages 0-7 through d3d8.
//   3. Sampler states (sRGB decode, filters of 8-15) through d3d9 (not cached by d3d8); Set_SRGB_Mask caches its own.
//   4. Anything else ends with Invalidate_D3D8_Caches() + the DX8Wrapper invalidations.
//////////////////////////////////////////////////////////////////////////////

#pragma once

struct IUnknown;

namespace GXBridge
{
	// Called by DX8Wrapper after the device is created / before it is released. device = IDirect3DDevice8.
	void Init(IUnknown *device);
	void Shutdown();
	// Device reset: the d3d9 sampler states are back to their defaults.
	void On_Reset();

	bool Is_Available();

	// GeneralsX @feature dhaap 27/12/2026 ModernEffekseer: called at the start of every Shutdown (device release / replacement), so a
	// client of Get_Device9() can let go of the device first. Registered once, never removed.
	void Add_Shutdown_Callback(void (*callback)());

	// The wrapped IDirect3DDevice9 (not AddRef'd), null without the bridge. Callers include d3d9.h themselves and keep
	// the coherence contract above.
	void *Get_Device9();

	// sRGB -> linear decode on texture reads (D3DSAMP_SRGBTEXTURE) for sampler stages 0-7, one bit per stage.
	// Only the stages whose bit changed are sent. No-op without the bridge.
	void Set_SRGB_Mask(unsigned mask);
	unsigned Get_SRGB_Mask();

	// Debug / tuning only (slow, stalls the GPU): reads texel (0, 0) of a d3d8 RGBA16F render-target surface.
	bool Read_RGBA16F_Texel(IUnknown *surface8, float out[4]);



	// Forget the d3d8 texture-stage / FVF early-out caches (after direct D3D9 calls that may have changed them).
	void Invalidate_D3D8_Caches();

	// GeneralsX @feature dhaap 07/12/2026 ModernGBuffer: render target 1 (MRT) management.
	// Surfaces are d3d8 surfaces (IDirect3DSurface8) created by the game; the bridge looks up their d3d9 objects.
	// DXVK binds RT1 only for pixel shaders that write COLOR1, so fixed-function and other draws leave it untouched.
	bool Supports_MRT();						// >= 2 simultaneous RTs and independent colour write masks
	bool Bind_RT1(IUnknown *surface8);			// SetRenderTarget(1); clears the interrupted flag
	void Unbind_RT1();							// SetRenderTarget(1, null), RT1 colour write mask back to 0xF
	bool Is_RT1_Bound();
	// RT0 changed through d3d8 while RT1 was bound (DX8Wrapper render-to-texture): RT1 is unbound and stays so; the
	// owner sees Was_RT1_Interrupted() and drops this frame's G-buffer.
	void Interrupt_RT1();
	bool Was_RT1_Interrupted();
	// Clear() on RT0 also clears every bound RT: DX8Wrapper::Clear takes RT1 off around colour clears.
	void Suspend_RT1();
	void Resume_RT1();
	void Set_Color_Write1(unsigned mask);		// D3DRS_COLORWRITEENABLE1, cached
	bool Color_Fill(IUnknown *surface8, unsigned argb);
	bool Resolve(IUnknown *srcSurface8, IUnknown *dstSurface8);	// StretchRect (MSAA resolve)

	// GeneralsX @feature dhaap 08/12/2026 ModernCloudShadows: one wrapping, mip-mapped L8 texture (size x size, size a power
	// of two, level 0 given, smaller levels box-filtered here) owned by the bridge and bound on a d3d9-only sampler (8-15:
	// outside the d3d8 stage cache, so it stays bound across every draw). Bind is cached; On_Reset forgets the binding.
	bool Create_Cloud_Texture(const unsigned char *level0, int size);
	bool Has_Cloud_Texture();
	void Bind_Cloud_Texture(unsigned sampler);	// texture + wrap / trilinear sampler states, once until reset / unbind
	void Unbind_Cloud_Texture();
	// GeneralsX @feature dhaap 08/12/2026 ModernTerrainMaterials: binds a game (d3d8) texture on a d3d9-only sampler (8-15)
	// with wrap or clamp addressing and trilinear (point = no filtering, no mips) sampling; null texture8 unbinds.
	bool Bind_Texture8(unsigned sampler, IUnknown *texture8, bool wrap, bool point, unsigned maxAniso);

	// GeneralsX @feature dhaap 29/12/2026 ModernEffekseer: the IDirect3DTexture9 behind a game (d3d8) texture, not AddRef'd (alive as
	// long as texture8 is); null without the bridge.
	void *Peek_Texture9(IUnknown *texture8);

	// GeneralsX @feature dhaap 10/12/2026 ModernGroundCover: SM3 hardware instancing (stream frequency, d3d9-only state, not
	// cached by the d3d8 layer). Set_Instancing: stream 0 = indexed geometry drawn instanceCount times, stream 1 = one
	// element per instance. The caller binds both streams through d3d8 and must call Clear_Instancing before any other draw.
	bool Set_Instancing(unsigned instanceCount);
	void Clear_Instancing();
}
