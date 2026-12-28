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

// GeneralsX @feature dhaap 28/12/2026 Windows diagnostics: a readable crash report, a log file, a Vulkan check before
// DXVK is loaded and plain messages for the failures a player can fix. Everything here is Windows only.
//
// Files, all in <Documents>\<user data folder of the game>\ (or %LOCALAPPDATA%\GeneralsX Modern, or %TEMP%, when that
// folder cannot be written):
//   GeneralsX-crash-report.txt   the last crash (the one before it: GeneralsX-crash-report-prev.txt)
//   GeneralsX-log.txt            what the game prints to stderr / stdout (the run before it: GeneralsX-log-prev.txt)
//   GeneralsXZH_d3d9.log ...     the DXVK logs (DXVK_LOG_PATH is pointed here unless it is set)
// Environment: GX_NO_CRASH_DIALOG=1 no message boxes (automated runs), GX_NO_LOGFILE=1 keep stderr as it is,
// GX_SKIP_VULKAN_CHECK=1 load DXVK without the check, GX_CLASSIC_D3D=1 use Windows' own Direct3D 8 (classic graphics).
// GX_TEST_CRASH=<seconds>[s|t] crashes on purpose after that time (to try the report; s = stack overflow, t = C++ throw), GX_LOGFILE=1 writes the log file even
// when the output is redirected, GX_NO_DPI_AWARE=1 leaves the process DPI-unaware.

#pragma once

#ifdef _WIN32

#include <stddef.h>
#include <string>

struct _EXCEPTION_POINTERS;

namespace GXWinDiag
{
	// Call first thing in WinMain. product: "Zero Hour" / "Generals"; version: mod version and git revision;
	// userDataLeaf: the folder name under Documents.
	void Install(const char *product, const char *version, const char *userDataLeaf);

	// The game window, minimised before a message box is shown (a full-screen window would cover it).
	void Set_Main_Window(void *hwnd);

	// No message boxes from here on (headless runs).
	void Set_Quiet(bool quiet);

	// Unhandled exception, step 1: writes the report. Call it before anything else the filter does (dumps, stack
	// walks): those can fail in a damaged process, the report should exist by then.
	void Handle_Exception(struct _EXCEPTION_POINTERS *info);

	// Unhandled exception, step 2: tells the player where the report is. Returns after the message box.
	void Show_Crash_Message();

	// A fatal error the game found itself (ReleaseCrash): report + message. Returns; the caller ends the process.
	void Fatal_Error(const char *reason);

	// Direct3D / DXVK did not give us a device: report + message, and on request a second start of the game on
	// Windows' own Direct3D (GX_CLASSIC_D3D=1, GX_WAIT_PID=<this process>). Returns; the caller ends the process.
	void D3D_Failure(const char *detail);

	// true when DXVK can be expected to start: a Vulkan loader and a device with Vulkan 1.3. Also remembers the
	// devices for the crash report. The result is cached.
	bool Check_Vulkan();

	// Called when Check_Vulkan() is false: explains it and asks whether to start with the classic graphics.
	// true = use Windows' own d3d8.dll, false = the player chose to quit.
	bool Ask_Classic_Graphics();

	// true when a d3d8.dll lies next to the executable (ours: DXVK), which Windows loads before its own.
	bool Game_Has_Own_D3D8();

	// Full path of Windows' own d3d8.dll.
	void System_D3D8_Path(char *out, size_t size);

	// Warns once when the game's user data folder cannot be written (options, saves and replays would be lost).
	void Check_User_Dir(const char *ansiDir);

	// A wide path as a string the game's ANSI file calls can open. Uses the short (8.3) name when the path has
	// characters outside the ANSI code page. false when no usable form exists.
	bool Wide_Path_To_Ansi(const wchar_t *wide, char *out, size_t size);

	// A string in the ANSI code page (what the game's file calls take) as UTF-16. See GXFsPath.h.
	std::wstring Ansi_To_Wide(const char *ansi);

	// One more "name: value" line for the report (renderer state and the like). Cheap; safe from any thread.
	void Note(const char *name, const char *value);
}

#endif // _WIN32
