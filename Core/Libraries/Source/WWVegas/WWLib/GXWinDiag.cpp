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

// GeneralsX @feature dhaap 28/12/2026 Windows diagnostics, see GXWinDiag.h. Written to work in a process that has
// just crashed: static buffers, Win32 calls only, no game code, no heap after Install().

#ifdef _WIN32

#include "GXWinDiag.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shlobj.h>
#include <shellapi.h>
#include <io.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <exception>
#include <stdexcept>

#ifndef CP_UTF8
#define CP_UTF8 65001
#endif
#ifndef WC_NO_BEST_FIT_CHARS
#define WC_NO_BEST_FIT_CHARS 0x00000400
#endif
#ifndef MEM_IMAGE
#define MEM_IMAGE 0x1000000
#endif

namespace
{
	const char *const DISCORD_URL = "https://discord.gg/xdCjwvZ64t";
	const char *const ISSUES_URL = "https://github.com/dhaap/GeneralsX-Modern/issues";
	const wchar_t *const REPORT_NAME = L"GeneralsX-crash-report.txt";
	const wchar_t *const REPORT_PREV_NAME = L"GeneralsX-crash-report-prev.txt";
	const wchar_t *const LOG_NAME = L"GeneralsX-log.txt";
	const wchar_t *const LOG_PREV_NAME = L"GeneralsX-log-prev.txt";

	char s_product[64] = "?";
	char s_version[160] = "?";
	wchar_t s_dirW[MAX_PATH];			// where the report and the log go, with a trailing backslash
	wchar_t s_dxvkDirW[MAX_PATH];		// where DXVK writes its logs, with a trailing backslash
	wchar_t s_exeDirW[MAX_PATH];		// folder of the executable, with a trailing backslash
	wchar_t s_exeNameW[MAX_PATH];		// executable name without ".exe"
	wchar_t s_profileW[MAX_PATH];		// %USERPROFILE%
	char s_profileUtf8[MAX_PATH * 3];
	bool s_installed = false;
	bool s_logRedirected = false;
	bool s_quiet = false;
	bool s_userDirWarned = false;
	HWND s_hwnd = nullptr;
	LONG s_inReport = 0;
	DWORD s_mainThread = 0;
	bool s_crashReported = false;
	bool s_crashWasStackOverflow = false;
	DWORD s_crashThread = 0;			// the thread that crashed, when the report is written by a helper thread
	HANDLE s_out = INVALID_HANDLE_VALUE;

	enum { NOTE_COUNT = 24, NOTE_NAME = 48, NOTE_VALUE = 464 };
	char s_noteName[NOTE_COUNT][NOTE_NAME];
	char s_noteValue[NOTE_COUNT][NOTE_VALUE];
	LONG s_noteNext = 0;

	// the last C++ throws (see __wrap___cxa_throw at the end of the file)
	enum { THROW_COUNT = 6 };
	struct ThrowRecord { const void *from; const char *type; DWORD thread; DWORD tick; };
	ThrowRecord s_throws[THROW_COUNT];
	LONG s_throwNext = 0;

	// Vulkan check
	int s_vkState = -1;					// -1 not run, 0 fine, 1 no loader, 2 no instance, 3 no device, 4 only older devices
	char s_vkSummary[1536] = "not checked\r\n";
	char s_vkProblem[512] = "";

	// ---------------------------------------------------------------------------------------------------------------
	void To_Utf8(const wchar_t *wide, char *out, int size)
	{
		if (size <= 0)
			return;
		out[0] = 0;
		if (WideCharToMultiByte(CP_UTF8, 0, wide, -1, out, size, nullptr, nullptr) == 0)
			out[size - 1] = 0;
	}

	void To_Wide(const char *utf8, wchar_t *out, int size)
	{
		if (size <= 0)
			return;
		out[0] = 0;
		if (MultiByteToWideChar(CP_UTF8, 0, utf8, -1, out, size) == 0)
			out[size - 1] = 0;
	}

	bool Equal_No_Case(const char *a, const char *b, size_t n)
	{
		for (size_t i = 0; i < n; ++i)
		{
			char x = a[i], y = b[i];
			if (x >= 'A' && x <= 'Z') x += 32;
			if (y >= 'A' && y <= 'Z') y += 32;
			if (x == '/') x = '\\';
			if (y == '/') y = '\\';
			if (x != y)
				return false;
			if (x == 0)
				return true;
		}
		return true;
	}

	// The report is meant to be posted in public: no account name in it. Replaces the profile folder with
	// %USERPROFILE% and the folder after "\Users\" with "*". In place; the text only ever gets shorter or stays.
	void Scrub(char *text)
	{
		const size_t profileLen = strlen(s_profileUtf8);
		static const char mark[] = "%USERPROFILE%";
		const size_t markLen = sizeof(mark) - 1;
		char *dst = text;
		const char *src = text;
		while (*src)
		{
			if (profileLen >= markLen && Equal_No_Case(src, s_profileUtf8, profileLen))
			{
				memcpy(dst, mark, markLen);
				dst += markLen;
				src += profileLen;
				continue;
			}
			if ((src[0] == '\\' || src[0] == '/') && Equal_No_Case(src + 1, "users", 5) && (src[6] == '\\' || src[6] == '/'))
			{
				memmove(dst, src, 7);
				dst += 7;
				src += 7;
				if (*src && *src != '\\' && *src != '/')
					*dst++ = '*';
				while (*src && *src != '\\' && *src != '/' && *src != '"' && *src != '\'' && *src != '\r' && *src != '\n')
					++src;
				continue;
			}
			*dst++ = *src++;
		}
		*dst = 0;
	}

	void Put_Raw(const char *text)
	{
		if (s_out == INVALID_HANDLE_VALUE)
			return;
		DWORD done = 0;
		WriteFile(s_out, text, (DWORD)strlen(text), &done, nullptr);
	}

	void Put(const char *format, ...)
	{
		char line[1280];
		va_list args;
		va_start(args, format);
		_vsnprintf(line, sizeof(line) - 1, format, args);
		va_end(args);
		line[sizeof(line) - 1] = 0;
		Scrub(line);
		Put_Raw(line);
	}

	bool Read_Memory(const void *address, void *out, size_t size)
	{
		SIZE_T done = 0;
		return ReadProcessMemory(GetCurrentProcess(), address, out, size, &done) && done == size;
	}

	// "d3d9.dll+0x1234" for an address inside a loaded module, else the bare address
	void Describe_Address(const void *address, char *out, size_t size)
	{
		MEMORY_BASIC_INFORMATION info;
		wchar_t path[MAX_PATH];
		if (VirtualQuery(address, &info, sizeof(info)) == sizeof(info) && info.State == MEM_COMMIT && info.Type == MEM_IMAGE
			&& info.AllocationBase != nullptr && GetModuleFileNameW((HMODULE)info.AllocationBase, path, MAX_PATH) > 0)
		{
			path[MAX_PATH - 1] = 0;
			const wchar_t *name = wcsrchr(path, L'\\');
			name = name ? name + 1 : path;
			char utf8[MAX_PATH * 3];
			To_Utf8(name, utf8, sizeof(utf8));
			_snprintf(out, size - 1, "%s+0x%IX", utf8, (size_t)((const char *)address - (const char *)info.AllocationBase));
		}
		else
		{
			_snprintf(out, size - 1, "0x%p (not in a module)", address);
		}
		out[size - 1] = 0;
	}

