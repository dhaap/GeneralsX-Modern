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

// FILE: d3d9bridge.cpp ///////////////////////////////////////////////////////
// GeneralsX @feature dhaap 07/12/2026 D3D9 bridge (see d3d9bridge.h). The only game file that
// includes d3d9.h.
//////////////////////////////////////////////////////////////////////////////

#include "d3d9bridge.h"

#include <stdio.h>

#if !defined(__EMSCRIPTEN__) && defined(__has_include)
#if __has_include(<d3d9.h>)
#define GX_HAS_D3D9_BRIDGE 1
#endif
#endif

// GeneralsX @feature dhaap 27/12/2026 ModernEffekseer (both variants below call these from Shutdown)
namespace
{
	const int kMaxShutdownCallbacks = 4;
	void (*s_shutdownCallbacks[kMaxShutdownCallbacks])() = {};
	int s_numShutdownCallbacks = 0;
	void runShutdownCallbacks()
	{
		for (int i = 0; i < s_numShutdownCallbacks; ++i)
			s_shutdownCallbacks[i]();
	}
}

void GXBridge::Add_Shutdown_Callback(void (*callback)())
{
	for (int i = 0; i < s_numShutdownCallbacks; ++i)
		if (s_shutdownCallbacks[i] == callback)
			return;
	if (callback != nullptr && s_numShutdownCallbacks < kMaxShutdownCallbacks)
		s_shutdownCallbacks[s_numShutdownCallbacks++] = callback;
}

#ifdef GX_HAS_D3D9_BRIDGE

#include <d3d9.h>

// GeneralsX @bugfix dhaap 26/12/2026 Not in the anonymous namespace: GCC then knows that nothing in the program implements
// it (the implementation is in the DXVK DLL) and turns the virtual calls into calls to address 0.
struct IGXD3D8DeviceExt : public IUnknown
{
	virtual HRESULT STDMETHODCALLTYPE InvalidateCachedState(DWORD Flags) = 0;
	virtual BOOL STDMETHODCALLTYPE GetBatching() = 0;
};

namespace
{
	// Must match generalsx-dxvk src/d3d8/d3d8_generalsx_bridge.h
	const GUID kGXD3D9Access = { 0x47584439, 0x0001, 0x4e41, { 0x8b, 0x10, 0x53, 0x41, 0x47, 0x45, 0x44, 0x39 } };
	const GUID kGXD3D8DeviceExt = { 0x47584439, 0x0002, 0x4e41, { 0x8b, 0x10, 0x53, 0x41, 0x47, 0x45, 0x44, 0x39 } };
	const DWORD kGXInvalidateAll = 0xFFFFFFFFu;

	IDirect3DDevice9 *s_device9 = nullptr;
	IGXD3D8DeviceExt *s_ext = nullptr;	// not AddRef'd: its reference count is the d3d8 device's (would keep it alive)
	unsigned s_srgbMask = 0;
	bool s_srgbKnown = false;
	// GeneralsX @feature dhaap 07/12/2026 ModernGBuffer
	IDirect3DSurface9 *s_rt1 = nullptr;		// AddRef'd while bound
	bool s_rt1Suspended = false;
	bool s_rt1Interrupted = false;
	unsigned s_colorWrite1 = 0xFu;
	// GeneralsX @feature dhaap 08/12/2026 ModernCloudShadows
	IDirect3DTexture9 *s_cloudTex = nullptr;
	int s_cloudSampler = -1;	// sampler the texture is bound to, -1 = not bound

	IDirect3DSurface9 *surface9Of(IUnknown *surface8)
	{
		IDirect3DSurface9 *s = nullptr;
		if (!surface8 || FAILED(surface8->QueryInterface(kGXD3D9Access, (void **)&s)))
			return nullptr;
		return s;
	}
}

