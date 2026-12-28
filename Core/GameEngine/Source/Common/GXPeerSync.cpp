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

// FILE: GXPeerSync.cpp ///////////////////////////////////////////////////////
// GeneralsX @feature dhaap 09/12/2026 SideBySide: see GXPeerSync.h.
///////////////////////////////////////////////////////////////////////////////

#include "PreRTS.h"	// This must go first in EVERY cpp file in the GameEngine

#include "Common/GXPeerSync.h"
#include "Common/GlobalData.h"
#include "GameClient/ClientInstance.h"
#include "GameLogic/GameLogic.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include "WWLib/GXFsPath.h"
#include <string>

namespace
{
	bool s_init = false;
	int s_peerId = 0;				// GX_SYNC_PEER, 0 = frame lock off
	unsigned s_ownId = 0;
	GXCameraSyncMode s_camMode = GX_CAMERA_SYNC_OFF;
	std::string s_dir, s_ownPath, s_ownTmp, s_peerPath, s_camPath, s_camTmp;
	bool s_joined = false;			// the peer has been seen in game at least once
	long long s_inGameSinceMs = 0;	// wall clock when this instance entered the match
	long long s_lastWriteMs = 0;
	unsigned s_lastWriteFrame = ~0u;
	bool s_lastHold = false;
	Real s_lastCam[GX_CAMERA_SYNC_VALUES] = {};
	long long s_lastCamWriteMs = 0;

	const long long PEER_STALE_MS = 3000;		// the peer stopped writing: closed or stuck, run free
	const long long PEER_JOIN_WAIT_MS = 120000;	// wait this long for the peer to finish loading the replay

	long long wallMs()
	{
		return (long long)std::chrono::duration_cast<std::chrono::milliseconds>(
			std::chrono::system_clock::now().time_since_epoch()).count();
	}

	void init()
	{
		s_init = true;
		if (TheGlobalData == nullptr)
			return;
		const char *peer = getenv("GX_SYNC_PEER");
		if (peer != nullptr && atoi(peer) >= 1)
			s_peerId = atoi(peer);
		if (const char *cam = getenv("GX_CAMERA_SYNC"))
		{
			if (strcmp(cam, "lead") == 0) s_camMode = GX_CAMERA_SYNC_LEAD;
			else if (strcmp(cam, "follow") == 0) s_camMode = GX_CAMERA_SYNC_FOLLOW;
		}
		if (s_peerId == 0 && s_camMode == GX_CAMERA_SYNC_OFF)
			return;
		s_dir = TheGlobalData->getPath_UserData().str();
		s_dir += "gxdev/";
		std::error_code ec;
		std::filesystem::create_directories(GX_Fs_Path(s_dir), ec);
		const unsigned ownId = rts::ClientInstance::getInstanceId();
		s_ownId = ownId;
		s_ownPath = s_dir + "sync_" + std::to_string(ownId) + ".txt";
		s_ownTmp = s_ownPath + ".tmp";
		s_peerPath = s_dir + "sync_" + std::to_string(s_peerId) + ".txt";
		s_camPath = s_dir + "camera_sync.txt";
		s_camTmp = s_camPath + ".tmp" + std::to_string(ownId);
		fprintf(stderr, "[GX_SYNC] instance %u, frame peer %d, camera %s (%s)\n", ownId, s_peerId,
			s_camMode == GX_CAMERA_SYNC_LEAD ? "lead" : (s_camMode == GX_CAMERA_SYNC_FOLLOW ? "follow" : "off"), s_dir.c_str());
		fflush(stderr);
	}

	// write-then-rename so the other process never reads a half-written line
	void writeAtomic(const std::string &tmp, const std::string &path, const char *text)
	{
		FILE *f = fopen(tmp.c_str(), "wb");
		if (f == nullptr)
			return;
		fputs(text, f);
		fclose(f);
		rename(tmp.c_str(), path.c_str());
	}