	const char *Exception_Name(DWORD code)
	{
		switch (code)
		{
			case 0xC0000005: return "access violation";
			case 0xC000001D: return "illegal instruction";
			case 0xC0000096: return "privileged instruction";
			case 0xC00000FD: return "stack overflow";
			case 0xC0000094: return "integer division by zero";
			case 0xC000008E: return "floating point division by zero";
			case 0xC0000090: return "floating point invalid operation";
			case 0xC0000006: return "in-page error (disk or network read failed)";
			case 0xC0000017: return "out of memory";
			case 0xC0000135: return "DLL not found";
			case 0xC0000139: return "DLL entry point not found";
			case 0xC0000142: return "DLL initialisation failed";
			case 0xC0000374: return "heap corruption";
			case 0xC0000409: return "stack buffer overrun / fail fast";
			case 0xC0000420: return "assertion failure";
			case 0x80000003: return "breakpoint";
			case 0xE06D7363: return "Microsoft C++ exception";
			case 0x20474343: return "GCC C++ exception nobody caught";
			case 0x21474343: return "GCC C++ exception (forced unwind)";
			default: return "unknown";
		}
	}

	void Put_File_Info(const wchar_t *folder, const wchar_t *name)
	{
		wchar_t path[MAX_PATH * 2];
		_snwprintf(path, MAX_PATH * 2 - 1, L"%ls%ls", folder, name);
		path[MAX_PATH * 2 - 1] = 0;
		char utf8[MAX_PATH * 3];
		To_Utf8(name, utf8, sizeof(utf8));
		WIN32_FILE_ATTRIBUTE_DATA data;
		if (!GetFileAttributesExW(path, GetFileExInfoStandard, &data))
		{
			Put("  %-28s missing\r\n", utf8);
			return;
		}
		SYSTEMTIME time;
		FileTimeToSystemTime(&data.ftLastWriteTime, &time);
		const unsigned long long bytes = ((unsigned long long)data.nFileSizeHigh << 32) | data.nFileSizeLow;
		Put("  %-28s %11I64u bytes  %04u-%02u-%02u\r\n", utf8, bytes, time.wYear, time.wMonth, time.wDay);
	}

	void Put_Big_Files(const wchar_t *subFolder)
	{
		wchar_t pattern[MAX_PATH * 2];
		_snwprintf(pattern, MAX_PATH * 2 - 1, L"%ls%ls*.big", s_exeDirW, subFolder);
		pattern[MAX_PATH * 2 - 1] = 0;
		WIN32_FIND_DATAW found;
		HANDLE find = FindFirstFileW(pattern, &found);
		if (find == INVALID_HANDLE_VALUE)
			return;
		int count = 0;
		do
		{
			char folder[64], name[MAX_PATH * 3];
			To_Utf8(subFolder, folder, sizeof(folder));
			To_Utf8(found.cFileName, name, sizeof(name));
			const unsigned long long bytes = ((unsigned long long)found.nFileSizeHigh << 32) | found.nFileSizeLow;
			Put("  %s%-28s %11I64u bytes\r\n", folder, name, bytes);
		}
		while (++count < 120 && FindNextFileW(find, &found));
		FindClose(find);
	}

	// The last maxLines lines of a text file (reads at most the last 64 KB), or its first lines when head is set
	void Put_File_Lines(const wchar_t *path, int maxLines, bool head)
	{
		HANDLE file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
			OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
		if (file == INVALID_HANDLE_VALUE)
		{
			Put("  (no such file)\r\n");
			return;
		}
		static char buffer[64 * 1024 + 1];
		const DWORD size = GetFileSize(file, nullptr);
		if (!head && size != INVALID_FILE_SIZE && size > sizeof(buffer) - 1)
			SetFilePointer(file, (LONG)(size - (sizeof(buffer) - 1)), nullptr, FILE_BEGIN);
		DWORD got = 0;
		ReadFile(file, buffer, sizeof(buffer) - 1, &got, nullptr);
		CloseHandle(file);
		buffer[got] = 0;
		char *start = buffer;
		if (!head)
		{
			int lines = 0;
			char *p = buffer + got;
			while (p > buffer)
			{
				--p;
				if (*p == '\n' && p + 1 < buffer + got && ++lines > maxLines)
				{
					++p;
					break;
				}
			}
			start = p;
		}
		int lines = 0;
		while (*start && lines < maxLines)
		{
			char *end = start;
			while (*end && *end != '\n' && *end != '\r')
				++end;
			const char stop = *end;
			*end = 0;
			if (end - start > 600)
				start[600] = 0;
			if (*start)
			{
				Put("  %s\r\n", start);
				++lines;
			}
			if (!stop)
				break;
			start = end + 1;
		}
		if (lines == 0)
			Put("  (empty)\r\n");
	}