void GXBridge::Init(IUnknown *device)
{
	Shutdown();
	if (device == nullptr)
		return;
	IUnknown *ext = nullptr;
	if (FAILED(device->QueryInterface(kGXD3D8DeviceExt, (void **)&ext)) || ext == nullptr)
	{
		fprintf(stderr, "[GX_BRIDGE] d3d8 device has no GeneralsX extension; D3D9 bridge unavailable\n");
		return;
	}
	s_ext = static_cast<IGXD3D8DeviceExt *>(ext);
	ext->Release();
	if (s_ext->GetBatching())
	{
		fprintf(stderr, "[GX_BRIDGE] d3d8.batching is on; D3D9 bridge disabled\n");
		s_ext = nullptr;
		return;
	}
	if (FAILED(device->QueryInterface(kGXD3D9Access, (void **)&s_device9)) || s_device9 == nullptr)
	{
		fprintf(stderr, "[GX_BRIDGE] D3D9 access query failed; D3D9 bridge unavailable\n");
		s_device9 = nullptr;
		s_ext = nullptr;
		return;
	}
	s_srgbKnown = false;
	fprintf(stderr, "[GX_BRIDGE] D3D9 bridge available\n");
}

void GXBridge::Shutdown()
{
	runShutdownCallbacks();	// GeneralsX @feature dhaap 27/12/2026 ModernEffekseer
	Unbind_RT1();
	Unbind_Cloud_Texture();
	if (s_cloudTex) { s_cloudTex->Release(); s_cloudTex = nullptr; }	// GeneralsX @feature dhaap 08/12/2026 ModernCloudShadows
	if (s_device9)
	{
		s_device9->Release();
		s_device9 = nullptr;
	}
	s_ext = nullptr;
	s_srgbMask = 0;
	s_srgbKnown = false;
}

void GXBridge::On_Reset()
{
	if (s_rt1) { s_rt1->Release(); s_rt1 = nullptr; }	// the device dropped its bindings
	s_rt1Suspended = false;
	s_colorWrite1 = 0xFu;
	s_srgbMask = 0;
	s_srgbKnown = false;
	s_cloudSampler = -1;	// GeneralsX @feature dhaap 08/12/2026 ModernCloudShadows: bindings / sampler states are gone (managed texture kept)
}

bool GXBridge::Is_Available()
{
	return s_device9 != nullptr;
}

void *GXBridge::Get_Device9()
{
	return s_device9;
}

void GXBridge::Set_SRGB_Mask(unsigned mask)
{
	if (!s_device9)
		return;
	mask &= 0xFFu;
	if (s_srgbKnown && mask == s_srgbMask)
		return;
	const unsigned changed = s_srgbKnown ? (mask ^ s_srgbMask) : 0xFFu;
	for (DWORD stage = 0; stage < 8; ++stage)
	{
		if (changed & (1u << stage))
			s_device9->SetSamplerState(stage, D3DSAMP_SRGBTEXTURE, (mask & (1u << stage)) ? TRUE : FALSE);
	}
	s_srgbMask = mask;
	s_srgbKnown = true;
}

unsigned GXBridge::Get_SRGB_Mask()
{
	return s_srgbKnown ? s_srgbMask : 0u;
}

static float halfToFloat(unsigned short h)
{
	const unsigned sign = (h >> 15) & 1u;
	const unsigned exp = (h >> 10) & 31u;
	const unsigned man = h & 1023u;
	float v;
	if (exp == 0)
		v = (float)man / 1024.0f / 16384.0f;
	else if (exp == 31)
		v = 65504.0f;
	else
	{
		v = (1.0f + (float)man / 1024.0f);
		int e = (int)exp - 15;
		while (e > 0) { v *= 2.0f; --e; }
		while (e < 0) { v *= 0.5f; ++e; }
	}
	return sign ? -v : v;
}

bool GXBridge::Read_RGBA16F_Texel(IUnknown *surface8, float out[4])
{
	if (!s_device9 || !surface8)
		return false;
	IDirect3DSurface9 *src = nullptr;
	if (FAILED(surface8->QueryInterface(kGXD3D9Access, (void **)&src)) || !src)
		return false;
	D3DSURFACE_DESC desc;
	bool ok = false;
	if (SUCCEEDED(src->GetDesc(&desc)) && desc.Format == D3DFMT_A16B16G16R16F)
	{
		IDirect3DSurface9 *sys = nullptr;
		if (SUCCEEDED(s_device9->CreateOffscreenPlainSurface(desc.Width, desc.Height, desc.Format, D3DPOOL_SYSTEMMEM, &sys, nullptr)))
		{
			D3DLOCKED_RECT lr;
			if (SUCCEEDED(s_device9->GetRenderTargetData(src, sys)) && SUCCEEDED(sys->LockRect(&lr, nullptr, D3DLOCK_READONLY)))
			{
				const unsigned short *q = (const unsigned short *)lr.pBits;
				for (int i = 0; i < 4; ++i)
					out[i] = halfToFloat(q[i]);
				sys->UnlockRect();
				ok = true;
			}
			sys->Release();
		}
	}
	src->Release();
	return ok;
}

