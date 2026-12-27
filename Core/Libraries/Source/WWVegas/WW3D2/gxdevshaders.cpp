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

// FILE: gxdevshaders.cpp /////////////////////////////////////////////////////
// GeneralsX @feature dhaap 08/12/2026 GXDevControl: GX_DEV=1 shader hot reload (see gxdevshaders.h)
///////////////////////////////////////////////////////////////////////////////

#include "gxdevshaders.h"
#include "shaderprogram.h"
#include "dx8wrapper.h"
#define W3D_SHADER_BYTECODE_TABLE
#include "W3DDevice/GameClient/W3DShaderBytecode.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include <map>
#include <sys/stat.h>

namespace GXDevShaders
{
bool Frozen = false;

static int s_enabled = -1;
static std::string s_dir;
static const unsigned TableCount = sizeof(W3DShaderBytecode::Table) / sizeof(W3DShaderBytecode::Table[0]);

struct Override
{
	std::vector<DWORD> code;	// empty: none
	long long mtime = 0;
	long long size = 0;
};
static Override s_over[TableCount];
static std::vector<std::vector<DWORD>*> s_retired;	// old override buffers (kept: handles created from them may still be alive)
static std::map<const DWORD*, int> s_index;	// embedded array (any TU copy) -> table index, -1 none
static int s_activeCount = 0;

bool Enabled()
{
	if (s_enabled < 0)
	{
		const char* e = getenv("GX_DEV");
		s_enabled = (e && e[0] == '1') ? 1 : 0;
	}
	return s_enabled > 0;
}

void Set_Dir(const char* dir)
{
	s_dir = dir ? dir : "";
}

// The header's arrays are static, so every TU has its own copy: match by content (stops at the first difference).
static int Find_Index(const DWORD* code)
{
	std::map<const DWORD*, int>::const_iterator it = s_index.find(code);
	if (it != s_index.end())
		return it->second;
	int found = -1;
	for (unsigned i = 0; i < TableCount && found < 0; ++i)
	{
		const W3DShaderBytecode::TableEntry& e = W3DShaderBytecode::Table[i];
		unsigned w = 0;
		while (w < e.words && e.code[w] == code[w])
			++w;
		if (w == e.words)
			found = (int)i;
	}
	s_index[code] = found;
	return found;
}

const DWORD* Resolve(const DWORD* code)
{
	if (code == nullptr || s_activeCount == 0 || !Enabled())
		return code;
	const int idx = Find_Index(code);
	if (idx < 0 || s_over[idx].code.empty())
		return code;
	return s_over[idx].code.data();
}

static bool Read_File(const std::string& path, std::vector<DWORD>& out)
{
	FILE* f = fopen(path.c_str(), "rb");
	if (!f)
		return false;
	fseek(f, 0, SEEK_END);
	const long n = ftell(f);
	fseek(f, 0, SEEK_SET);
	if (n <= 8 || (n % 4) != 0)
	{
		fclose(f);
		return false;
	}
	out.resize((size_t)n / 4);
	const size_t got = fread(out.data(), 1, (size_t)n, f);
	fclose(f);
	return got == (size_t)n;
}

int Reload(char* msg, size_t msgSize)
{
	std::string changed, failed;
	int nChanged = 0, nFailed = 0;
	if (!Enabled() || s_dir.empty())
	{
		snprintf(msg, msgSize, "error: GX_DEV off or no shader dir");
		return 0;
	}
	IDirect3DDevice8* dev = DX8Wrapper::_Get_D3D_Device8();
	for (unsigned i = 0; i < TableCount; ++i)
	{
		const W3DShaderBytecode::TableEntry& e = W3DShaderBytecode::Table[i];
		Override& o = s_over[i];
		const std::string path = s_dir + e.name + ".bin";
		struct stat st;
		if (stat(path.c_str(), &st) != 0)
		{
			if (!o.code.empty())	// file removed: back to the embedded code
			{
				s_retired.push_back(new std::vector<DWORD>(o.code));
				o.code.clear();
				o.mtime = o.size = 0;
				--s_activeCount;
				changed += std::string(" ") + e.name + "(embedded)";
				++nChanged;
			}
			continue;
		}
		long long mtime = (long long)st.st_mtime * 1000000000LL;
#if defined(__APPLE__)
		mtime += (long long)st.st_mtimespec.tv_nsec;
#elif !defined(_WIN32)
		mtime += (long long)st.st_mtim.tv_nsec;
#endif
		if (!o.code.empty() && o.mtime == mtime && o.size == (long long)st.st_size)
			continue;
		std::vector<DWORD> code;
		bool ok = Read_File(path, code);
		// same shader type / model as the embedded code, ends with the end token
		ok = ok && (code[0] & 0xFFFF0000u) == (e.code[0] & 0xFFFF0000u) && code.back() == 0x0000FFFFu;
		if (ok && dev && (code[0] & 0xFFFF0000u) == 0xFFFF0000u)	// pixel shader: trial create
		{
			DWORD h = 0;
			ok = SUCCEEDED(dev->CreatePixelShader(code.data(), &h)) && h != 0;
			if (h)
				dev->DeletePixelShader(h);
		}
		if (!ok)
		{
			failed += std::string(" ") + e.name;
			++nFailed;
			continue;
		}
		if (o.code.empty())
			++s_activeCount;
		else
			s_retired.push_back(new std::vector<DWORD>(o.code));
		o.code.swap(code);
		o.mtime = mtime;
		o.size = (long long)st.st_size;
		changed += std::string(" ") + e.name;
		++nChanged;
	}
	if (nChanged > 0)
	{
		DX8Wrapper::Clear_Program();
		ShaderProgramClass::_Release_All();
	}
	snprintf(msg, msgSize, "%s reloaded %d [%s ] failed %d [%s ] active %d", nFailed ? "error:" : "ok", nChanged,
		changed.c_str(), nFailed, failed.c_str(), s_activeCount);
	fprintf(stderr, "[GXDEV] reloadshaders: %s\n", msg);
	return nChanged;
}

} // namespace GXDevShaders
