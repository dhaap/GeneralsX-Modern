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

// FILE: W3DDevControl.cpp ////////////////////////////////////////////////////
// GeneralsX @feature dhaap 08/12/2026 GXDevControl: GX_DEV=1 command file (see W3DDevControl.h). Developer tooling only: with GX_DEV unset W3DDevControl_Update returns
// after one cached check.
///////////////////////////////////////////////////////////////////////////////

#include "W3DDevice/GameClient/W3DVoxelDestruction.h"	// GeneralsX @feature dhaap 27/12/2026 ModernVoxelDestruction
#include "GameClient/Shell.h"
#include "Common/GameState.h"
#include "Common/GraphicsMaster.h"	// GeneralsX @feature dhaap 24/12/2026 GraphicsMaster
#include "GameClient/GadgetComboBox.h"	// GeneralsX @feature dhaap 17/12/2026 weather command
#include "GameClient/GameWindowManager.h"
#include "W3DDevice/GameClient/W3DHudArt.h"
#include "GameClient/InGameUI.h"	// GeneralsX @feature dhaap 25/12/2026 ui command
#include "GameClient/Display.h"
#include "Common/NameKeyGenerator.h"	// GeneralsX @feature dhaap 12/12/2026 menu command
#include "W3DDevice/GameClient/W3DDevControl.h"
#include "W3DDevice/GameClient/W3DScreenshot.h"
#include "W3DDevice/GameClient/W3DPostProcess.h"
#include "Common/GlobalData.h"
#include "Common/INI.h"
#include "Common/GameEngine.h"
#include "Common/FramePacer.h"
#include "GameLogic/GameLogic.h"
#include "WW3D2/gxdevshaders.h"
#include "WW3D2/gxframestats.h"
#include "WW3D2/dx8wrapper.h"	// GeneralsX @perf dhaap 27/12/2026 stats: DX8FrameStatistics
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <string>
#include <vector>
#include <sys/stat.h>
#include <filesystem>
#include "WWLib/GXFsPath.h"
#ifdef SAGE_USE_SDL3
#include <SDL3/SDL.h>	// GeneralsX @feature dhaap 08/12/2026 GXDevControl window minimize / hide
#elif defined(_WIN32)
#include <windows.h>
#endif
#include "W3DDevice/GameClient/W3DEffekseer.h"	// GeneralsX @feature dhaap 27/12/2026 ModernEffekseer "efk"
#include "W3DDevice/GameClient/W3DProjectileFX.h"	// GeneralsX @feature dhaap 17/12/2026 ModernProjectiles "catch"

#ifdef SAGE_USE_SDL3
extern SDL_Window* TheSDL3Window;
#elif defined(_WIN32)
extern HWND ApplicationHWnd;
#endif
extern Bool W3DDisplay_DevCentreGround(Coord3D *ground);	// GeneralsX @feature dhaap 27/12/2026 ModernEffekseer (W3DDisplay.cpp)
extern Int HeightMap_DevStaleRefinedTiles(Int *tiles);	// HeightMap.cpp

// GeneralsX @build dhaap 26/12/2026 Windows port: the window and input commands behind one small interface. SDL3 builds go
// through the SDL event queue; the Win32 build posts mouse messages to its own window (Win32Mouse reads those) and injects
// scan codes for DirectInput, which needs the window in the foreground.
namespace
{
#ifdef SAGE_USE_SDL3
bool devHasWindow() { return TheSDL3Window != nullptr; }
bool devWindowSize(int &w, int &h) { return TheSDL3Window != nullptr && SDL_GetWindowSize(TheSDL3Window, &w, &h); }
bool devWindowMinimize() { return SDL_MinimizeWindow(TheSDL3Window); }
bool devWindowRestore() { return SDL_RestoreWindow(TheSDL3Window) && SDL_ShowWindow(TheSDL3Window); }
bool devWindowHide() { return SDL_HideWindow(TheSDL3Window); }
bool devWindowShow() { return SDL_ShowWindow(TheSDL3Window); }
bool devMouseMove(float x, float y)
{
	SDL_Event e;
	SDL_zero(e);
	e.type = SDL_EVENT_MOUSE_MOTION;
	e.motion.timestamp = SDL_GetTicksNS();
	e.motion.windowID = SDL_GetWindowID(TheSDL3Window);
	e.motion.x = x;
	e.motion.y = y;
	return SDL_PushEvent(&e);
}
bool devMouseButton(float x, float y, bool right, bool up)
{
	SDL_Event e;
	SDL_zero(e);
	e.type = up ? SDL_EVENT_MOUSE_BUTTON_UP : SDL_EVENT_MOUSE_BUTTON_DOWN;
	e.button.timestamp = SDL_GetTicksNS();
	e.button.windowID = SDL_GetWindowID(TheSDL3Window);
	e.button.button = right ? SDL_BUTTON_RIGHT : SDL_BUTTON_LEFT;
	e.button.down = !up;
	e.button.clicks = 1;
	e.button.x = x;
	e.button.y = y;
	return SDL_PushEvent(&e);
}
int devKeyCode(const std::string &name) { return (int)SDL_GetScancodeFromName(name.c_str()); }	// 0 = unknown
bool devKey(int code, bool up)
{
	SDL_Event e;
	SDL_zero(e);
	e.type = up ? SDL_EVENT_KEY_UP : SDL_EVENT_KEY_DOWN;
	e.key.timestamp = SDL_GetTicksNS();
	e.key.windowID = TheSDL3Window ? SDL_GetWindowID(TheSDL3Window) : 0;
	e.key.scancode = (SDL_Scancode)code;
	e.key.down = !up;
	return SDL_PushEvent(&e);
}
#elif defined(_WIN32)
bool devHasWindow() { return ApplicationHWnd != nullptr; }
bool devWindowSize(int &w, int &h)
{
	RECT r;
	if (ApplicationHWnd == nullptr || !GetClientRect(ApplicationHWnd, &r))
		return false;
	w = r.right;
	h = r.bottom;
	return true;
}
// ShowWindow returns the previous visibility, not success.
bool devWindowMinimize() { ShowWindow(ApplicationHWnd, SW_MINIMIZE); return true; }
bool devWindowRestore() { ShowWindow(ApplicationHWnd, SW_RESTORE); return true; }
bool devWindowHide() { ShowWindow(ApplicationHWnd, SW_HIDE); return true; }
bool devWindowShow() { ShowWindow(ApplicationHWnd, SW_SHOW); return true; }
bool devMouseMove(float x, float y)
{
	return PostMessageA(ApplicationHWnd, WM_MOUSEMOVE, 0, MAKELPARAM((int)x, (int)y)) != 0;
}
bool devMouseButton(float x, float y, bool right, bool up)
{
	const UINT msg = right ? (up ? WM_RBUTTONUP : WM_RBUTTONDOWN) : (up ? WM_LBUTTONUP : WM_LBUTTONDOWN);
	return PostMessageA(ApplicationHWnd, msg, up ? 0 : (right ? MK_RBUTTON : MK_LBUTTON), MAKELPARAM((int)x, (int)y)) != 0;
}
int devKeyCode(const std::string &name)	// the SDL key names the scripts use -> set 1 scan code, 0 = unknown
{
	UINT vk = 0;
	if (name.size() == 1)
		vk = (UINT)toupper((unsigned char)name[0]);
	else if (name.size() <= 3 && (name[0] == 'F' || name[0] == 'f') && atoi(name.c_str() + 1) >= 1 && atoi(name.c_str() + 1) <= 12)
		vk = VK_F1 + atoi(name.c_str() + 1) - 1;
	else if (name == "Left Shift") vk = VK_LSHIFT;
	else if (name == "Left Ctrl") vk = VK_LCONTROL;
	else if (name == "Left Alt") vk = VK_LMENU;
	else if (name == "Escape") vk = VK_ESCAPE;
	else if (name == "Return") vk = VK_RETURN;
	else if (name == "Space") vk = VK_SPACE;
	else if (name == "Tab") vk = VK_TAB;
	return vk != 0 ? (int)MapVirtualKeyA(vk, MAPVK_VK_TO_VSC) : 0;
}
bool devKey(int code, bool up)
{
	INPUT in = {};
	in.type = INPUT_KEYBOARD;
	in.ki.wScan = (WORD)code;
	in.ki.dwFlags = KEYEVENTF_SCANCODE | (up ? KEYEVENTF_KEYUP : 0);
	return SendInput(1, &in, sizeof(in)) == 1;
}
#else
bool devHasWindow() { return false; }
bool devWindowSize(int &, int &) { return false; }
bool devWindowMinimize() { return false; }
bool devWindowRestore() { return false; }
bool devWindowHide() { return false; }
bool devWindowShow() { return false; }
bool devMouseMove(float, float) { return false; }
bool devMouseButton(float, float, bool, bool) { return false; }
int devKeyCode(const std::string &) { return 0; }
bool devKey(int, bool) { return false; }
#endif
}