void GXBridge::Invalidate_D3D8_Caches()
{
	if (s_ext)
		s_ext->InvalidateCachedState(kGXInvalidateAll);
}

// GeneralsX @feature dhaap 07/12/2026 ModernGBuffer ----------------------------------------------------------------------
bool GXBridge::Supports_MRT()
{
	if (!s_device9)
		return false;
	D3DCAPS9 caps;
	if (FAILED(s_device9->GetDeviceCaps(&caps)))
		return false;
	return caps.NumSimultaneousRTs >= 2 && (caps.PrimitiveMiscCaps & D3DPMISCCAPS_INDEPENDENTWRITEMASKS) != 0;
}

bool GXBridge::Bind_RT1(IUnknown *surface8)
{
	if (!s_device9)
		return false;
	IDirect3DSurface9 *s = surface9Of(surface8);
	if (!s)
		return false;
	if (FAILED(s_device9->SetRenderTarget(1, s)))
	{
		s->Release();
		return false;
	}
	if (s_rt1) s_rt1->Release();
	s_rt1 = s;
	s_rt1Suspended = false;
	s_rt1Interrupted = false;
	return true;
}

void GXBridge::Unbind_RT1()
{
	if (!s_device9)
		return;
	if (s_rt1)
	{
		s_device9->SetRenderTarget(1, nullptr);
		s_rt1->Release();
		s_rt1 = nullptr;
	}
	s_rt1Suspended = false;
	Set_Color_Write1(0xFu);
}

bool GXBridge::Is_RT1_Bound()
{
	return s_rt1 != nullptr && !s_rt1Suspended;
}

void GXBridge::Interrupt_RT1()
{
	if (!s_rt1)
		return;
	Unbind_RT1();
	s_rt1Interrupted = true;
}

bool GXBridge::Was_RT1_Interrupted()
{
	return s_rt1Interrupted;
}

void GXBridge::Suspend_RT1()
{
	if (s_device9 && s_rt1 && !s_rt1Suspended)
	{
		s_device9->SetRenderTarget(1, nullptr);
		s_rt1Suspended = true;
	}
}

void GXBridge::Resume_RT1()
{
	if (s_device9 && s_rt1 && s_rt1Suspended)
	{
		s_device9->SetRenderTarget(1, s_rt1);
		s_rt1Suspended = false;
	}
}

void GXBridge::Set_Color_Write1(unsigned mask)
{
	if (!s_device9 || mask == s_colorWrite1)
		return;
	s_device9->SetRenderState(D3DRS_COLORWRITEENABLE1, mask);
	s_colorWrite1 = mask;
}

bool GXBridge::Color_Fill(IUnknown *surface8, unsigned argb)
{
	IDirect3DSurface9 *s = s_device9 ? surface9Of(surface8) : nullptr;
	if (!s)
		return false;
	const bool ok = SUCCEEDED(s_device9->ColorFill(s, nullptr, (D3DCOLOR)argb));
	s->Release();
	return ok;
}

bool GXBridge::Resolve(IUnknown *srcSurface8, IUnknown *dstSurface8)
{
	if (!s_device9)
		return false;
	IDirect3DSurface9 *src = surface9Of(srcSurface8);
	IDirect3DSurface9 *dst = surface9Of(dstSurface8);
	bool ok = false;
	if (src && dst)
		ok = SUCCEEDED(s_device9->StretchRect(src, nullptr, dst, nullptr, D3DTEXF_NONE));
	if (src) src->Release();
	if (dst) dst->Release();
	return ok;
}

