// GeneralsX @feature dhaap 27/12/2026 ModernEffekseer: Win32 calls that Effekseer's Direct3D 9 renderer uses and the
// DXVK native headers do not provide (macOS / Linux). Force-included into the upstream files that need it
// (cmake/effekseer.cmake); not used on Windows.
#pragma once

#ifndef _WIN32
#include <unistd.h>
// EffekseerRendererDX9.GpuTimer.cpp (profiler only, never created by the game) waits for query results with Sleep
static inline void Sleep(unsigned int milliseconds)
{
	usleep((useconds_t)milliseconds * 1000u);
}
#endif
