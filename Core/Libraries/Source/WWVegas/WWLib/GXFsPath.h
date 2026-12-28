/*
**	GeneralsX Modern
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

// GeneralsX @bugfix dhaap 28/12/2026 std::filesystem::path from one of the game's narrow path strings.
// On Windows those strings are in the ANSI code page (they go to fopen and CreateFileA), but libstdc++ reads a narrow
// string as UTF-8 and throws filesystem_error on bytes that are not: "C:\Users\Jörg\Documents\..." ended the game with
// "Uncaught Exception". Always build a path through this function; never pass a char string to std::filesystem directly.

#pragma once

#include <filesystem>
#include <string>

#ifdef _WIN32
#include "GXWinDiag.h"
#endif

inline std::filesystem::path GX_Fs_Path(const char *narrow)
{
#ifdef _WIN32
	return std::filesystem::path(GXWinDiag::Ansi_To_Wide(narrow));
#else
	return std::filesystem::path(narrow);
#endif
}

inline std::filesystem::path GX_Fs_Path(const std::string &narrow)
{
	return GX_Fs_Path(narrow.c_str());
}