// GeneralsX @feature dhaap 08/12/2026 ModernCloudShadows
bool GXBridge::Create_Cloud_Texture(const unsigned char *level0, int size)
{
	if (!s_device9 || !level0 || size < 4 || (size & (size - 1)) != 0)
		return false;
	Unbind_Cloud_Texture();
	if (s_cloudTex) { s_cloudTex->Release(); s_cloudTex = nullptr; }
	int levels = 0;
	for (int n = size; n >= 1; n >>= 1) ++levels;
	if (FAILED(s_device9->CreateTexture(size, size, levels, 0, D3DFMT_L8, D3DPOOL_MANAGED, &s_cloudTex, nullptr)) || !s_cloudTex)
	{
		s_cloudTex = nullptr;
		fprintf(stderr, "[GX_BRIDGE] cloud texture creation failed\n");
		return false;
	}
	unsigned char *cur = new unsigned char[size * size];
	unsigned char *next = new unsigned char[size * size];
	for (int i = 0; i < size * size; ++i) cur[i] = level0[i];
	int n = size;
	for (int level = 0; level < levels; ++level)
	{
		D3DLOCKED_RECT lr;
		if (SUCCEEDED(s_cloudTex->LockRect(level, &lr, nullptr, 0)))
		{
			for (int y = 0; y < n; ++y)
			{
				unsigned char *row = (unsigned char *)lr.pBits + y * lr.Pitch;
				for (int x = 0; x < n; ++x) row[x] = cur[y * n + x];
			}
			s_cloudTex->UnlockRect(level);
		}
		if (n == 1) break;
		const int h = n >> 1;	// 2x2 box, the source wraps, so every level tiles too
		for (int y = 0; y < h; ++y)
			for (int x = 0; x < h; ++x)
				next[y * h + x] = (unsigned char)((cur[(2 * y) * n + 2 * x] + cur[(2 * y) * n + 2 * x + 1] +
					cur[(2 * y + 1) * n + 2 * x] + cur[(2 * y + 1) * n + 2 * x + 1] + 2) >> 2);
		unsigned char *t = cur; cur = next; next = t;
		n = h;
	}
	delete[] cur;
	delete[] next;
	return true;
}

bool GXBridge::Has_Cloud_Texture()
{
	return s_device9 != nullptr && s_cloudTex != nullptr;
}

void GXBridge::Bind_Cloud_Texture(unsigned sampler)
{
	if (!s_device9 || !s_cloudTex || sampler < 8 || sampler > 15)
		return;
	if (s_cloudSampler == (int)sampler)
		return;
	Unbind_Cloud_Texture();
	s_device9->SetTexture(sampler, s_cloudTex);
	s_device9->SetSamplerState(sampler, D3DSAMP_ADDRESSU, D3DTADDRESS_WRAP);
	s_device9->SetSamplerState(sampler, D3DSAMP_ADDRESSV, D3DTADDRESS_WRAP);
	s_device9->SetSamplerState(sampler, D3DSAMP_MINFILTER, D3DTEXF_LINEAR);
	s_device9->SetSamplerState(sampler, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);
	s_device9->SetSamplerState(sampler, D3DSAMP_MIPFILTER, D3DTEXF_LINEAR);
	s_device9->SetSamplerState(sampler, D3DSAMP_SRGBTEXTURE, FALSE);
	s_cloudSampler = (int)sampler;
}

// GeneralsX @feature dhaap 08/12/2026 ModernTerrainMaterials
void *GXBridge::Peek_Texture9(IUnknown *texture8)
{
	if (!s_device9 || texture8 == nullptr)
		return nullptr;
	IDirect3DBaseTexture9 *t = nullptr;
	if (FAILED(texture8->QueryInterface(kGXD3D9Access, (void **)&t)) || t == nullptr)
		return nullptr;
	t->Release();
	return t->GetType() == D3DRTYPE_TEXTURE ? static_cast<IDirect3DTexture9 *>(t) : nullptr;
}

