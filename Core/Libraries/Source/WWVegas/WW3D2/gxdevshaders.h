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

// FILE: gxdevshaders.h ///////////////////////////////////////////////////////
// GeneralsX @feature dhaap 08/12/2026 GXDevControl: developer-only (env GX_DEV=1) shader hot reload and the
// client-time freeze flag. With GX_DEV unset every function is a cached early-out (no effect on normal play).
// Hot reload: <dir>/<Name>.bin (vkd3d d3dbc output, same name as the W3DShaderBytecode array) replaces the embedded
// bytecode after Reload(); Resolve() maps embedded bytecode to its override when shaders are (re)created.
///////////////////////////////////////////////////////////////////////////////

#pragma once

#include <cstddef>
#include "WWLib/bittype.h"

namespace GXDevShaders
{
	// GX_DEV=1 (cached)
	bool Enabled();

	// Dev freeze: client-time animations (cloud scroll, water sky scroll, exposure adaptation, TAA jitter) hold still.
	extern bool Frozen;
	inline bool Is_Frozen() { return Frozen; }

	// Directory with <Name>.bin overrides (ends with '/').
	void Set_Dir(const char* dir);

	// Override for an embedded W3DShaderBytecode array (content match), or the input when there is none.
	const DWORD* Resolve(const DWORD* code);

	// Reload every <Name>.bin of the dir (new or changed files; removed files revert to the embedded code). A file that
	// is malformed or fails a trial create keeps the previous shader. Releases all ShaderProgramClass handles so they are
	// recreated lazily. Returns the number of shaders now taken from overrides changed by this call; msg gets a summary.
	int Reload(char* msg, size_t msgSize);
}