	void Put_System()
	{
		// Windows version: GetVersionEx answers for the compatibility mode, RtlGetVersion for the real system
		OSVERSIONINFOW version;
		memset(&version, 0, sizeof(version));
		version.dwOSVersionInfoSize = sizeof(version);
		HMODULE ntdll = GetModuleHandleA("ntdll.dll");
		typedef LONG (WINAPI *RtlGetVersionFn)(OSVERSIONINFOW *);
		RtlGetVersionFn rtlGetVersion = ntdll ? (RtlGetVersionFn)(void *)GetProcAddress(ntdll, "RtlGetVersion") : nullptr;
		if (rtlGetVersion)
			rtlGetVersion(&version);
		BOOL wow64 = FALSE;
		typedef BOOL (WINAPI *IsWow64Fn)(HANDLE, BOOL *);
		IsWow64Fn isWow64 = (IsWow64Fn)(void *)GetProcAddress(GetModuleHandleA("kernel32.dll"), "IsWow64Process");
		if (isWow64)
			isWow64(GetCurrentProcess(), &wow64);
		typedef const char *(__cdecl *WineVersionFn)(void);
		WineVersionFn wineVersion = ntdll ? (WineVersionFn)(void *)GetProcAddress(ntdll, "wine_get_version") : nullptr;
		Put("Windows:  %lu.%lu build %lu%s%s%s\r\n", version.dwMajorVersion, version.dwMinorVersion, version.dwBuildNumber,
			sizeof(void *) == 8 ? ", 64-bit" : (wow64 ? ", 64-bit" : ", 32-bit"),
			wineVersion ? ", Wine " : "", wineVersion ? wineVersion() : "");

		char cpu[128] = "?";
		HKEY key;
		if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, "HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0", 0, KEY_READ, &key) == ERROR_SUCCESS)
		{
			DWORD size = sizeof(cpu) - 1, type = 0;
			if (RegQueryValueExA(key, "ProcessorNameString", nullptr, &type, (BYTE *)cpu, &size) != ERROR_SUCCESS)
				strcpy(cpu, "?");
			cpu[sizeof(cpu) - 1] = 0;
			RegCloseKey(key);
		}
		SYSTEM_INFO system;
		GetSystemInfo(&system);
		Put("CPU:      %s, %lu threads\r\n", cpu, system.dwNumberOfProcessors);

		MEMORYSTATUSEX memory;
		memset(&memory, 0, sizeof(memory));
		memory.dwLength = sizeof(memory);
		GlobalMemoryStatusEx(&memory);
		Put("Memory:   %I64u MB installed, %I64u MB free; this process: %I64u MB of %I64u MB address space in use\r\n",
			memory.ullTotalPhys >> 20, memory.ullAvailPhys >> 20,
			(memory.ullTotalVirtual - memory.ullAvailVirtual) >> 20, memory.ullTotalVirtual >> 20);

		HDC screen = GetDC(nullptr);
		const int dpi = screen ? GetDeviceCaps(screen, LOGPIXELSX) : 0;
		if (screen)
			ReleaseDC(nullptr, screen);
		Put("Screen:   %d x %d, %d monitor(s), %d dpi\r\n", GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN),
			GetSystemMetrics(SM_CMONITORS), dpi);

		// graphics adapters and the driver version Windows has on record for each
		char seen[8][128];
		int seenCount = 0;
		for (DWORD index = 0; index < 16; ++index)
		{
			DISPLAY_DEVICEA device;
			memset(&device, 0, sizeof(device));
			device.cb = sizeof(device);
			if (!EnumDisplayDevicesA(nullptr, index, &device, 0))
				break;
			if (device.StateFlags & DISPLAY_DEVICE_MIRRORING_DRIVER)
				continue;
			bool known = false;
			for (int i = 0; i < seenCount; ++i)
				known = known || strcmp(seen[i], device.DeviceString) == 0;
			if (known || seenCount >= 8)
				continue;
			strncpy(seen[seenCount], device.DeviceString, 127);
			seen[seenCount++][127] = 0;
			char driver[64] = "?", date[32] = "?";
			static const char prefix[] = "\\Registry\\Machine\\";
			if (_strnicmp(device.DeviceKey, prefix, sizeof(prefix) - 1) == 0
				&& RegOpenKeyExA(HKEY_LOCAL_MACHINE, device.DeviceKey + sizeof(prefix) - 1, 0, KEY_READ, &key) == ERROR_SUCCESS)
			{
				DWORD size = sizeof(driver) - 1, type = 0;
				if (RegQueryValueExA(key, "DriverVersion", nullptr, &type, (BYTE *)driver, &size) != ERROR_SUCCESS || type != REG_SZ)
					strcpy(driver, "?");
				size = sizeof(date) - 1;
				if (RegQueryValueExA(key, "DriverDate", nullptr, &type, (BYTE *)date, &size) != ERROR_SUCCESS || type != REG_SZ)
					strcpy(date, "?");
				driver[sizeof(driver) - 1] = 0;
				date[sizeof(date) - 1] = 0;
				RegCloseKey(key);
			}
			Put("Graphics: %s, driver %s (%s)%s\r\n", device.DeviceString, driver, date,
				(device.StateFlags & DISPLAY_DEVICE_ATTACHED_TO_DESKTOP) ? ", in use" : "");
		}
		Put("Vulkan:   %s", s_vkSummary);
	}

	// Loaded modules, and how fragmented the address space is (a 32-bit process dies when no large block is left)
	void Put_Modules()
	{
		SYSTEM_INFO system;
		GetSystemInfo(&system);
		const char *address = (const char *)system.lpMinimumApplicationAddress;
		const char *const end = (const char *)system.lpMaximumApplicationAddress;
		const void *lastBase = nullptr;
		size_t largestFree = 0, totalFree = 0;
		int count = 0;
		Put("\r\nLoaded modules:\r\n");
		while (address < end)
		{
			MEMORY_BASIC_INFORMATION info;
			if (VirtualQuery(address, &info, sizeof(info)) != sizeof(info) || info.RegionSize == 0)
				break;
			if (info.State == MEM_FREE)
			{
				totalFree += info.RegionSize;
				if (info.RegionSize > largestFree)
					largestFree = info.RegionSize;
			}
			else if (info.Type == MEM_IMAGE && info.AllocationBase != lastBase && info.AllocationBase != nullptr && count < 200)
			{
				lastBase = info.AllocationBase;
				wchar_t path[MAX_PATH];
				if (GetModuleFileNameW((HMODULE)info.AllocationBase, path, MAX_PATH) > 0)
				{
					path[MAX_PATH - 1] = 0;
					char utf8[MAX_PATH * 3];
					To_Utf8(path, utf8, sizeof(utf8));
					Put("  %p  %s\r\n", info.AllocationBase, utf8);
					++count;
				}
			}
			address = (const char *)info.BaseAddress + info.RegionSize;
		}
		Put("Address space: %Iu MB free, largest free block %Iu MB\r\n", totalFree >> 20, largestFree >> 20);
	}

	void Put_Stack(const CONTEXT *context)
	{
#if defined(_M_IX86) || defined(__i386__)
		const size_t *stack = (const size_t *)context->Esp;
		Put("\r\nRegisters: eip=%08lX esp=%08lX ebp=%08lX eax=%08lX ebx=%08lX ecx=%08lX edx=%08lX esi=%08lX edi=%08lX\r\n",
			context->Eip, context->Esp, context->Ebp, context->Eax, context->Ebx, context->Ecx, context->Edx, context->Esi, context->Edi);
		const void *ip = (const void *)context->Eip;
#elif defined(_M_X64) || defined(__x86_64__)
		const size_t *stack = (const size_t *)context->Rsp;
		Put("\r\nRegisters: rip=%016I64X rsp=%016I64X rbp=%016I64X rax=%016I64X rcx=%016I64X rdx=%016I64X\r\n",
			context->Rip, context->Rsp, context->Rbp, context->Rax, context->Rcx, context->Rdx);
		const void *ip = (const void *)context->Rip;
#else
		const size_t *stack = nullptr;
		const void *ip = nullptr;
#endif
		unsigned char code[16];
		if (ip && Read_Memory(ip, code, sizeof(code)))
		{
			char hex[64];
			for (int i = 0; i < 16; ++i)
				sprintf(hex + i * 3, "%02X ", code[i]);
			Put("Code at the crash address: %s\r\n", hex);
		}
		if (stack == nullptr)
			return;
		// Without frame pointers the stack cannot be walked. List every stack value that points just behind a call
		// instruction inside a module: the real callers are among them, with some stale ones in between.
		Put("\r\nCall stack (return addresses found on the stack, newest first):\r\n");
		int found = 0;
		for (int i = 0; i < 4096 && found < 64; ++i)
		{
			size_t value = 0;
			if (!Read_Memory(stack + i, &value, sizeof(value)))
				break;
			if (value < 0x10000)
				continue;
			MEMORY_BASIC_INFORMATION info;
			if (VirtualQuery((const void *)value, &info, sizeof(info)) != sizeof(info) || info.State != MEM_COMMIT || info.Type != MEM_IMAGE)
				continue;
			if (!(info.Protect & (PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY)))
				continue;
			unsigned char before[7];
			if (!Read_Memory((const char *)value - 7, before, sizeof(before)))
				continue;
			const bool afterCall = before[2] == 0xE8
				|| (before[5] == 0xFF && (before[6] & 0x38) == 0x10)
				|| (before[4] == 0xFF && (before[5] & 0x38) == 0x10)
				|| (before[1] == 0xFF && (before[2] & 0x38) == 0x10)
				|| (before[0] == 0xFF && (before[1] & 0x38) == 0x10);
			if (!afterCall)
				continue;
			char where[MAX_PATH * 3 + 32];
			Describe_Address((const void *)value, where, sizeof(where));
			Put("  %s\r\n", where);
			++found;
		}
		if (found == 0)
			Put("  (none found)\r\n");
	}

	void Report_Path(wchar_t *out, const wchar_t *name)
	{
		_snwprintf(out, MAX_PATH * 2 - 1, L"%ls%ls", s_dirW, name);
		out[MAX_PATH * 2 - 1] = 0;
	}

	bool Game_File_Missing(char *what, size_t size)
	{
		const bool zeroHour = strstr(s_product, "Zero") != nullptr;
		static const wchar_t *const zh[] = { L"INIZH.big", L"W3DZH.big", L"ZH_Generals\\INI.big" };
		static const wchar_t *const base[] = { L"INI.big", L"W3D.big" };
		const wchar_t *const *names = zeroHour ? zh : base;
		const int count = zeroHour ? 3 : 2;
		for (int i = 0; i < count; ++i)
		{
			wchar_t path[MAX_PATH * 2];
			_snwprintf(path, MAX_PATH * 2 - 1, L"%ls%ls", s_exeDirW, names[i]);
			path[MAX_PATH * 2 - 1] = 0;
			if (GetFileAttributesW(path) == INVALID_FILE_ATTRIBUTES && GetFileAttributesW(names[i]) == INVALID_FILE_ATTRIBUTES)
			{
				To_Utf8(names[i], what, (int)size);
				return true;
			}
		}
		return false;
	}

	// Writes the report. kind: one line saying what happened; detail: more text or null; info: the exception or null.
	void Write_Report(const char *kind, const char *detail, EXCEPTION_POINTERS *info)
	{
		fflush(stderr);
		fflush(stdout);
		wchar_t path[MAX_PATH * 2], previous[MAX_PATH * 2];
		Report_Path(path, REPORT_NAME);
		Report_Path(previous, REPORT_PREV_NAME);
		MoveFileExW(path, previous, MOVEFILE_REPLACE_EXISTING);
		s_out = CreateFileW(path, GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
		if (s_out == INVALID_HANDLE_VALUE)
			return;
		Put_Raw("\xEF\xBB\xBF");
		Put("GeneralsX Modern crash report\r\n");
		Put("Please post this file on Discord (%s) or at %s\r\n", DISCORD_URL, ISSUES_URL);
		Put("It holds no personal data: account names in folder paths are replaced.\r\n\r\n");
		SYSTEMTIME now;
		GetLocalTime(&now);
		Put("Version:  %s, %s, %d-bit Windows build\r\n", s_version, s_product, (int)sizeof(void *) * 8);
		Put("Time:     %04u-%02u-%02u %02u:%02u:%02u (local), %lu s after start\r\n", now.wYear, now.wMonth, now.wDay,
			now.wHour, now.wMinute, now.wSecond, (unsigned long)(clock() / CLOCKS_PER_SEC));
		Put("Problem:  %s\r\n", kind);
		if (detail && detail[0])
			Put("Detail:   %s\r\n", detail);

		CONTEXT captured;
		const CONTEXT *context = nullptr;
		if (info && info->ExceptionRecord)
		{
			const EXCEPTION_RECORD *record = info->ExceptionRecord;
			char where[MAX_PATH * 3 + 32];
			Describe_Address(record->ExceptionAddress, where, sizeof(where));
			Put("Code:     0x%08lX (%s)\r\n", record->ExceptionCode, Exception_Name(record->ExceptionCode));
			Put("Where:    %s\r\n", where);
			if ((record->ExceptionCode == 0xC0000005 || record->ExceptionCode == 0xC0000006) && record->NumberParameters >= 2)
			{
				const ULONG_PTR how = record->ExceptionInformation[0];
				Put("Access:   %s address 0x%p\r\n", how == 0 ? "reading" : (how == 1 ? "writing" : "executing"),
					(void *)record->ExceptionInformation[1]);
			}
			context = info->ContextRecord;
		}
		else
		{
			memset(&captured, 0, sizeof(captured));
			RtlCaptureContext(&captured);
			context = &captured;
		}
		const DWORD thread = s_crashThread ? s_crashThread : GetCurrentThreadId();
		Put("Thread:   %lu%s\r\n", thread, thread == s_mainThread ? " (main thread)" : " (not the main thread)");
		Put("\r\n");
		Put_System();

		Put("\r\nNotes:\r\n");
		bool anyNote = false;
		for (int i = 0; i < NOTE_COUNT; ++i)
		{
			if (s_noteName[i][0])
			{
				Put("  %s: %s\r\n", s_noteName[i], s_noteValue[i]);
				anyNote = true;
			}
		}
		if (!anyNote)
			Put("  (none)\r\n");

		Put("\r\nLast C++ exceptions thrown (newest first):\r\n");
		bool anyThrow = false;
		const LONG thrown = s_throwNext & 0x7FFFFFFF;
		for (LONG i = 0; i < THROW_COUNT && i < thrown; ++i)
		{
			const ThrowRecord &record = s_throws[(thrown - 1 - i) % THROW_COUNT];
			if (record.from == nullptr)
				continue;
			char where[MAX_PATH * 3 + 32];
			Describe_Address(record.from, where, sizeof(where));
			Put("  %s  type %s  thread %lu  %lu ms before this report\r\n", where, record.type ? record.type : "?", record.thread,
				GetTickCount() - record.tick);
			anyThrow = true;
		}
		if (!anyThrow)
			Put("  (none)\r\n");

		char folder[MAX_PATH * 3];
		To_Utf8(s_exeDirW, folder, sizeof(folder));
		Put("\r\nGame folder: %s\r\n", folder);
		Put_File_Info(s_exeDirW, L"GeneralsXZH.exe");
		Put_File_Info(s_exeDirW, L"GeneralsX.exe");
		Put_File_Info(s_exeDirW, L"d3d8.dll");
		Put_File_Info(s_exeDirW, L"d3d9.dll");
		Put_File_Info(s_exeDirW, L"dxvk.conf");
		Put_File_Info(s_exeDirW, L"generalsx.big");
		Put_File_Info(s_exeDirW, L"generalsx_hd_terrainmats.big");
		Put_File_Info(s_exeDirW, L"INIZH.big");
		Put_File_Info(s_exeDirW, L"W3DZH.big");
		Put_File_Info(s_exeDirW, L"ZH_Generals\\INI.big");
		Put_File_Info(s_exeDirW, L"INI.big");
		Put_File_Info(s_exeDirW, L"mss32.dll");
		Put_File_Info(s_exeDirW, L"binkw32.dll");

		// every archive the game can load: files of other mods in the folder are a common cause of start-up failures
		Put("Archives (.big):\r\n");
		Put_Big_Files(L"");
		Put_Big_Files(L"ZH_Generals\\");

		if (context)
			Put_Stack(context);
		Put_Modules();

		static const wchar_t *const dxvk[] = { L"_d3d9.log", L"_d3d8.log" };
		for (int i = 0; i < 2; ++i)
		{
			wchar_t log[MAX_PATH * 2];
			_snwprintf(log, MAX_PATH * 2 - 1, L"%ls%ls%ls", s_dxvkDirW, s_exeNameW, dxvk[i]);
			log[MAX_PATH * 2 - 1] = 0;
			char name[MAX_PATH * 3];
			To_Utf8(log + wcslen(s_dxvkDirW), name, sizeof(name));
			Put("\r\nDXVK log %s, first lines:\r\n", name);
			Put_File_Lines(log, 45, true);
			Put("DXVK log %s, last lines:\r\n", name);
			Put_File_Lines(log, 25, false);
		}

		Put("\r\nGame log, last lines:\r\n");
		if (s_logRedirected)
		{
			wchar_t log[MAX_PATH * 2];
			Report_Path(log, LOG_NAME);
			Put_File_Lines(log, 120, false);
		}
		else
		{
			Put("  (the game was started with its output redirected; the log is wherever it was sent)\r\n");
		}
		Put("\r\nEnd of report\r\n");
		CloseHandle(s_out);
		s_out = INVALID_HANDLE_VALUE;
	}

	int Box(const char *utf8, UINT flags, int quietAnswer)
	{
		fprintf(stderr, "[GX_DIAG] message: %s\n", utf8);
		fflush(stderr);
		if (s_quiet)
			return quietAnswer;
		static wchar_t wide[4096];
		To_Wide(utf8, wide, 4096);
		if (s_hwnd && IsWindow(s_hwnd) && GetCurrentThreadId() == s_mainThread)
			ShowWindow(s_hwnd, SW_HIDE);
		return MessageBoxW(nullptr, wide, L"GeneralsX Modern", flags | MB_SETFOREGROUND | MB_TOPMOST | MB_TASKMODAL);
	}

	// The message after a report was written: where it is, where to send it, and an offer to open the folder.
	void Tell_About_Report(const char *headline)
	{
		wchar_t path[MAX_PATH * 2];
		Report_Path(path, REPORT_NAME);
		char utf8[MAX_PATH * 6];
		To_Utf8(path, utf8, sizeof(utf8));
		static char text[4096];
		_snprintf(text, sizeof(text) - 1,
			"%s\n\n"
			"A report was saved here:\n%s\n\n"
			"Please send us that file so we can fix the problem:\n"
			"  Discord:  %s\n"
			"  GitHub:   %s\n\n"
			"Open the folder with the report now?",
			headline, utf8, DISCORD_URL, ISSUES_URL);
		text[sizeof(text) - 1] = 0;
		if (Box(text, MB_YESNO | MB_ICONERROR, IDNO) == IDYES)
		{
			wchar_t arguments[MAX_PATH * 2 + 16];
			_snwprintf(arguments, MAX_PATH * 2 + 15, L"/select,\"%ls\"", path);
			arguments[MAX_PATH * 2 + 15] = 0;
			ShellExecuteW(nullptr, L"open", L"explorer.exe", arguments, nullptr, SW_SHOWNORMAL);
		}
	}

	bool Enter_Report()
	{
		return s_installed && InterlockedExchange(&s_inReport, 1) == 0;
	}

	void On_Terminate()
	{
		// reached when a C++ exception finds no handler, or one is thrown where none may pass
		static char what[512];
		strcpy(what, "no active exception");
		if (std::exception_ptr current = std::current_exception())
		{
			try
			{
				std::rethrow_exception(current);
			}
			catch (const std::exception &e)
			{
				_snprintf(what, sizeof(what) - 1, "%s", e.what());
				what[sizeof(what) - 1] = 0;
			}
			catch (...)
			{
				strcpy(what, "an exception that is not a std::exception");
			}
		}
		if (Enter_Report())
		{
			Write_Report("A C++ exception was not handled (std::terminate)", what, nullptr);
			Tell_About_Report("GeneralsX Modern has stopped because of an error.");
		}
		TerminateProcess(GetCurrentProcess(), 3);
	}

	void On_Abort(int)
	{
		if (Enter_Report())
		{
			Write_Report("The program called abort()", nullptr, nullptr);
			Tell_About_Report("GeneralsX Modern has stopped because of an error.");
		}
		TerminateProcess(GetCurrentProcess(), 3);
	}

	DWORD WINAPI Report_Thread(void *info)
	{
		Write_Report("The game crashed (unhandled exception)", nullptr, (EXCEPTION_POINTERS *)info);
		return 0;
	}

	DWORD WINAPI Message_Thread(void *)
	{
		Tell_About_Report("GeneralsX Modern has crashed.");
		return 0;
	}

	bool Is_Stack_Overflow(EXCEPTION_POINTERS *info)
	{
		return info && info->ExceptionRecord && info->ExceptionRecord->ExceptionCode == 0xC00000FD;
	}

	// runs the function here, or on a fresh thread when this one has no stack left
	void Run(LPTHREAD_START_ROUTINE function, void *argument, bool onHelperThread)
	{
		if (onHelperThread)
		{
			HANDLE helper = CreateThread(nullptr, 0, function, argument, 0, nullptr);
			if (helper != nullptr)
			{
				WaitForSingleObject(helper, INFINITE);
				CloseHandle(helper);
				return;
			}
		}
		function(argument);
	}

	LONG WINAPI Unhandled_Filter(EXCEPTION_POINTERS *info)
	{
		GXWinDiag::Handle_Exception(info);
		GXWinDiag::Show_Crash_Message();
		return EXCEPTION_EXECUTE_HANDLER;
	}

	char s_testKind = 0;

	int Test_Recurse(volatile int depth)
	{
		volatile char pad[512];
		pad[0] = (char)depth;
		return Test_Recurse(depth + 1) + pad[0];
	}

	DWORD WINAPI Test_Crash_Thread(void *delay)
	{
		Sleep(*(DWORD *)delay);
		fprintf(stderr, "[GX_DIAG] GX_TEST_CRASH: failing on purpose (%c)\n", s_testKind ? s_testKind : '-');
		if (s_testKind == 's')
			return (DWORD)Test_Recurse(0);
		if (s_testKind == 't')
			throw std::runtime_error("GX_TEST_CRASH");
		*(volatile int *)(size_t)0x10 = 1;
		return 0;
	}

	bool Folder_Writable(const wchar_t *folder)
	{
		wchar_t probe[MAX_PATH * 2];
		_snwprintf(probe, MAX_PATH * 2 - 1, L"%lsgx-write-test-%lu.tmp", folder, GetCurrentProcessId());
		probe[MAX_PATH * 2 - 1] = 0;
		HANDLE file = CreateFileW(probe, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
		if (file == INVALID_HANDLE_VALUE)
			return false;
		CloseHandle(file);
		return true;
	}

	// <Documents>\<leaf>\, else %LOCALAPPDATA%\GeneralsX Modern\, else %TEMP%\ -- the first that can be written
	void Choose_Folder(const char *userDataLeaf)
	{
		wchar_t leaf[128];
		To_Wide(userDataLeaf, leaf, 128);
		wchar_t base[MAX_PATH];
		if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_PERSONAL | CSIDL_FLAG_CREATE, nullptr, SHGFP_TYPE_CURRENT, base)))
		{
			_snwprintf(s_dirW, MAX_PATH - 1, L"%ls\\%ls\\", base, leaf);
			s_dirW[MAX_PATH - 1] = 0;
			CreateDirectoryW(s_dirW, nullptr);
			if (Folder_Writable(s_dirW))
				return;
		}
		if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA | CSIDL_FLAG_CREATE, nullptr, SHGFP_TYPE_CURRENT, base)))
		{
			_snwprintf(s_dirW, MAX_PATH - 1, L"%ls\\GeneralsX Modern\\", base);
			s_dirW[MAX_PATH - 1] = 0;
			CreateDirectoryW(s_dirW, nullptr);
			if (Folder_Writable(s_dirW))
				return;
		}
		const DWORD length = GetTempPathW(MAX_PATH - 1, s_dirW);
		if (length == 0 || length >= MAX_PATH - 1)
			wcscpy(s_dirW, L".\\");
	}

	// ---------------------------------------------------------------------------------------------------------------
	// Vulkan, by hand: the game does not link the loader and has no Vulkan headers.