bool GXBridge::Bind_Texture8(unsigned sampler, IUnknown *texture8, bool wrap, bool point, unsigned maxAniso)
{
	if (!s_device9 || sampler < 8 || sampler > 15)
		return false;
	if ((int)sampler == s_cloudSampler)
		s_cloudSampler = -1;
	if (texture8 == nullptr)
	{
		s_device9->SetTexture(sampler, nullptr);
		return true;
	}
	IDirect3DBaseTexture9 *t = nullptr;
	if (FAILED(texture8->QueryInterface(kGXD3D9Access, (void **)&t)) || t == nullptr)
		return false;
	s_device9->SetTexture(sampler, t);
	t->Release();
	const DWORD addr = wrap ? D3DTADDRESS_WRAP : D3DTADDRESS_CLAMP;
	s_device9->SetSamplerState(sampler, D3DSAMP_ADDRESSU, addr);
	s_device9->SetSamplerState(sampler, D3DSAMP_ADDRESSV, addr);
	if (point)
	{
		s_device9->SetSamplerState(sampler, D3DSAMP_MINFILTER, D3DTEXF_POINT);
		s_device9->SetSamplerState(sampler, D3DSAMP_MAGFILTER, D3DTEXF_POINT);
		s_device9->SetSamplerState(sampler, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
	}
	else
	{
		s_device9->SetSamplerState(sampler, D3DSAMP_MINFILTER, maxAniso > 1 ? D3DTEXF_ANISOTROPIC : D3DTEXF_LINEAR);
		s_device9->SetSamplerState(sampler, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);
		s_device9->SetSamplerState(sampler, D3DSAMP_MIPFILTER, D3DTEXF_LINEAR);
		s_device9->SetSamplerState(sampler, D3DSAMP_MAXANISOTROPY, maxAniso > 1 ? maxAniso : 1);
	}
	s_device9->SetSamplerState(sampler, D3DSAMP_SRGBTEXTURE, FALSE);
	return true;
}

void GXBridge::Unbind_Cloud_Texture()
{
	if (s_device9 && s_cloudSampler >= 0)
		s_device9->SetTexture((DWORD)s_cloudSampler, nullptr);
	s_cloudSampler = -1;
}

// GeneralsX @feature dhaap 10/12/2026 ModernGroundCover: stream frequency instancing
bool GXBridge::Set_Instancing(unsigned instanceCount)
{
	if (!s_device9 || instanceCount == 0)
		return false;
	if (FAILED(s_device9->SetStreamSourceFreq(0, D3DSTREAMSOURCE_INDEXEDDATA | instanceCount)))
		return false;
	if (FAILED(s_device9->SetStreamSourceFreq(1, D3DSTREAMSOURCE_INSTANCEDATA | 1u)))
	{
		s_device9->SetStreamSourceFreq(0, 1);
		return false;
	}
	return true;
}

void GXBridge::Clear_Instancing()
{
	if (!s_device9)
		return;
	s_device9->SetStreamSourceFreq(0, 1);
	s_device9->SetStreamSourceFreq(1, 1);
}

#else	// no d3d9.h (WebGPU / legacy toolchains): the bridge is never available

void GXBridge::Init(IUnknown *) {}
void GXBridge::Shutdown() { runShutdownCallbacks(); }
void GXBridge::On_Reset() {}
bool GXBridge::Is_Available() { return false; }
void GXBridge::Set_SRGB_Mask(unsigned) {}
unsigned GXBridge::Get_SRGB_Mask() { return 0u; }
void *GXBridge::Get_Device9() { return nullptr; }
bool GXBridge::Create_Cloud_Texture(const unsigned char *, int) { return false; }
bool GXBridge::Has_Cloud_Texture() { return false; }
void GXBridge::Bind_Cloud_Texture(unsigned) {}
void GXBridge::Unbind_Cloud_Texture() {}
bool GXBridge::Read_RGBA16F_Texel(IUnknown *, float *) { return false; }
void GXBridge::Invalidate_D3D8_Caches() {}
bool GXBridge::Supports_MRT() { return false; }
bool GXBridge::Bind_RT1(IUnknown *) { return false; }
void GXBridge::Unbind_RT1() {}
bool GXBridge::Is_RT1_Bound() { return false; }
void GXBridge::Interrupt_RT1() {}
bool GXBridge::Was_RT1_Interrupted() { return false; }
void GXBridge::Suspend_RT1() {}
void GXBridge::Resume_RT1() {}
void GXBridge::Set_Color_Write1(unsigned) {}
bool GXBridge::Color_Fill(IUnknown *, unsigned) { return false; }
bool GXBridge::Resolve(IUnknown *, IUnknown *) { return false; }
bool GXBridge::Set_Instancing(unsigned) { return false; }
void GXBridge::Clear_Instancing() {}

#endif