	bool readLine(const std::string &path, char *buf, size_t size)
	{
		FILE *f = fopen(path.c_str(), "rb");
		if (f == nullptr)
			return false;
		const size_t got = fread(buf, 1, size - 1, f);
		fclose(f);
		buf[got] = '\0';
		return got > 0;
	}

	bool inMatch()
	{
		return TheGameLogic != nullptr && TheGameLogic->isInGame() && !TheGameLogic->isInShellGame() && !TheGameLogic->isLoadingMap();
	}
}

Bool GXPeerSync_HoldLogic()
{
	if (!s_init)
		init();
	if (s_peerId == 0)
		return FALSE;
	if (!inMatch())
	{
		s_inGameSinceMs = 0;
		return FALSE;
	}

	const long long now = wallMs();
	if (s_inGameSinceMs == 0)
		s_inGameSinceMs = now;

	const unsigned frame = TheGameLogic->getFrame();
	if (frame != s_lastWriteFrame || now - s_lastWriteMs >= 250)
	{
		char text[64];
		snprintf(text, sizeof(text), "%u %lld\n", frame, now);
		writeAtomic(s_ownTmp, s_ownPath, text);
		s_lastWriteFrame = frame;
		s_lastWriteMs = now;
	}

	Bool hold = FALSE;
	char buf[64];
	unsigned peerFrame = 0;
	long long peerMs = 0;
	const bool fresh = readLine(s_peerPath, buf, sizeof(buf)) && sscanf(buf, "%u %lld", &peerFrame, &peerMs) == 2
		&& now - peerMs < PEER_STALE_MS;
	if (fresh)
	{
		s_joined = true;
		// The lower instance id may run one frame ahead, the higher one only steps while behind. So when the lower
		// one (the MODERN window, where the user pauses) stops, the other one stops on exactly the same frame.
		hold = (s_ownId < (unsigned)s_peerId) ? (frame > peerFrame) : (frame >= peerFrame);
	}
	else if (!s_joined)
	{
		hold = now - s_inGameSinceMs < PEER_JOIN_WAIT_MS;	// the peer is still loading: wait at the start
	}
	if (hold != s_lastHold && !s_joined)
	{
		fprintf(stderr, "[GX_SYNC] %s for peer %d at frame %u\n", hold ? "waiting" : "running free", s_peerId, frame);
		fflush(stderr);
	}
	s_lastHold = hold;
	return hold;
}

GXCameraSyncMode GXPeerSync_CameraMode()
{
	if (!s_init)
		init();
	return s_camMode;
}

void GXPeerSync_PublishCamera(const Real values[GX_CAMERA_SYNC_VALUES])
{
	if (GXPeerSync_CameraMode() != GX_CAMERA_SYNC_LEAD)
		return;
	const long long now = wallMs();
	if (memcmp(values, s_lastCam, sizeof(s_lastCam)) == 0 && now - s_lastCamWriteMs < 500)
		return;
	memcpy(s_lastCam, values, sizeof(s_lastCam));
	s_lastCamWriteMs = now;
	char text[320];
	int len = 0;
	for (int i = 0; i < GX_CAMERA_SYNC_VALUES; ++i)
		len += snprintf(text + len, sizeof(text) - len, "%.9g ", (double)values[i]);
	snprintf(text + len, sizeof(text) - len, "\n");
	writeAtomic(s_camTmp, s_camPath, text);
}

Bool GXPeerSync_FetchCamera(Real values[GX_CAMERA_SYNC_VALUES])
{
	if (GXPeerSync_CameraMode() != GX_CAMERA_SYNC_FOLLOW)
		return FALSE;
	char buf[320];
	if (!readLine(s_camPath, buf, sizeof(buf)))
		return FALSE;
	Real v[GX_CAMERA_SYNC_VALUES];
	char *p = buf;
	for (int i = 0; i < GX_CAMERA_SYNC_VALUES; ++i)
	{
		char *end = nullptr;
		v[i] = (Real)strtod(p, &end);
		if (end == p)
			return FALSE;
		p = end;
	}
	memcpy(values, v, sizeof(v));
	return TRUE;
}