#if defined(_M_IX86) || defined(__i386__)
#define GXVK_CALL __stdcall
#else
#define GXVK_CALL
#endif
	struct VkAppInfo
	{
		unsigned sType; const void *pNext; const char *pApplicationName; unsigned applicationVersion;
		const char *pEngineName; unsigned engineVersion; unsigned apiVersion;
	};
	struct VkInstInfo
	{
		unsigned sType; const void *pNext; unsigned flags; const VkAppInfo *pApplicationInfo;
		unsigned enabledLayerCount; const char *const *ppEnabledLayerNames;
		unsigned enabledExtensionCount; const char *const *ppEnabledExtensionNames;
	};
	typedef int (GXVK_CALL *VkEnumerateInstanceVersionFn)(unsigned *);
	typedef int (GXVK_CALL *VkCreateInstanceFn)(const VkInstInfo *, const void *, void **);
	typedef void (GXVK_CALL *VkDestroyInstanceFn)(void *, const void *);
	typedef int (GXVK_CALL *VkEnumeratePhysicalDevicesFn)(void *, unsigned *, void **);
	typedef void (GXVK_CALL *VkGetPhysicalDevicePropertiesFn)(void *, void *);

	void Vk_Version(unsigned version, char *out)
	{
		sprintf(out, "%u.%u.%u", (version >> 22) & 0x7F, (version >> 12) & 0x3FF, version & 0xFFF);
	}

	void Run_Vulkan_Check()
	{
		char *summary = s_vkSummary;
		size_t left = sizeof(s_vkSummary) - 1;
		summary[0] = 0;
#define GXVK_ADD(...) do { int n_ = _snprintf(summary, left, __VA_ARGS__); if (n_ < 0 || (size_t)n_ > left) n_ = (int)left; summary += n_; left -= n_; *summary = 0; } while (0)

		HMODULE loader = LoadLibraryA("vulkan-1.dll");
		if (loader == nullptr)
		{
			s_vkState = 1;
			GXVK_ADD("vulkan-1.dll not found (error %lu)\r\n", GetLastError());
			strcpy(s_vkProblem, "No Vulkan driver was found on this PC (vulkan-1.dll is missing). It comes with the driver of the graphics card.");
			return;
		}
		VkEnumerateInstanceVersionFn enumerateVersion = (VkEnumerateInstanceVersionFn)(void *)GetProcAddress(loader, "vkEnumerateInstanceVersion");
		VkCreateInstanceFn createInstance = (VkCreateInstanceFn)(void *)GetProcAddress(loader, "vkCreateInstance");
		VkDestroyInstanceFn destroyInstance = (VkDestroyInstanceFn)(void *)GetProcAddress(loader, "vkDestroyInstance");
		VkEnumeratePhysicalDevicesFn enumerateDevices = (VkEnumeratePhysicalDevicesFn)(void *)GetProcAddress(loader, "vkEnumeratePhysicalDevices");
		VkGetPhysicalDevicePropertiesFn getProperties = (VkGetPhysicalDevicePropertiesFn)(void *)GetProcAddress(loader, "vkGetPhysicalDeviceProperties");
		unsigned loaderVersion = 1u << 22;
		if (enumerateVersion)
			enumerateVersion(&loaderVersion);
		char text[32];
		Vk_Version(loaderVersion, text);
		GXVK_ADD("loader %s", text);
		if (!createInstance || !destroyInstance || !enumerateDevices || !getProperties)
		{
			s_vkState = 2;
			GXVK_ADD(", but it lacks the basic functions\r\n");
			strcpy(s_vkProblem, "The Vulkan loader on this PC (vulkan-1.dll) is damaged or very old.");
			FreeLibrary(loader);
			return;
		}
		VkAppInfo app;
		memset(&app, 0, sizeof(app));
		app.sType = 0;
		app.pApplicationName = "GeneralsX Modern";
		app.pEngineName = "GeneralsX Modern";
		app.apiVersion = loaderVersion >= ((1u << 22) | (1u << 12)) ? ((1u << 22) | (3u << 12)) : (1u << 22);
		VkInstInfo create;
		memset(&create, 0, sizeof(create));
		create.sType = 1;
		create.pApplicationInfo = &app;
		void *instance = nullptr;
		const int result = createInstance(&create, nullptr, &instance);
		if (result != 0 || instance == nullptr)
		{
			s_vkState = 2;
			GXVK_ADD(", vkCreateInstance failed (%d)\r\n", result);
			_snprintf(s_vkProblem, sizeof(s_vkProblem) - 1, "Vulkan could not be started on this PC (error %d). The graphics driver is missing, damaged or too old.", result);
			FreeLibrary(loader);
			return;
		}
		void *devices[16];
		unsigned count = 16;
		const int enumerated = enumerateDevices(instance, &count, devices);
		if ((enumerated != 0 && enumerated != 5 /* VK_INCOMPLETE */) || count == 0)
		{
			s_vkState = 3;
			GXVK_ADD(", no Vulkan graphics device (%d)\r\n", enumerated);
			strcpy(s_vkProblem, "Windows has no graphics card with a Vulkan driver. This also happens over Remote Desktop and in some virtual machines.");
			destroyInstance(instance, nullptr);
			FreeLibrary(loader);
			return;
		}
		GXVK_ADD(", %u device(s)\r\n", count);
		unsigned best = 0;
		char bestName[256] = "";
		for (unsigned i = 0; i < count; ++i)
		{
			// VkPhysicalDeviceProperties: apiVersion, driverVersion, vendorID, deviceID, deviceType, deviceName[256], ...
			static union { unsigned long long align; unsigned char bytes[4096]; } properties;
			memset(&properties, 0, sizeof(properties));
			getProperties(devices[i], &properties);
			unsigned head[5];
			memcpy(head, properties.bytes, sizeof(head));
			char name[257];
			memcpy(name, properties.bytes + 20, 256);
			name[256] = 0;
			char api[32], driver[48];
			Vk_Version(head[0], api);
			if (head[2] == 0x10DE)
				sprintf(driver, "%u.%u.%u", (head[1] >> 22) & 0x3FF, (head[1] >> 14) & 0xFF, (head[1] >> 6) & 0xFF);
			else if (head[2] == 0x8086)
				sprintf(driver, "%u.%u", head[1] >> 14, head[1] & 0x3FFF);
			else
				Vk_Version(head[1], driver);
			static const char *const types[] = { "other", "integrated", "discrete", "virtual", "software" };
			GXVK_ADD("          device %u: %s, Vulkan %s, driver %s (0x%08X), vendor 0x%04X, device 0x%04X, %s\r\n", i, name, api, driver,
				head[1], head[2], head[3], head[4] < 5 ? types[head[4]] : "?");
			if (head[0] > best)
			{
				best = head[0];
				strcpy(bestName, name);
			}
		}
		destroyInstance(instance, nullptr);
		FreeLibrary(loader);
		if (best < ((1u << 22) | (3u << 12)))
		{
			s_vkState = 4;
			Vk_Version(best, text);
			_snprintf(s_vkProblem, sizeof(s_vkProblem) - 1, "The driver of your graphics card (%s) offers Vulkan %s. Vulkan 1.3 is needed.", bestName, text);
			s_vkProblem[sizeof(s_vkProblem) - 1] = 0;
			return;
		}
		s_vkState = 0;
#undef GXVK_ADD
	}
}