namespace
{
struct DevCmd
{
	std::string id;
	std::vector<std::string> args;	// args[0] = command
};

enum BusyKind { BUSY_NONE, BUSY_UNTIL, BUSY_WAIT, BUSY_STATS, BUSY_MOTION, BUSY_CATCH };	// GeneralsX @feature dhaap 17/12/2026 BUSY_CATCH: ModernProjectiles checks	// GeneralsX @feature dhaap 11/12/2026 BUSY_MOTION: ModernMotion check

bool s_init = false;
std::string s_dir;		// <UserData>/gxdev/
long long s_offset = 0;	// bytes of cmd.txt already consumed
unsigned s_autoId = 0;
unsigned s_frame = 0;
int s_settle = 6;		// rendered frames between a state change and the next shot
int s_cameraSettle = 90;	// the tactical camera eases toward a new point / zoom over ~1 s
int s_needSettle = 0;	// settle the pending change needs
int s_sinceChange = 1000;
bool s_readySent = false;
int s_inGameFrames = 0;
std::deque<DevCmd> s_queue;
BusyKind s_busy = BUSY_NONE;
Int s_catchKind = 0, s_catchAge = 8;	// GeneralsX @feature dhaap 17/12/2026 ModernProjectiles "catch"
std::string s_busyId;
int s_busyFrames = 0;
std::vector<double> s_statsMs;
double s_statsDx[6] = {}, s_statsDx0[6] = {};
double s_statsSeconds = 0.0, s_statsElapsedMs = 0.0;
double s_statsCpu0[GXFS_COUNT] = {};	// GeneralsX @perf dhaap 27/12/2026 sums of DX8FrameStatistics over the stats window
std::vector<std::string> s_statsFx;	// GeneralsX @bugfix dhaap 25/12/2026 "stats <frames> [FXList ...]": played from frame 30 on, one every 6 frames (the queue waits while stats run, so an "fx" sent meanwhile was never measured)
// GeneralsX @feature dhaap 11/12/2026 ModernMotion check: per rendered frame, frame time and drawn position of the spawned object
struct MotionSample { double ms; float x, y, z, phase; unsigned frame; float turret; };
std::vector<MotionSample> s_motion;
std::chrono::steady_clock::time_point s_lastFrame;

// Options whose state is built when the game / map loads: toggling them at run time would not take effect cleanly.
const char *const RestartOptions[] = { "ModernRenderer", "ModernMeshSmoothing", "ModernWind" };
// Options that own post-process render targets: their targets are dropped and recreated lazily after a toggle.
const char *const TargetOptions[] = { "ModernHDR", "ModernGBuffer", "ModernTAA", "ModernReflections", "ModernBloom" };

void appendLine(const std::string &file, const std::string &line)
{
	FILE *f = fopen((s_dir + file).c_str(), "a");
	if (f)
	{
		fprintf(f, "%s\n", line.c_str());
		fclose(f);
	}
}

void ack(const std::string &id, const std::string &result)
{
	appendLine("ack.txt", id + " " + result);
	fprintf(stderr, "[GXDEV] %s %s\n", id.c_str(), result.c_str());
	fflush(stderr);
}

long long fileSize(const std::string &path)
{
	struct stat st;
	return stat(path.c_str(), &st) == 0 ? (long long)st.st_size : -1;
}

void stateChanged(int settle = -1)
{
	if (s_sinceChange >= s_needSettle)
		s_needSettle = 0;
	s_needSettle = std::max(s_needSettle - s_sinceChange, settle < 0 ? s_settle : settle);
	s_sinceChange = 0;
	if (TheW3DPostProcess)
		TheW3DPostProcess->resetTemporalDev();
}

bool inGame()
{
	return TheGameLogic != nullptr && TheGameLogic->isInGame() && !TheGameLogic->isInShellGame() && !TheGameLogic->isLoadingMap();
}

void init()
{
	s_init = true;
	s_dir = TheGlobalData->getPath_UserData().str();
	s_dir += "gxdev/";
	// GeneralsX @feature dhaap 09/12/2026 GX_DEV_DIR=<dir> gives each of two side-by-side instances its own command
	// files (gxdev.sh reads the same variable)
	if (const char *devDir = getenv("GX_DEV_DIR"))
	{
		if (devDir[0] != '\0')
		{
			s_dir = devDir;
			if (s_dir.back() != '/')
				s_dir += '/';
		}
	}
	std::error_code ec;
	std::filesystem::create_directories(GX_Fs_Path(s_dir + "shots"), ec);
	std::filesystem::create_directories(GX_Fs_Path(s_dir + "shaders"), ec);
	GXDevShaders::Set_Dir((s_dir + "shaders/").c_str());
	const long long size = fileSize(s_dir + "cmd.txt");
	s_offset = size > 0 ? size : 0;	// commands written before this run are stale
	const char *settle = getenv("GX_DEV_SETTLE");
	if (settle && atoi(settle) > 0)
		s_settle = atoi(settle);
	const char *camSettle = getenv("GX_DEV_CAMERA_SETTLE");
	if (camSettle && atoi(camSettle) > 0)
		s_cameraSettle = atoi(camSettle);
	s_lastFrame = std::chrono::steady_clock::now();
	fprintf(stderr, "[GXDEV] command file %scmd.txt (settle %d frames)\n", s_dir.c_str(), s_settle);
	fflush(stderr);
}

void pollFile()
{
	const std::string path = s_dir + "cmd.txt";
	const long long size = fileSize(path);
	if (size < s_offset)
		s_offset = 0;	// truncated / recreated by the driver
	if (size <= s_offset)
		return;
	FILE *f = fopen(path.c_str(), "rb");
	if (!f)
		return;
	fseek(f, (long)s_offset, SEEK_SET);
	std::string data((size_t)(size - s_offset), '\0');
	const size_t got = fread(&data[0], 1, data.size(), f);
	fclose(f);
	data.resize(got);
	const size_t lastNl = data.rfind('\n');
	if (lastNl == std::string::npos)
		return;	// partial line: wait for the rest
	s_offset += (long long)lastNl + 1;
	size_t pos = 0;
	while (pos <= lastNl)
	{
		const size_t nl = data.find('\n', pos);
		std::string line = data.substr(pos, nl - pos);
		pos = nl + 1;
		DevCmd cmd;
		char *save = nullptr;
		std::vector<char> buf(line.begin(), line.end());
		buf.push_back('\0');
		for (char *tok = strtok_r(buf.data(), " \t\r", &save); tok; tok = strtok_r(nullptr, " \t\r", &save))
			cmd.args.push_back(tok);
		if (cmd.args.empty() || cmd.args[0][0] == '#')
			continue;
		// "<id> <command> ..." when the first token is a number, else ids are assigned in order
		if (cmd.args.size() > 1 && strspn(cmd.args[0].c_str(), "0123456789") == cmd.args[0].size())
		{
			cmd.id = cmd.args[0];
			cmd.args.erase(cmd.args.begin());
		}
		else
			cmd.id = "c" + std::to_string(++s_autoId);
		s_queue.push_back(cmd);
	}
}

bool onOff(const std::string &v, Bool &out)
{
	if (v == "on" || v == "1" || v == "yes") { out = TRUE; return true; }
	if (v == "off" || v == "0" || v == "no") { out = FALSE; return true; }
	return false;
}

std::string cmdOption(const DevCmd &c)
{
	if (c.args.size() < 2)
		return "error: usage option <ModernKey> [on|off]";
	const std::string &key = c.args[1];
	if (key.compare(0, 6, "Modern") != 0)
		return "error: only Modern* keys";
	const FieldParse *field = nullptr;
	for (const FieldParse *p = GlobalData::getFieldParseTable(); p->token != nullptr; ++p)
		if (strcmp(p->token, key.c_str()) == 0) { field = p; break; }
	// GeneralsX @feature dhaap 10/12/2026 ModernWeather: Int mode keys (on = 2, off = 0, or a number)
	if (field != nullptr && field->parse == (INIFieldParseProc)INI::parseInt)
	{
		Int *iv = (Int *)((char *)TheWritableGlobalData + field->offset);
		const int wasI = *iv;
		if (c.args.size() < 3)
			return "ok " + key + "=" + std::to_string(wasI);
		const std::string &v = c.args[2];
		*iv = (v == "on") ? 2 : (v == "off") ? 0 : atoi(v.c_str());
		stateChanged();
		return "ok " + key + "=" + std::to_string(*iv) + " (was " + std::to_string(wasI) + ")";
	}
	if (field == nullptr || field->parse != (INIFieldParseProc)INI::parseBool)
		return "error: unknown Modern* bool key " + key;
	Bool *value = (Bool *)((char *)TheWritableGlobalData + field->offset);
	const std::string was = *value ? "on" : "off";
	if (c.args.size() < 3)
		return "ok " + key + "=" + was;
	Bool want = FALSE;
	if (!onOff(c.args[2], want))
		return "error: usage option <ModernKey> on|off";
	if ((*value != FALSE) == (want != FALSE))
		return "ok " + key + "=" + c.args[2] + " (unchanged)";
	for (const char *r : RestartOptions)
		if (key == r)
			return "error: restart required (" + key + " is built at load time)";
	*value = want;
	for (const char *t : TargetOptions)
		if (key == t && TheW3DPostProcess)
			TheW3DPostProcess->releaseResources();
	stateChanged();
	return "ok " + key + "=" + (want ? "on" : "off") + " (was " + was + ")";
}

// GeneralsX @feature dhaap 11/12/2026 ModernMotion check. Smooth motion = the drawn position advances every rendered frame
// by about speed * frame time. Steps at 30 Hz show as frames with no movement ("still") followed by a big jump, i.e.
// a high coefficient of variation of the per-frame speed. Writes motion.csv (ms, x, y, z, step, phase, frame, turret) next to ack.txt.
std::string cmdMotionResult()
{
	FILE *f = fopen((s_dir + "motion.csv").c_str(), "w");
	if (f)
		fprintf(f, "ms,x,y,z,step,phase,frame,turret\n");
	std::vector<double> speed;	// world units per second, only while the unit moves
	int still = 0, steps = 0;
	double sumStep = 0.0;
	for (size_t i = 0; i < s_motion.size(); ++i)
	{
		double step = 0.0;
		if (i > 0)
		{
			const double dx = s_motion[i].x - s_motion[i - 1].x, dy = s_motion[i].y - s_motion[i - 1].y, dz = s_motion[i].z - s_motion[i - 1].z;
			step = sqrt(dx * dx + dy * dy + dz * dz);
			if (s_motion[i].ms > 0.0)
			{
				speed.push_back(step * 1000.0 / s_motion[i].ms);
				++steps;
				sumStep += step;
				if (step < 1.0e-3)
					++still;
			}
		}
		if (f)
			fprintf(f, "%.3f,%.3f,%.3f,%.3f,%.4f,%.3f,%u,%.4f\n", s_motion[i].ms, s_motion[i].x, s_motion[i].y, s_motion[i].z, step,
				s_motion[i].phase, s_motion[i].frame, s_motion[i].turret);
	}
	if (f)
		fclose(f);
	if (steps < 2 || sumStep <= 0.0)
		return "error: no motion sampled (spawn a unit and move it first)";
	double mean = 0.0, var = 0.0;
	for (double v : speed) mean += v;
	mean /= speed.size();
	for (double v : speed) var += (v - mean) * (v - mean);
	var /= speed.size();
	char buf[240];
	snprintf(buf, sizeof(buf), "ok frames %d still %.1f %% speed %.1f u/s speedCV %.3f meanStep %.3f u",
		steps, 100.0 * still / steps, mean, mean > 0.0 ? sqrt(var) / mean : 0.0, sumStep / steps);
	return buf;
}

std::string cmdStatsResult()
{
	std::vector<double> v = s_statsMs;
	std::sort(v.begin(), v.end());
	double sum = 0.0;
	for (double d : v) sum += d;
	const double avg = v.empty() ? 0.0 : sum / v.size();
	const double p95 = v.empty() ? 0.0 : v[std::min(v.size() - 1, (size_t)(v.size() * 0.95))];
	const double mx = v.empty() ? 0.0 : v.back();
	char buf[200];
	const double med = v.empty() ? 0.0 : v[v.size() / 2];
	snprintf(buf, sizeof(buf), "ok frames %d avg %.2f ms p95 %.2f ms max %.2f ms fps %.1f median %.2f ms maxAt %d", (int)v.size(), avg, p95, mx,
		avg > 0.0 ? 1000.0 / avg : 0.0, med, v.empty() ? -1 : (int)(std::max_element(s_statsMs.begin(), s_statsMs.end()) - s_statsMs.begin()));
	// GeneralsX @perf dhaap 27/12/2026 p99 + per-frame means of the DX8Wrapper counters (draws through DX8Wrapper only:
	// passes that call the device directly are not counted)
	const double p99 = v.empty() ? 0.0 : v[std::min(v.size() - 1, (size_t)(v.size() * 0.99))];
	const double n = v.size() < 2 ? 1.0 : (double)(v.size() - 1);
	char more[200];
	snprintf(more, sizeof(more), " p99 %.2f ms draws %.0f tex %.0f rs %.0f tss %.0f mtx %.0f vb %.0f", p99, s_statsDx[0] / n, s_statsDx[1] / n,
		s_statsDx[2] / n, s_statsDx[3] / n, s_statsDx[4] / n, s_statsDx[5] / n);
	std::string out = std::string(buf) + more;
	if (GXFrameStats::Enabled())	// GX_FRAMESTATS=<seconds> set: CPU ms per frame of each section over the window
	{
		out += " cpu";
		for (int i = 0; i < GXFS_COUNT; ++i)
		{
			snprintf(more, sizeof(more), " %s %.2f", GXFrameStats::Name((GXFrameSection)i), (GXFrameStats::Total((GXFrameSection)i) - s_statsCpu0[i]) / n);
			out += more;
		}
	}
	return out;
}

// Runs one command. Returns false when it has to wait (shot before the scene settled): it stays queued.
bool execute(const DevCmd &c)
{
	const std::string &op = c.args[0];
	if (op == "ping" || op == "status")
	{
		char buf[160];
		snprintf(buf, sizeof(buf), "ok ingame=%d frozen=%d frame=%u logic=%u", inGame() ? 1 : 0,
			GXDevShaders::Is_Frozen() ? 1 : 0, s_frame, TheGameLogic ? TheGameLogic->getFrame() : 0u);
		ack(c.id, buf);
		return true;
	}
	// GeneralsX @feature dhaap 12/12/2026 menu Menus/<name>.wnd: push a shell menu (menu checks without clicking)
	if (op == "menu")
	{
		if (c.args.size() < 2 || TheShell == nullptr)
			ack(c.id, "error: usage menu Menus/<name>.wnd");
		else
		{
			TheShell->push(c.args[1].c_str());
			ack(c.id, "ok pushed " + c.args[1]);
		}
		return true;
	}
	// GeneralsX @feature dhaap 17/12/2026 weather <0-4>: select an entry of the match setup weather combo (as a click would)
	if (op == "weather")
	{
		GameWindow *combo = TheWindowManager ? TheWindowManager->winGetWindowFromId(nullptr,
			TheNameKeyGenerator->nameToKey("GeneralsXWeatherCombo.wnd:ComboBoxWeather")) : nullptr;
		if (c.args.size() < 2 || combo == nullptr)
			ack(c.id, "error: usage weather <0-4> (needs a setup screen with the weather combo)");
		else
		{
			GadgetComboBoxSetSelectedPos(combo, atoi(c.args[1].c_str()));
			ack(c.id, "ok weather " + c.args[1]);
		}
		return true;
	}
	if (op == "shot")
	{
		if (s_sinceChange < s_needSettle)
			return false;
		std::string name = c.args.size() > 1 ? c.args[1] : "shot" + std::to_string(s_frame);
		if (name.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_-.") != std::string::npos)
		{
			ack(c.id, "error: shot name may use A-Z a-z 0-9 _ - . only");
			return true;
		}
		const bool jpg = name.size() > 4 && name.compare(name.size() - 4, 4, ".jpg") == 0;
		if (!jpg && !(name.size() > 4 && name.compare(name.size() - 4, 4, ".png") == 0))
			name += ".png";
		const std::string path = s_dir + "shots/" + name;
		const bool ok = W3D_TakeScreenshotToFile(path.c_str(), jpg ? SCREENSHOT_JPEG : SCREENSHOT_PNG, 95);
		ack(c.id, ok ? "ok " + path : "error: screenshot failed " + path);
		return true;
	}
	// GeneralsX @feature dhaap 17/12/2026 ModernProjectiles checks: "catch missile|shell|projectile [age] [timeout]" waits until a
	// decorated projectile of that kind has been in view near the screen centre for <age> render frames, then freezes (as
	// "freeze on") and acks "ok caught"; "error: timeout" after <timeout> frames (default 1800). Needs ModernProjectiles on.
	if (op == "catch")
	{
		const std::string k = c.args.size() > 1 ? c.args[1] : "projectile";
		s_catchKind = (k == "missile") ? 1 : (k == "shell") ? 2 : (k == "muzzle") ? 3 : (k == "impact") ? 4 : (k == "fx") ? 5 : (k == "spawned") ? 6 : 0;	// spawned: the dev-attack unit's missile, logic frames since ignition	// muzzle / impact: frames since the last artillery shot / hit
		s_catchAge = c.args.size() > 2 ? std::max(1, atoi(c.args[2].c_str())) : 8;
		// GeneralsX @feature dhaap 24/12/2026 dev: a catch from a frozen frame runs the game on itself (a separate "freeze off"
		// let several frames pass before the catch arrived)
		if (GXDevShaders::Frozen && c.args.size() > 1 && (c.args[1] == "impact" || c.args[1] == "fx" || c.args[1] == "spawned"))
		{
			TheGameLogic->setGamePaused(FALSE, TRUE, TRUE);
			GXDevShaders::Frozen = false;
			stateChanged();
		}
		s_busy = BUSY_CATCH;
		s_busyId = c.id;
		s_busyFrames = c.args.size() > 3 ? std::max(1, atoi(c.args[3].c_str())) : 1800;
		return true;
	}
	// GeneralsX @feature dhaap 25/12/2026 GraphicsMaster check: "until <logic frame>" freezes on that frame, so two runs compare the same moment
	if (op == "until")
	{
		s_busy = BUSY_UNTIL;
		s_busyId = c.id;
		s_busyFrames = c.args.size() > 1 ? atoi(c.args[1].c_str()) : 0;
		return true;
	}
	if (op == "wait")
	{
		s_busy = BUSY_WAIT;
		s_busyId = c.id;
		s_busyFrames = c.args.size() > 1 ? std::max(1, atoi(c.args[1].c_str())) : 1;
		return true;
	}
	// GeneralsX @feature dhaap 11/12/2026 ModernMotion check: "motion [frames]" samples the spawned object's drawn position
	if (op == "motion")
	{
		s_busy = BUSY_MOTION;
		s_busyId = c.id;
		s_busyFrames = c.args.size() > 1 ? std::max(2, atoi(c.args[1].c_str())) : 240;
		s_motion.clear();
		return true;
	}
	if (op == "stats")
	{
		s_busy = BUSY_STATS;
		s_busyId = c.id;
		s_busyFrames = c.args.size() > 1 ? std::max(1, atoi(c.args[1].c_str())) : 120;
		s_statsMs.clear();
		std::fill(s_statsDx, s_statsDx + 6, 0.0);
		// GeneralsX @perf dhaap 27/12/2026 "stats 10s": a window of real time (the same stretch of logic at any frame rate)
		s_statsSeconds = (c.args.size() > 1 && !c.args[1].empty() && c.args[1].back() == 's') ? atof(c.args[1].c_str()) : 0.0;
		s_statsElapsedMs = 0.0;
		s_statsFx.assign(c.args.size() > 2 ? c.args.begin() + 2 : c.args.end(), c.args.end());
		return true;
	}
	// GeneralsX @feature dhaap 10/12/2026 GXDevControl: lift the render fps cap so frame-time A/B measures real cost, not vsync quantisation
	if (op == "fpslimit")
	{
		if (c.args.size() > 1 && TheFramePacer)
			TheFramePacer->enableFramesPerSecondLimit(c.args[1] != "off" && c.args[1] != "0");
		ack(c.id, std::string("ok fpslimit=") + (TheFramePacer && TheFramePacer->isActualFramesPerSecondLimitEnabled() ? "on" : "off"));
		return true;
	}
	// GeneralsX @feature dhaap 24/12/2026 GraphicsMaster: gfx classic|modern|toggle|click (no argument: query)
	if (op == "gfx")
	{
		if (c.args.size() >= 2)
		{
			if (c.args[1] == "classic") GraphicsMaster::setClassic(TRUE);
			else if (c.args[1] == "modern") GraphicsMaster::setClassic(FALSE);
			else if (c.args[1] == "toggle") GraphicsMaster::toggle();
			else if (c.args[1] == "click")	// what a click on the HUD button sends
			{
				GameWindow *b = TheWindowManager ? TheWindowManager->winGetWindowFromId(nullptr, TheNameKeyGenerator->nameToKey("GeneralsXGraphicsToggle:Button")) : nullptr;
				if (b == nullptr || b->winIsHidden() || b->winGetParent() == nullptr) { ack(c.id, "error: no visible HUD button"); return true; }
				TheWindowManager->winSendSystemMsg(b->winGetParent(), GBM_SELECTED, (WindowMsgData)b, 0);
			}
			else { ack(c.id, "error: usage gfx classic|modern|toggle|click"); return true; }
			stateChanged();
		}
		ack(c.id, std::string("ok gfx=") + (GraphicsMaster::isClassic() ? "classic" : "modern"));
		return true;
	}
	// GeneralsX @feature dhaap 25/12/2026 refined terrain tiles that do not match the coarse mesh (missing ground after a switch)
	if (op == "terrain")
	{
		Int tiles = 0;
		const Int stale = HeightMap_DevStaleRefinedTiles(&tiles);
		ack(c.id, std::string(stale > 0 ? "error: stale=" : "ok stale=") + std::to_string(stale) + " tiles=" + std::to_string(tiles));
		return true;
	}
	if (op == "option")
	{
		ack(c.id, cmdOption(c));
		return true;
	}
	// GeneralsX @feature dhaap 09/12/2026 ModernReadability rim variant selector
	if (op == "rim")
	{
		if (c.args.size() > 1)
		{
			W3DPostProcess_SetRimVariant(atoi(c.args[1].c_str()));
			stateChanged();
		}
		ack(c.id, "ok rim=" + std::to_string(W3DPostProcess_GetRimVariant()));
		return true;
	}
	if (op == "reloadshaders")
	{
		char msg[2048];
		const int changed = GXDevShaders::Reload(msg, sizeof(msg));
		if (changed > 0 && TheW3DPostProcess)
			TheW3DPostProcess->reloadShadersDev();
		if (changed > 0)
			stateChanged();
		ack(c.id, msg);
		return true;
	}
	// GeneralsX @feature dhaap 08/12/2026 GXDevControl: keep the test window out of the way (only this process's own window)
	if (op == "window")
	{
		const std::string mode = c.args.size() > 1 ? c.args[1] : std::string();
		bool ok = devHasWindow();
		if (ok && mode == "minimize") ok = devWindowMinimize();
		else if (ok && mode == "restore") ok = devWindowRestore();
		else if (ok && mode == "hide") ok = devWindowHide();
		else if (ok && mode == "show") ok = devWindowShow();
		else if (ok) { ack(c.id, "error: window minimize|restore|hide|show"); return true; }
		ack(c.id, ok ? "ok window " + mode : std::string("error: window change failed"));
		return true;
	}
	if (op == "quit")
	{
		ack(c.id, "ok quitting");
		if (TheGameEngine)
			TheGameEngine->setQuitting(TRUE);
		return true;
	}
	// GeneralsX @feature dhaap 27/12/2026 mouse / key work in the shell too (main menu and its windows), so they come before
	// the "needs a running game" check
	// GeneralsX @feature dhaap 25/12/2026 HUD checks through the game's own input path (SDL event queue -> SDL3Mouse / SDL3Keyboard ->
	// message stream -> window manager): "mouse move|down|up|click|rclick x y" in game pixels, "key <SDL key name> [down|up]"
	if (op == "mouse")
	{
		int winW = 0, winH = 0;
		if (c.args.size() < 4 || !devWindowSize(winW, winH))
		{
			ack(c.id, "error: usage mouse move|down|up|click|rclick x y");
			return true;
		}
		const std::string &what = c.args[1];
		const float x = ((float)atof(c.args[2].c_str()) + 0.5f) * winW / TheDisplay->getWidth();
		const float y = ((float)atof(c.args[3].c_str()) + 0.5f) * winH / TheDisplay->getHeight();
		bool ok = devMouseMove(x, y);
		for (int up = 0; up < 2; ++up)
		{
			if (what == "move" || (what == "down" && up) || (what == "up" && !up))
				continue;
			ok = devMouseButton(x, y, what == "rclick", up != 0) && ok;
		}
		ack(c.id, ok ? "ok" : "error: event refused");
		return true;
	}
	if (op == "key")
	{
		std::string keyName = c.args.size() > 1 ? c.args[1] : "";
		std::replace(keyName.begin(), keyName.end(), '_', ' ');
		const int code = devKeyCode(keyName);
		bool ok = code != 0;
		// "down" and "up" apart: the keyboard code reads modifier keys once per frame
		const std::string half = c.args.size() > 2 ? c.args[2] : "";
		for (int up = 0; up < 2 && ok; ++up)
		{
			if ((half == "down" && up) || (half == "up" && !up))
				continue;
			ok = devKey(code, up != 0);
		}
		ack(c.id, ok ? "ok" : "error: usage key <SDL key name> [down|up]");
		return true;
	}
	// the rest needs a running game
	if (!inGame())
	{
		ack(c.id, "error: not in game");
		return true;
	}
	// "ui [window name ...]": screen rects (x,y,w,h), hidden / enabled state and the selection count
	if (op == "hudart")	// ModernHUD: textures drawn, being made, failed
	{
		ack(c.id, W3DHudArt::status());
		return true;
	}
	if (op == "ui")
	{
		std::string out = "ok display=" + std::to_string(TheDisplay->getWidth()) + "x" + std::to_string(TheDisplay->getHeight())
			+ " selected=" + std::to_string(TheInGameUI->getSelectCount()) + " gfx=" + (GraphicsMaster::isClassic() ? "classic" : "modern");
		std::vector<std::string> names(c.args.begin() + 1, c.args.end());
		if (names.empty())
			names = { "GeneralsXGraphicsToggle:Button", "ControlBar.wnd:MoneyDisplay", "ControlBar.wnd:PowerWindow", "ControlBar.wnd:ButtonLarge", "ControlBar.wnd:ButtonGeneral", "ControlBar.wnd:WinUAttack", "ControlBar.wnd:LeftHUD" };
		for (const std::string &name : names)
		{
			GameWindow *w = TheWindowManager->winGetWindowFromId(nullptr, TheNameKeyGenerator->nameToKey(name.c_str()));
			out += " " + name.substr(name.find(':') + 1) + "=";
			if (w == nullptr) { out += "none"; continue; }
			Int x, y, sx, sy;
			w->winGetScreenPosition(&x, &y);
			w->winGetSize(&sx, &sy);
			Bool hidden = FALSE;
			for (GameWindow *p = w; p != nullptr; p = p->winGetParent())
				hidden = hidden || p->winIsHidden();
			out += std::to_string(x) + "," + std::to_string(y) + "," + std::to_string(sx) + "," + std::to_string(sy)
				+ (hidden ? ",hidden" : "") + (BitIsSet(w->winGetStatus(), WIN_STATUS_ENABLED) ? "" : ",disabled")
				+ (BitIsSet(w->winGetInstanceData()->getState(), WIN_STATE_HILITED) ? ",hover" : "")
				+ (BitIsSet(w->winGetInstanceData()->getState(), WIN_STATE_SELECTED) ? ",pressed" : "");
		}
		// the window that would get a click where the mouse is
		GameWindow *under = TheMouse ? TheWindowManager->getWindowUnderCursor(TheMouse->getMouseStatus()->pos.x, TheMouse->getMouseStatus()->pos.y) : nullptr;
		out += std::string(" under=") + (under ? TheNameKeyGenerator->keyToName((NameKeyType)under->winGetWindowId()).str() : "world");
		ack(c.id, out);
		return true;
	}
	if (op == "camera")
	{
		if (c.args.size() == 2 && c.args[1] == "off")	// GeneralsX @feature dhaap 27/12/2026 ModernMotionBlur checks: hand the camera back to the input
		{
			W3DDisplay_DevReleaseCamera();
			ack(c.id, "ok");
			return true;
		}
		if (c.args.size() < 3)
		{
			ack(c.id, "error: usage camera fx fy [zoom] [pitch yaw]");
			return true;
		}
		const Real fx = (Real)atof(c.args[1].c_str());
		const Real fy = (Real)atof(c.args[2].c_str());
		const Real zoom = c.args.size() > 3 ? (Real)atof(c.args[3].c_str()) : 0.0f;
		const Bool hasPitch = c.args.size() > 4;
		const Real pitch = hasPitch ? (Real)atof(c.args[4].c_str()) : 0.0f;
		const Real yaw = c.args.size() > 5 ? (Real)atof(c.args[5].c_str()) : -1000.0f;
		W3DDisplay_DevSetCamera(fx, fy, zoom, hasPitch, pitch, yaw);
		stateChanged(s_cameraSettle);
		ack(c.id, "ok");
		return true;
	}
	// GeneralsX @feature dhaap 27/12/2026 ModernMotionBlur checks: campan dfx dfy [yaw deg/s] [zoom/s] keeps the "camera" point moving (map fractions per
	// second), rotating and zooming at a steady rate; "campan 0 0" stops. No settle: shots are meant to be taken mid-motion.
	if (op == "campan")
	{
		if (c.args.size() < 3)
		{
			ack(c.id, "error: usage campan dfx dfy [yawDegPerSec] [zoomPerSec]");
			return true;
		}
		const Bool ok = W3DDisplay_DevSetCameraPan((Real)atof(c.args[1].c_str()), (Real)atof(c.args[2].c_str()),
			c.args.size() > 3 ? (Real)atof(c.args[3].c_str()) : 0.0f, c.args.size() > 4 ? (Real)atof(c.args[4].c_str()) : 0.0f);
		ack(c.id, ok ? "ok" : "error: send a camera command first");
		return true;
	}
	if (op == "follow")
	{
		const bool ok = c.args.size() > 1 && W3DDisplay_DevSetFollow(c.args[1].c_str());
		if (ok)
			stateChanged(s_cameraSettle);
		ack(c.id, ok ? "ok" : "error: usage follow vehicle|infantry|unit|structure|tree|moving|mine|spawned|projectile|missile|shell|off");
		return true;
	}
	if (op == "freeze")
	{
		Bool on = FALSE;
		if (c.args.size() < 2 || !onOff(c.args[1], on))
		{
			ack(c.id, "error: usage freeze on|off");
			return true;
		}
		TheGameLogic->setGamePaused(on, TRUE, TRUE);	// input paused too: edge scrolling would nudge the camera between shots
		GXDevShaders::Frozen = on != FALSE;
		stateChanged();
		ack(c.id, on ? "ok frozen" : "ok running");
		return true;
	}
	// GeneralsX @feature dhaap 08/12/2026 ModernShroud test aid
	if (op == "shroud")
	{
		const Real fx = c.args.size() > 2 ? (Real)atof(c.args[2].c_str()) : 0.5f;
		const Real fy = c.args.size() > 3 ? (Real)atof(c.args[3].c_str()) : 0.5f;
		const Real r = c.args.size() > 4 ? (Real)atof(c.args[4].c_str()) : 150.0f;
		const bool ok = c.args.size() > 1 && W3DDisplay_DevShroud(c.args[1].c_str(), fx, fy, r);
		if (ok)
			stateChanged();
		ack(c.id, ok ? "ok" : "error: usage shroud reset|unobserve|reveal|look fx fy r|unlook fx fy r");
		return true;
	}
	// GeneralsX @bugfix dhaap 09/12/2026 land mine visibility checks
	if (op == "spawn")
	{
		const bool ok = c.args.size() > 1 && W3DDisplay_DevSpawn(c.args[1].c_str(), c.args.size() > 2 ? atoi(c.args[2].c_str()) : -1,
			c.args.size() > 3 ? atoi(c.args[3].c_str()) : 1, c.args.size() > 4 ? (Real)atof(c.args[4].c_str()) : 40.0f);	// GeneralsX @perf dhaap 27/12/2026 [count] [spacing]
		if (ok)
			stateChanged();
		ack(c.id, ok ? "ok" : "error: unknown thing, player or no terrain under the screen centre");
		return true;
	}
	// GeneralsX @feature dhaap 10/12/2026 ModernWater2 wake checks
	// GeneralsX @feature dhaap 18/12/2026 ModernProjectiles checks: "attack fx fy": the last spawned unit fires at that ground point
	if (op == "attack")
	{
		const bool ok = c.args.size() > 2 && W3DDisplay_DevAttackSpawned((Real)atof(c.args[1].c_str()), (Real)atof(c.args[2].c_str()),
			c.args.size() > 3 ? (c.args[3] == "anthrax" ? 2 : (c.args[3] == "secondary" ? 1 : 0)) : 0);	// [secondary|anthrax]
		ack(c.id, ok ? "ok" : "error: usage attack fx fy (needs a living unit from spawn)");
		return true;
	}
	// GeneralsX @bugfix dhaap 25/12/2026 heroic red: "promote [0-3]" (default 3 = heroic)
	if (op == "promote")
	{
		const bool ok = W3DDisplay_DevPromoteSpawned(c.args.size() > 1 ? atoi(c.args[1].c_str()) : 3);
		ack(c.id, ok ? "ok" : "error: usage promote [0-3] (needs a trainable object from spawn)");
		return true;
	}
	// GeneralsX @feature dhaap 26/12/2026 dev: "power <SpecialPower> fx fy", e.g. SuperweaponNeutronMissile from a spawned silo
	if (op == "power")
	{
		const bool ok = c.args.size() > 3 && W3DDisplay_DevPowerSpawned(c.args[1].c_str(), (Real)atof(c.args[2].c_str()), (Real)atof(c.args[3].c_str()));
		ack(c.id, ok ? "ok" : "error: usage power <SpecialPower> fx fy (needs a spawned object that has it)");
		return true;
	}
	// GeneralsX @feature dhaap 28/12/2026 savegame <file.sav>: only into a worker slot's own save folder, never the player's
	if (op == "savegame")
	{
		const bool ok = c.args.size() > 1 && getenv("GX_SAVE_DIR") != nullptr && TheGameState != nullptr &&
			TheGameState->saveGame(AsciiString(c.args[1].c_str()), UnicodeString(L"dev"), SAVE_FILE_TYPE_NORMAL).saveCode == SC_OK;
		ack(c.id, ok ? "ok" : "error: usage savegame <file.sav> (needs GX_SAVE_DIR, i.e. a worker slot)");
		return true;
	}
	if (op == "steer")
	{
		const bool ok = c.args.size() > 2 && W3DDisplay_DevSteerSpawned((Real)atof(c.args[1].c_str()), (Real)atof(c.args[2].c_str()));
		ack(c.id, ok ? "ok" : "error: usage steer fx fy (needs a running strike from power)");
		return true;
	}
	if (op == "move")
	{
		const bool ok = c.args.size() > 2 && W3DDisplay_DevMoveSpawned((Real)atof(c.args[1].c_str()), (Real)atof(c.args[2].c_str()));
		if (ok)
			stateChanged();
		ack(c.id, ok ? "ok" : "error: usage move fx fy (needs a living unit from spawn)");
		return true;
	}
	// GeneralsX @feature dhaap 11/12/2026 ModernDestruction checks
	if (op == "kill")
	{
		const bool ok = W3DDisplay_DevKillSpawned(c.args.size() > 1 ? (c.args[1] == "structure" ? 1 : (c.args[1] == "civilian" ? 2 : 0)) : 0);
		if (ok)
			stateChanged();
		ack(c.id, ok ? "ok" : "error: no living object from spawn (or structure near the screen centre)");
		return true;
	}
	// GeneralsX @feature dhaap 22/12/2026 hurt <fraction>: damage the last spawned object (ModernBuildingDamage checks)
	if (op == "fire")
	{
		const size_t n = c.args.size();
		const bool ok = n > 1 && W3DDisplay_DevFireAtSpawned(c.args[1].c_str(), n > 2 ? atoi(c.args[2].c_str()) : -1,
			n > 3 ? (Real)atof(c.args[3].c_str()) : 60.0f, n > 4 ? (Real)atof(c.args[4].c_str()) : 270.0f);
		ack(c.id, ok ? "ok" : "error: usage fire <Unit> [player] [distance] [angle] (needs a living object from spawn)");
		return true;
	}
	if (op == "despawn")
	{
		W3DDisplay_DevDespawn(c.args.size() > 1 && c.args[1] == "units");
		ack(c.id, "ok");
		return true;
	}
	if (op == "hit")
	{
		// GeneralsX @feature dhaap 27/12/2026 ModernVoxelDestruction: [count] hits at once (at most 4 are handled per frame and building, so send large counts in steps)
		const int count = c.args.size() > 2 ? std::min(64, std::max(1, atoi(c.args[2].c_str()))) : 1;
		bool ok = true;
		// GeneralsX @feature dhaap 27/12/2026 "hit <cls> <count> fx fy fz": the same spot every run (fractions of the bounding radius / height)
		Real at[3] = { 0.0f, 0.0f, 0.0f };
		const bool placed = c.args.size() > 5;
		for (int k = 0; placed && k < 3; ++k)
			at[k] = (Real)atof(c.args[3 + k].c_str());
		for (int k = 0; k < count && ok; ++k)
			ok = W3DDisplay_DevHitSpawned(c.args.size() > 1 ? atoi(c.args[1].c_str()) : 1, placed ? at : nullptr);
		if (ok)
			stateChanged();
		ack(c.id, ok ? "ok" : "error: usage hit <0 bullet|1 shell|2 artillery> [count] (needs a spawned object and ModernBuildingDamage on)");
		return true;
	}
	if (op == "voxel")	// GeneralsX @feature dhaap 27/12/2026 ModernVoxelDestruction: numbers of the carved buildings
	{
		W3DVoxelDestruction::Stats st;
		W3DVoxelDestruction::getStats(st);
		char buf[200];
		snprintf(buf, sizeof(buf), "ok buildings %d cells %d quads %d bytes %d carves %d fallen %d debris %d voxelise %.1f ms mesh %.1f ms", st.buildings, st.cells, st.quads,
			st.bytes, st.carves, st.fallen, st.debris, st.lastVoxelMs, st.lastBuildMs);
		ack(c.id, buf);
		return true;
	}
	if (op == "hurt")
	{
		const bool ok = c.args.size() > 1 && W3DDisplay_DevHurtSpawned((Real)atof(c.args[1].c_str()), c.args.size() > 2 && c.args[2] == "flame");
		if (ok)
			stateChanged();
		ack(c.id, ok ? "ok" : "error: usage hurt <fraction> [flame] (needs a living object from spawn)");
		return true;
	}
	if (op == "fx")
	{
		const bool ok = c.args.size() > 1 && W3DDisplay_DevPlayFx(c.args[1].c_str(), c.args.size() > 2 && c.args[2] == "unit", c.args.size() > 2 && c.args[2] == "air");	// GeneralsX @feature dhaap 24/12/2026 [unit|air]
		if (ok)
			stateChanged();
		ack(c.id, ok ? "ok" : "error: unknown FXList or no terrain under the screen centre");
		return true;
	}
	// GeneralsX @feature dhaap 27/12/2026 ModernEffekseer stage 1 (client-only, no game logic touched):
	//   efk play <name|path> [scale] [dx dy dz] [count] [spacing]   at the terrain under the screen centre (+ offset);
	//                                                               count > 1: a square grid, spacing world units apart
	//   efk at <name|path> <x> <y> <z> [scale]                      at a world position
	//   efk stop | efk status | efk hdr <value>                     (hdr: colour multiplier in the HDR scene, tuning)
	//   efk step <frames>                                           advances the effects by 1/60 s frames while frozen
	// <name> = Data/Effekseer/<name>.efkefc in the game data; ack "ok handle=H effects=N instances=M"
	if (op == "efk")
	{
		const std::string sub = c.args.size() > 1 ? c.args[1] : "status";
		char text[160];
		if (sub == "stop")
		{
			W3DEffekseer::stopAll();
			stateChanged();
			ack(c.id, "ok");
			return true;
		}
		if (sub == "hdr" && c.args.size() > 2 && atof(c.args[2].c_str()) > 0.0)
		{
			W3DEffekseer::devSetHdrIntensity((Real)atof(c.args[2].c_str()));
			stateChanged();
			ack(c.id, "ok");
			return true;
		}
		if (sub == "step" && c.args.size() > 2 && atof(c.args[2].c_str()) > 0.0)
		{
			W3DEffekseer::devAdvance((Real)atof(c.args[2].c_str()));
			stateChanged();
			snprintf(text, sizeof(text), "ok effects=%d instances=%d", (int)W3DEffekseer::effectCount(), (int)W3DEffekseer::instanceCount());
			ack(c.id, text);
			return true;
		}
		if (sub == "status")
		{
			snprintf(text, sizeof(text), "ok available=%d effects=%d instances=%d", W3DEffekseer::isAvailable() ? 1 : 0,
				(int)W3DEffekseer::effectCount(), (int)W3DEffekseer::instanceCount());
			ack(c.id, text);
			return true;
		}
		if ((sub == "play" || sub == "at") && c.args.size() > 2)
		{
			Coord3D pos;
			pos.x = pos.y = pos.z = 0.0f;
			Real scale = 1.0f;
			Int count = 1;
			Real spacing = 40.0f;
			if (sub == "at")
			{
				if (c.args.size() < 6)
				{
					ack(c.id, "error: usage efk at <name> <x> <y> <z> [scale]");
					return true;
				}
				pos.x = (Real)atof(c.args[3].c_str());
				pos.y = (Real)atof(c.args[4].c_str());
				pos.z = (Real)atof(c.args[5].c_str());
				if (c.args.size() > 6)
					scale = (Real)atof(c.args[6].c_str());
			}
			else
			{
				if (!W3DDisplay_DevCentreGround(&pos))
				{
					ack(c.id, "error: no terrain under the screen centre");
					return true;
				}
				if (c.args.size() > 3)
					scale = (Real)atof(c.args[3].c_str());
				if (c.args.size() > 6)
				{
					pos.x += (Real)atof(c.args[4].c_str());
					pos.y += (Real)atof(c.args[5].c_str());
					pos.z += (Real)atof(c.args[6].c_str());
				}
				if (c.args.size() > 7)
					count = std::max(1, std::min(400, atoi(c.args[7].c_str())));
				if (c.args.size() > 8)
					spacing = (Real)atof(c.args[8].c_str());
			}
			if (scale <= 0.0f)
				scale = 1.0f;
			Int side = 1;
			while (side * side < count)
				++side;
			Int handle = -1;
			for (Int i = 0; i < count; ++i)
			{
				Coord3D p = pos;
				p.x += ((Real)(i % side) - 0.5f * (Real)(side - 1)) * spacing;
				p.y += ((Real)(i / side) - 0.5f * (Real)(side - 1)) * spacing;
				handle = W3DEffekseer::play(c.args[2].c_str(), p, scale);
				if (handle < 0)
					break;
			}
			if (handle < 0)
			{
				ack(c.id, std::string("error: ") + W3DEffekseer::lastError());
				return true;
			}
			stateChanged();
			snprintf(text, sizeof(text), "ok handle=%d effects=%d at %.1f %.1f %.1f", (int)handle, (int)W3DEffekseer::effectCount(), pos.x, pos.y, pos.z);
			ack(c.id, text);
			return true;
		}
		ack(c.id, "error: usage efk play <name> [scale] [dx dy dz] [count] [spacing] | efk at <name> <x> <y> <z> [scale] | efk stop | efk status | efk step <frames> | efk hdr <value>");
		return true;
	}
	ack(c.id, "error: unknown command " + op);
	return true;
}
} // namespace

void W3DDevControl_Update()
{
	if (!GXDevShaders::Enabled() || TheGlobalData == nullptr)
		return;
	if (!s_init)
		init();
	++s_frame;
	++s_sinceChange;
	const std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now();
	const double frameMs = std::chrono::duration<double, std::milli>(now - s_lastFrame).count();
	s_lastFrame = now;

	s_inGameFrames = inGame() ? s_inGameFrames + 1 : 0;
	if (!s_readySent && s_inGameFrames > 30)	// a few frames into the match (map loaded, fade-in done)
	{
		s_readySent = true;
		// GeneralsX @feature dhaap 08/12/2026 GXDevControl: GX_HIDDEN=1 minimizes the test window once in game (default off)
		const char* hidden = getenv("GX_HIDDEN");
		if (hidden != nullptr && hidden[0] == '1' && devHasWindow())
			devWindowMinimize();
		ack("0", "ok ready");
	}

	if (s_busy == BUSY_UNTIL)
	{
		const Int frame = (Int)TheGameLogic->getFrame();
		if (frame >= s_busyFrames)
		{
			TheGameLogic->setGamePaused(TRUE, TRUE, TRUE);
			GXDevShaders::Frozen = true;
			stateChanged();
			char text[64];
			snprintf(text, sizeof(text), "ok frozen frame=%d", (int)frame);
			s_busy = BUSY_NONE;
			ack(s_busyId, text);
		}
	}
	else if (s_busy == BUSY_WAIT && --s_busyFrames <= 0)
	{
		s_busy = BUSY_NONE;
		ack(s_busyId, "ok");
	}
	else if (s_busy == BUSY_MOTION)
	{
		MotionSample m = { frameMs, 0.0f, 0.0f, 0.0f, 0.0f, 0u, 0.0f };
		Real x, y, z, phase, turret;
		UnsignedInt frame;
		if (W3DDisplay_DevSpawnedDrawnPos(x, y, z, phase, frame, turret))
		{
			m.x = x; m.y = y; m.z = z; m.phase = phase; m.frame = frame; m.turret = turret;
			s_motion.push_back(m);
		}
		if (--s_busyFrames <= 0)
		{
			s_busy = BUSY_NONE;
			ack(s_busyId, cmdMotionResult());
		}
	}
	else if (s_busy == BUSY_CATCH)	// GeneralsX @feature dhaap 17/12/2026 ModernProjectiles checks
	{
		const Int catchNow = W3DProjectileFX::devCentreAge(s_catchKind);
		if (catchNow >= s_catchAge && (s_catchKind < 3 || catchNow <= s_catchAge + 2))	// muzzle / impact: a fresh one, not an old event
		{
			Real px, py;
			if (W3DProjectileFX::devCentrePoint(s_catchKind, px, py))
				W3DDisplay_DevLookAtPoint(px, py);
			else
				W3DDisplay_DevFollowDrawable(W3DProjectileFX::devCentreID(s_catchKind));
			TheGameLogic->setGamePaused(TRUE, TRUE, TRUE);
			GXDevShaders::Frozen = true;
			stateChanged();
			s_busy = BUSY_NONE;
			ack(s_busyId, "ok caught");
		}
		else if (--s_busyFrames <= 0)
		{
			s_busy = BUSY_NONE;
			ack(s_busyId, "error: timeout");
		}
	}
	else if (s_busy == BUSY_STATS)
	{
		s_statsMs.push_back(frameMs);
		{
			const DX8FrameStatistics &fs = DX8Wrapper::Get_Total_Statistics();
			const double now6[6] = { (double)fs.draw_calls, (double)fs.texture_changes, (double)fs.render_state_changes,
				(double)fs.texture_stage_state_changes, (double)fs.matrix_changes, (double)fs.vertex_buffer_changes };
			if (s_statsMs.size() == 1)
			{
				std::copy(now6, now6 + 6, s_statsDx0);
				for (int i = 0; i < GXFS_COUNT; ++i)
					s_statsCpu0[i] = GXFrameStats::Total((GXFrameSection)i);
			}
			for (int i = 0; i < 6; ++i)
				s_statsDx[i] = now6[i] - s_statsDx0[i];
		}
		if (!s_statsFx.empty() && s_statsMs.size() >= 30 && s_statsMs.size() % 6 == 0)
		{
			W3DDisplay_DevPlayFx(s_statsFx.front().c_str(), FALSE, FALSE);
			s_statsFx.erase(s_statsFx.begin());
		}
		s_statsElapsedMs += frameMs;
		if (s_statsSeconds > 0.0 ? s_statsElapsedMs >= s_statsSeconds * 1000.0 : --s_busyFrames <= 0)
		{
			s_busy = BUSY_NONE;
			ack(s_busyId, cmdStatsResult());
		}
	}

	if ((s_frame % 3) == 0)
		pollFile();

	while (s_busy == BUSY_NONE && !s_queue.empty())
	{
		if (!execute(s_queue.front()))
			break;
		s_queue.pop_front();
	}
}