namespace GXWinDiag
{

void Install(const char *product, const char *version, const char *userDataLeaf)
{
	if (s_installed)
		return;
	// started by D3D_Failure() of a game that is about to exit: let it go first (single instance check, log file)
	if (const char *waitFor = getenv("GX_WAIT_PID"))
	{
		HANDLE parent = OpenProcess(SYNCHRONIZE, FALSE, (DWORD)strtoul(waitFor, nullptr, 10));
		if (parent != nullptr)
		{
			WaitForSingleObject(parent, 10000);
			CloseHandle(parent);
		}
		SetEnvironmentVariableA("GX_WAIT_PID", nullptr);
	}
	strncpy(s_product, product ? product : "?", sizeof(s_product) - 1);
	strncpy(s_version, version ? version : "?", sizeof(s_version) - 1);
	s_mainThread = GetCurrentThreadId();

	// GeneralsX @bugfix dhaap 28/12/2026 The executable has no manifest. Without this call Windows scales the game on
	// every display that is not at 100 %: a blurred picture, and mouse positions that do not match the game's resolution.
	if (getenv("GX_NO_DPI_AWARE") == nullptr)
	{
		// GeneralsX @bugfix Claude 28/12/2026 Per-monitor awareness where Windows has it (8.1 and later). "System aware"
		// only matches the scale the main display had at sign-in: when the scale of the display changes afterwards, as it
		// can when the game switches the display to another resolution, Windows scales the window again and the
		// full screen window no longer covers the screen it takes its mouse input from. A per-monitor aware window is
		// never scaled. (Value 2 = PROCESS_PER_MONITOR_DPI_AWARE; the window frame keeps the system size.)
		bool done = false;
		HMODULE shcore = LoadLibraryA("shcore.dll");
		if (shcore != nullptr)
		{
			typedef HRESULT (WINAPI *SetProcessDpiAwarenessFn)(int);
			SetProcessDpiAwarenessFn setAwareness = (SetProcessDpiAwarenessFn)(void *)GetProcAddress(shcore, "SetProcessDpiAwareness");
			if (setAwareness != nullptr)
				done = SUCCEEDED(setAwareness(2));
		}
		if (!done)
		{
			typedef BOOL (WINAPI *SetProcessDPIAwareFn)(void);
			HMODULE user32 = GetModuleHandleA("user32.dll");
			SetProcessDPIAwareFn setAware = user32 ? (SetProcessDPIAwareFn)(void *)GetProcAddress(user32, "SetProcessDPIAware") : nullptr;
			if (setAware)
				setAware();
		}
	}

	wchar_t exe[MAX_PATH];
	exe[0] = 0;
	GetModuleFileNameW(nullptr, exe, MAX_PATH);
	exe[MAX_PATH - 1] = 0;
	wcscpy(s_exeDirW, exe);
	wchar_t *slash = wcsrchr(s_exeDirW, L'\\');
	if (slash)
	{
		wcscpy(s_exeNameW, slash + 1);
		slash[1] = 0;
	}
	else
	{
		wcscpy(s_exeNameW, s_exeDirW);
		wcscpy(s_exeDirW, L".\\");
	}
	wchar_t *dot = wcsrchr(s_exeNameW, L'.');
	if (dot)
		*dot = 0;
	if (GetEnvironmentVariableW(L"USERPROFILE", s_profileW, MAX_PATH) == 0 || wcslen(s_profileW) < 4)
		s_profileW[0] = 0;
	To_Utf8(s_profileW, s_profileUtf8, sizeof(s_profileUtf8));

	// GeneralsX @bugfix dhaap 28/12/2026 The game opens its data, dxvk.conf and the DXVK DLLs' caches relative to the
	// working folder. The original WinMain moved there itself; this port lost that, so a start from another folder
	// (a script, "Run", some launchers) found no data. GX_KEEP_CWD=1 leaves the folder alone.
	if (getenv("GX_KEEP_CWD") == nullptr && s_exeDirW[0] != 0)
		SetCurrentDirectoryW(s_exeDirW);

	Choose_Folder(userDataLeaf ? userDataLeaf : "GeneralsX Modern");

	// DXVK writes its logs to the working folder by default; keep them with ours, where the report picks them up
	wchar_t dxvkPath[MAX_PATH];
	const DWORD given = GetEnvironmentVariableW(L"DXVK_LOG_PATH", dxvkPath, MAX_PATH);
	if (given > 0 && given < MAX_PATH - 2)
	{
		wcscpy(s_dxvkDirW, dxvkPath);
		if (s_dxvkDirW[wcslen(s_dxvkDirW) - 1] != L'\\')
			wcscat(s_dxvkDirW, L"\\");
	}
	else
	{
		wcscpy(s_dxvkDirW, s_dirW);
		wcscpy(dxvkPath, s_dirW);
		dxvkPath[wcslen(dxvkPath) - 1] = 0;		// DXVK appends the separator itself
		SetEnvironmentVariableW(L"DXVK_LOG_PATH", dxvkPath);
	}

	// A program started from a shortcut has nowhere to print to: everything the game says would be lost.
	const HANDLE standardError = GetStdHandle(STD_ERROR_HANDLE);
	const bool hasOutput = standardError != nullptr && standardError != INVALID_HANDLE_VALUE && GetFileType(standardError) != FILE_TYPE_UNKNOWN;
	if ((!hasOutput || getenv("GX_LOGFILE") != nullptr) && getenv("GX_NO_LOGFILE") == nullptr)
	{
		wchar_t log[MAX_PATH * 2], previous[MAX_PATH * 2];
		Report_Path(log, LOG_NAME);
		Report_Path(previous, LOG_PREV_NAME);
		MoveFileExW(log, previous, MOVEFILE_REPLACE_EXISTING);
		if (_wfreopen(log, L"a", stderr) != nullptr)
		{
			setvbuf(stderr, nullptr, _IONBF, 0);
			SetStdHandle(STD_ERROR_HANDLE, (HANDLE)_get_osfhandle(_fileno(stderr)));
			s_logRedirected = true;
		}
		if (_wfreopen(log, L"a", stdout) != nullptr)
		{
			setvbuf(stdout, nullptr, _IONBF, 0);
			SetStdHandle(STD_OUTPUT_HANDLE, (HANDLE)_get_osfhandle(_fileno(stdout)));
		}
	}
	SYSTEMTIME now;
	GetLocalTime(&now);
	fprintf(stderr, "[GX_DIAG] GeneralsX Modern %s, %s, started %04u-%02u-%02u %02u:%02u:%02u\n", s_version, s_product,
		now.wYear, now.wMonth, now.wDay, now.wHour, now.wMinute, now.wSecond);

	s_installed = true;
	if (getenv("GX_NO_CRASH_DIALOG") != nullptr)
		s_quiet = true;
	SetUnhandledExceptionFilter(Unhandled_Filter);
	std::set_terminate(On_Terminate);
	signal(SIGABRT, On_Abort);

	// GX_TEST_CRASH=<seconds>: crash on purpose after that time, to check that the report and the message work
	if (const char *test = getenv("GX_TEST_CRASH"))
	{
		static DWORD delay;
		delay = (DWORD)atoi(test) * 1000;
		s_testKind = test[0] ? test[strlen(test) - 1] : 0;
		CloseHandle(CreateThread(nullptr, 0, Test_Crash_Thread, &delay, 0, nullptr));
	}
}

void Set_Main_Window(void *hwnd)
{
	s_hwnd = (HWND)hwnd;
}

void Set_Quiet(bool quiet)
{
	s_quiet = quiet || getenv("GX_NO_CRASH_DIALOG") != nullptr;
}

void Handle_Exception(struct _EXCEPTION_POINTERS *info)
{
	if (!Enter_Report())
		return;
	s_crashThread = GetCurrentThreadId();
	s_crashWasStackOverflow = Is_Stack_Overflow(info);
	s_crashReported = true;
	Run(Report_Thread, info, s_crashWasStackOverflow);
}

void Show_Crash_Message()
{
	if (!s_crashReported)
		return;
	s_crashReported = false;
	Run(Message_Thread, nullptr, s_crashWasStackOverflow);
}

void Fatal_Error(const char *reason)
{
	if (!Enter_Report())
		return;
	Write_Report("The game stopped itself because of a fatal error", reason, nullptr);
	char missing[128];
	if (Game_File_Missing(missing, sizeof(missing)))
	{
		char folder[MAX_PATH * 3];
		To_Utf8(s_exeDirW, folder, sizeof(folder));
		static char text[2048];
		_snprintf(text, sizeof(text) - 1,
			"GeneralsX Modern cannot start: a file of the original game is missing.\n\n"
			"Missing: %s\nFolder: %s\n\n"
			"GeneralsX Modern needs the files of your own copy of Command & Conquer Generals Zero Hour "
			"(and of the original Generals). Run the GeneralsX Modern setup again and choose the folder of your game.",
			missing, folder);
		text[sizeof(text) - 1] = 0;
		Box(text, MB_OK | MB_ICONERROR, IDOK);
		return;
	}
	Tell_About_Report("GeneralsX Modern has stopped because of an error.");
}

void D3D_Failure(const char *detail)
{
	if (!Enter_Report())
		return;
	Write_Report("The graphics could not be started (Direct3D / DXVK / Vulkan)", detail, nullptr);
	if (getenv("GX_CLASSIC_D3D") != nullptr)
	{
		// Windows' own Direct3D failed as well: nothing left to offer
		Tell_About_Report("GeneralsX Modern could not start the graphics, not even the classic ones.");
		return;
	}
	// DXVK loaded but got no device (a driver that claims Vulkan 1.3 and lacks a feature, a broken overlay ...):
	// offer the same way out as when Vulkan is missing, by starting the game again on Windows' own d3d8.dll.
	wchar_t path[MAX_PATH * 2];
	Report_Path(path, REPORT_NAME);
	char utf8[MAX_PATH * 6];
	To_Utf8(path, utf8, sizeof(utf8));
	static char text[4096];
	_snprintf(text, sizeof(text) - 1,
		"GeneralsX Modern could not start the modern graphics.\n\n"
		"Most often the driver of the graphics card is too old. Install the newest driver from NVIDIA, AMD or Intel "
		"(Windows Update does not always have it) and try again.\n\n"
		"A report was saved here:\n%s\n"
		"If a new driver does not help, please send us that file:\n"
		"  Discord:  %s\n"
		"  GitHub:   %s\n\n"
		"Start the game with the classic graphics now?",
		utf8, DISCORD_URL, ISSUES_URL);
	text[sizeof(text) - 1] = 0;
	if (Box(text, MB_YESNO | MB_ICONERROR, IDYES) != IDYES)
		return;
	wchar_t pid[32];
	_snwprintf(pid, 31, L"%lu", GetCurrentProcessId());
	pid[31] = 0;
	SetEnvironmentVariableW(L"GX_CLASSIC_D3D", L"1");
	SetEnvironmentVariableW(L"GX_WAIT_PID", pid);		// the new process waits for this one: only one game may run
	STARTUPINFOW startup;
	memset(&startup, 0, sizeof(startup));
	startup.cb = sizeof(startup);
	PROCESS_INFORMATION process;
	static wchar_t commandLine[4096];
	wcsncpy(commandLine, GetCommandLineW(), 4095);
	commandLine[4095] = 0;
	if (CreateProcessW(nullptr, commandLine, nullptr, nullptr, TRUE, 0, nullptr, nullptr, &startup, &process))
	{
		CloseHandle(process.hThread);
		CloseHandle(process.hProcess);
	}
	else
	{
		fprintf(stderr, "[GX_DIAG] restart with the classic graphics failed (error %lu)\n", GetLastError());
	}
}

bool Check_Vulkan()
{
	if (s_vkState < 0)
	{
		Run_Vulkan_Check();
		fprintf(stderr, "[GX_DIAG] Vulkan: %s", s_vkSummary);
		if (s_vkState != 0)
			fprintf(stderr, "[GX_DIAG] Vulkan check failed (%d): %s\n", s_vkState, s_vkProblem);
	}
	return s_vkState == 0;
}

bool Ask_Classic_Graphics()
{
	static char text[2048];
	_snprintf(text, sizeof(text) - 1,
		"The modern graphics of GeneralsX Modern need a graphics card and a driver with Vulkan 1.3.\n\n"
		"%s\n\n"
		"What usually helps: install the newest driver for your graphics card from NVIDIA, AMD or Intel "
		"(Windows Update does not always have it). Graphics cards from before about 2014 cannot run the modern graphics.\n\n"
		"Start the game with the classic graphics for now?",
		s_vkProblem);
	text[sizeof(text) - 1] = 0;
	const bool classic = Box(text, MB_YESNO | MB_ICONWARNING, IDYES) == IDYES;
	Note("Graphics", classic ? "classic (Windows' own Direct3D 8): the Vulkan check failed" : "the Vulkan check failed, the player chose to quit");
	return classic;
}

bool Game_Has_Own_D3D8()
{
	wchar_t path[MAX_PATH * 2];
	if (s_exeDirW[0] == 0)
		return GetFileAttributesA("d3d8.dll") != INVALID_FILE_ATTRIBUTES;
	_snwprintf(path, MAX_PATH * 2 - 1, L"%lsd3d8.dll", s_exeDirW);
	path[MAX_PATH * 2 - 1] = 0;
	return GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES;
}

void System_D3D8_Path(char *out, size_t size)
{
	char folder[MAX_PATH];
	const UINT length = GetSystemDirectoryA(folder, MAX_PATH);
	if (length == 0 || length >= MAX_PATH)
		strcpy(folder, "C:\\Windows\\System32");
	_snprintf(out, size - 1, "%s\\d3d8.dll", folder);
	out[size - 1] = 0;
}

void Check_User_Dir(const char *ansiDir)
{
	if (ansiDir == nullptr || ansiDir[0] == 0 || s_userDirWarned)
		return;
	CreateDirectoryA(ansiDir, nullptr);
	char probe[MAX_PATH * 2];
	_snprintf(probe, sizeof(probe) - 1, "%sgx-write-test-%lu.tmp", ansiDir, GetCurrentProcessId());
	probe[sizeof(probe) - 1] = 0;
	HANDLE file = CreateFileA(probe, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
	if (file != INVALID_HANDLE_VALUE)
	{
		CloseHandle(file);
		Note("User data folder", ansiDir);
		return;
	}
	const DWORD error = GetLastError();
	s_userDirWarned = true;
	char value[NOTE_VALUE];
	_snprintf(value, sizeof(value) - 1, "%s cannot be written (error %lu)", ansiDir, error);
	value[sizeof(value) - 1] = 0;
	Note("User data folder", value);
	static char text[2048];
	_snprintf(text, sizeof(text) - 1,
		"GeneralsX Modern cannot write to its settings folder:\n%s\n(Windows error %lu)\n\n"
		"The game will start, but settings, saved games and replays will not be kept.\n\n"
		"The usual cause is \"Controlled folder access\" in Windows Security (Virus & threat protection > Ransomware protection): "
		"allow GeneralsXZH.exe there, or check that your Documents folder is available.",
		ansiDir, error);
	text[sizeof(text) - 1] = 0;
	Box(text, MB_OK | MB_ICONWARNING, IDOK);
}

bool Wide_Path_To_Ansi(const wchar_t *wide, char *out, size_t size)
{
	if (wide == nullptr || out == nullptr || size == 0)
		return false;
	out[0] = 0;
	if (GetACP() == CP_UTF8)
		return WideCharToMultiByte(CP_ACP, 0, wide, -1, out, (int)size, nullptr, nullptr) > 0;
	BOOL lossy = FALSE;
	if (WideCharToMultiByte(CP_ACP, WC_NO_BEST_FIT_CHARS, wide, -1, out, (int)size, nullptr, &lossy) > 0 && !lossy)
		return true;
	// characters outside the code page (say a Cyrillic account name on a western Windows): the 8.3 name is plain ASCII
	wchar_t shortPath[MAX_PATH];
	const DWORD length = GetShortPathNameW(wide, shortPath, MAX_PATH);
	lossy = FALSE;
	if (length > 0 && length < MAX_PATH
		&& WideCharToMultiByte(CP_ACP, WC_NO_BEST_FIT_CHARS, shortPath, -1, out, (int)size, nullptr, &lossy) > 0 && !lossy)
		return true;
	out[0] = 0;
	return false;
}

std::wstring Ansi_To_Wide(const char *ansi)
{
	std::wstring wide;
	if (ansi == nullptr || ansi[0] == 0)
		return wide;
	const int length = MultiByteToWideChar(CP_ACP, 0, ansi, -1, nullptr, 0);
	if (length <= 1)
		return wide;
	wide.resize(length - 1);
	MultiByteToWideChar(CP_ACP, 0, ansi, -1, &wide[0], length);
	return wide;
}

void Note(const char *name, const char *value)
{
	if (name == nullptr || value == nullptr)
		return;
	int slot = -1;
	for (int i = 0; i < NOTE_COUNT; ++i)
	{
		if (strncmp(s_noteName[i], name, NOTE_NAME - 1) == 0)
		{
			slot = i;
			break;
		}
	}
	if (slot < 0)
	{
		slot = (int)InterlockedIncrement(&s_noteNext) - 1;
		if (slot >= NOTE_COUNT)
			return;
	}
	strncpy(s_noteValue[slot], value, NOTE_VALUE - 1);
	s_noteValue[slot][NOTE_VALUE - 1] = 0;
	strncpy(s_noteName[slot], name, NOTE_NAME - 1);
	s_noteName[slot][NOTE_NAME - 1] = 0;
}

} // namespace GXWinDiag

// GeneralsX @feature dhaap 28/12/2026 MinGW builds link with -Wl,--wrap=__cxa_throw: every C++ throw passes here first.
// The game catches most exceptions far from where they start and reports only "uncaught exception"; the report shows
// these records so the origin can be looked up in the debug file.
#if defined(__MINGW32__)
#include <typeinfo>
#include <cxxabi.h>
extern "C"
{
	void __real___cxa_throw(void *object, std::type_info *type, void (_GLIBCXX_CDTOR_CALLABI *destructor)(void *)) __attribute__((noreturn));
	void __wrap___cxa_throw(void *object, std::type_info *type, void (_GLIBCXX_CDTOR_CALLABI *destructor)(void *)) __attribute__((noreturn));
	void __wrap___cxa_throw(void *object, std::type_info *type, void (_GLIBCXX_CDTOR_CALLABI *destructor)(void *))
	{
		ThrowRecord &record = s_throws[((InterlockedIncrement(&s_throwNext) - 1) & 0x7FFFFFFF) % THROW_COUNT];
		record.from = __builtin_return_address(0);
		record.type = type ? type->name() : nullptr;
		record.thread = GetCurrentThreadId();
		record.tick = GetTickCount();
		__real___cxa_throw(object, type, destructor);
	}
}
#endif

#endif // _WIN32
