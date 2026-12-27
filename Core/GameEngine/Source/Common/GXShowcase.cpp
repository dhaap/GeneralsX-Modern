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

// FILE: GXShowcase.cpp ///////////////////////////////////////////////////////
// GeneralsX @feature dhaap 09/12/2026 Showcase: see GXShowcase.h.
///////////////////////////////////////////////////////////////////////////////

#include "PreRTS.h"	// This must go first in EVERY cpp file in the GameEngine

#include "Common/GXShowcase.h"
#include "Common/GameEngine.h"
#include "Common/GlobalData.h"
#include "Common/MessageStream.h"
#include "Common/Money.h"
#include "Common/MultiplayerSettings.h"
#include "Common/PlayerTemplate.h"
#include "Common/RandomValue.h"
#include "Common/Recorder.h"
#include "GameClient/MapUtil.h"
#include "GameLogic/GameLogic.h"
#include "GameNetwork/GameInfo.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace
{
	int envInt(const char *name, int fallback)
	{
		const char *v = getenv(name);
		return (v != nullptr && *v != 0) ? atoi(v) : fallback;
	}

	bool inMatch()
	{
		return TheGameLogic != nullptr && TheGameLogic->isInGame() && !TheGameLogic->isInShellGame() && !TheGameLogic->isLoadingMap();
	}

	std::vector<std::string> split(const std::string &s, char sep)
	{
		std::vector<std::string> out;
		size_t start = 0;
		for (;;)
		{
			const size_t p = s.find(sep, start);
			out.push_back(s.substr(start, p == std::string::npos ? std::string::npos : p - start));
			if (p == std::string::npos)
				break;
			start = p + 1;
		}
		return out;
	}

	Int findTemplate(const std::string &name)
	{
		if (name.empty() || name == "-1" || name == "random")
			return PLAYERTEMPLATE_RANDOM;
		if (ThePlayerTemplateStore == nullptr)
			return PLAYERTEMPLATE_RANDOM;
		for (Int i = 0; i < ThePlayerTemplateStore->getPlayerTemplateCount(); ++i)
		{
			const PlayerTemplate *pt = ThePlayerTemplateStore->getNthPlayerTemplate(i);
			if (pt != nullptr && strcasecmp(pt->getName().str(), name.c_str()) == 0)
				return i;
		}
		fprintf(stderr, "[GX_SKIRMISH] unknown PlayerTemplate '%s', using random\n", name.c_str());
		return PLAYERTEMPLATE_RANDOM;
	}
}

Bool GXShowcase_StockLook()
{
	static int s_stock = -1;
	if (s_stock < 0)
	{
		const char *v = getenv("GX_STOCK");
		s_stock = (v != nullptr && *v != 0 && *v != '0') ? 1 : 0;
		if (s_stock)
		{
			fprintf(stderr, "[GX_STOCK] vanilla look: GeneralsX visual INI overrides are not loaded\n");
			fflush(stderr);
		}
	}
	return s_stock != 0;
}

Bool GXShowcase_FastForwardAllowed()
{
	static int s_fast = -1;
	if (s_fast < 0)
		s_fast = envInt("GX_RECORD_FAST", 0) != 0 ? 1 : 0;
	return s_fast != 0;
}

static int s_skipFrames = -1;	// GX_REPLAY_SKIP in logic frames, 0 = off
static bool s_skipDone = false;

Bool GXShowcase_IsSkippingReplay()
{
	return s_skipFrames > 0 && !s_skipDone && TheGameLogic != nullptr && TheGameLogic->isInReplayGame();
}

Bool GXShowcase_StartSkirmish()
{
	const char *spec = getenv("GX_SKIRMISH");
	if (spec == nullptr || *spec == 0 || TheMapCache == nullptr)
		return FALSE;

	const std::vector<std::string> parts = split(spec, '|');
	AsciiString mapName(parts[0].c_str());
	mapName.toLower();
	const MapMetaData *md = TheMapCache->findMap(mapName);
	if (md == nullptr)
	{
		fprintf(stderr, "[GX_SKIRMISH] map '%s' not found\n", mapName.str());
		fflush(stderr);
		return FALSE;
	}

	if (TheSkirmishGameInfo == nullptr)
		TheSkirmishGameInfo = NEW SkirmishGameInfo;
	TheSkirmishGameInfo->init();
	TheSkirmishGameInfo->clearSlotList();
	TheSkirmishGameInfo->reset();
	TheSkirmishGameInfo->setLocalIP(TheSkirmishGameInfo->getSlot(0)->getIP());
	TheSkirmishGameInfo->enterGame();

	// slot 0 is the local (human) slot; the AIs follow. Never more players than the map has start positions.
	Int used = 0;
	for (size_t i = 1; i < parts.size() && used < MAX_SLOTS; ++i)
	{
		const std::vector<std::string> f = split(parts[i], ':');
		GameSlot slot;
		if (used == 0 && f[0] == "observer")
		{
			slot.setState(SLOT_PLAYER, UnicodeString(L"Showcase"));
			slot.setPlayerTemplate(PLAYERTEMPLATE_OBSERVER);
			slot.setColor(-1);
			slot.setStartPos(-1);
			slot.setTeamNumber(-1);
			TheSkirmishGameInfo->setSlot(used++, slot);
			continue;
		}
		if (used == 0)
		{
			slot.setState(SLOT_PLAYER, UnicodeString(L"Showcase"));
		}
		else
		{
			const SlotState st = (f[0] == "easy") ? SLOT_EASY_AI : (f[0] == "medium") ? SLOT_MED_AI : SLOT_BRUTAL_AI;
			slot.setState(st);
		}
		slot.setPlayerTemplate(findTemplate(f.size() > 1 ? f[1] : std::string()));
		slot.setColor(used);	// distinct colours from the multiplayer colour list
		slot.setStartPos(-1);
		slot.setTeamNumber(f.size() > 2 ? atoi(f[2].c_str()) : -1);
		TheSkirmishGameInfo->setSlot(used++, slot);
	}
	const Int players = used - ((parts.size() > 1 && split(parts[1], ':')[0] == "observer") ? 1 : 0);
	if (players > md->m_numPlayers)
	{
		fprintf(stderr, "[GX_SKIRMISH] map has %d start positions, %d players requested: extra slots closed\n", md->m_numPlayers, players);
		for (Int i = used - (players - md->m_numPlayers); i < used; ++i)
		{
			GameSlot closed;
			closed.setState(SLOT_CLOSED);
			TheSkirmishGameInfo->setSlot(i, closed);
		}
	}

	TheSkirmishGameInfo->setMap(md->m_fileName);
	TheSkirmishGameInfo->setMapCRC(md->m_CRC);
	TheSkirmishGameInfo->setMapSize(md->m_filesize);
	TheSkirmishGameInfo->setSeed(envInt("GX_SKIRMISH_SEED", 4242));
	TheSkirmishGameInfo->setSuperweaponRestriction(0);
	const int cash = envInt("GX_SKIRMISH_CASH", 0);
	if (cash > 0)
	{
		Money money;
		money.deposit((UnsignedInt)cash, FALSE, FALSE);
		TheSkirmishGameInfo->setStartingCash(money);
	}

	TheWritableGlobalData->m_mapName = TheSkirmishGameInfo->getMap();
	TheWritableGlobalData->m_shellMapOn = FALSE;
	TheWritableGlobalData->m_playIntro = FALSE;
	TheSkirmishGameInfo->startGame(0);
	InitRandom(TheSkirmishGameInfo->getSeed());

	GameMessage *msg = TheMessageStream->appendMessage(GameMessage::MSG_NEW_GAME);
	msg->appendIntegerArgument(GAME_SKIRMISH);
	msg->appendIntegerArgument(DIFFICULTY_NORMAL);
	msg->appendIntegerArgument(0);
	msg->appendIntegerArgument(TheGlobalData->m_framesPerSecondLimit);
	fprintf(stderr, "[GX_SKIRMISH] starting '%s' (%d start positions) with %d players, seed %d\n",
		md->m_fileName.str(), md->m_numPlayers, players, TheSkirmishGameInfo->getSeed());
	fflush(stderr);
	return TRUE;
}

void GXShowcase_Update()
{
	static int s_recordFrames = -1;
	static bool s_exitSent = false;
	if (s_recordFrames < 0)
	{
		s_recordFrames = envInt("GX_RECORD_FRAMES", 0);
		const char *skip = getenv("GX_REPLAY_SKIP");
		s_skipFrames = skip ? (int)(atof(skip) * (double)LOGICFRAMES_PER_SECOND) : 0;
	}
	if (TheGameLogic == nullptr || TheRecorder == nullptr)
		return;

	// Recording: fast-forward (allowed by GX_RECORD_FAST, see GameEngine / FramePacer / W3DDisplay) and end the match
	if (TheRecorder->getMode() == RECORDERMODETYPE_RECORD && inMatch())
	{
		if (GXShowcase_FastForwardAllowed() && !TheGlobalData->m_TiVOFastMode)
			TheWritableGlobalData->m_TiVOFastMode = TRUE;	// reset by every new game, so set it again here
		static unsigned s_lastLog = 0;
		const unsigned frame = TheGameLogic->getFrame();
		if (frame >= s_lastLog + 1800)	// progress once per minute of game time
		{
			s_lastLog = frame;
			fprintf(stderr, "[GX_RECORD] game time %u:%02u\n", frame / 1800, (frame / 30) % 60);
			fflush(stderr);
		}
		if (s_recordFrames > 0 && !s_exitSent && frame >= (unsigned)s_recordFrames)
		{
			s_exitSent = true;
			fprintf(stderr, "[GX_RECORD] frame %u reached: ending the match\n", frame);
			fflush(stderr);
			TheGameLogic->exitGame();
		}
	}
	if (s_exitSent && !TheGameLogic->isInGame() && TheGameEngine && !TheGameEngine->getQuitting())
	{
		fprintf(stderr, "[GX_RECORD] match ended, quitting\n");
		fflush(stderr);
		TheGameEngine->setQuitting(TRUE);
	}

	// GX_HIDE_CONTROLBAR=1: hide the command bar once in the match (like the TOGGLE_CONTROL_BAR key), for a clean picture
	static int s_hideBar = -1;
	if (s_hideBar < 0)
		s_hideBar = envInt("GX_HIDE_CONTROLBAR", 0) != 0 ? 1 : 0;
	if (s_hideBar == 1 && inMatch() && TheGameLogic->getFrame() > 2 && TheMessageStream != nullptr)
	{
		s_hideBar = 2;
		TheMessageStream->appendMessage(GameMessage::MSG_META_TOGGLE_CONTROL_BAR);
	}

	// Replay: fast-forward to GX_REPLAY_SKIP, once
	if (s_skipFrames > 0 && !s_skipDone && TheGameLogic->isInReplayGame() && inMatch())
	{
		if (TheGameLogic->getFrame() < (unsigned)s_skipFrames)
		{
			if (!TheGlobalData->m_TiVOFastMode)
				TheWritableGlobalData->m_TiVOFastMode = TRUE;
		}
		else
		{
			s_skipDone = true;
			TheWritableGlobalData->m_TiVOFastMode = FALSE;
			fprintf(stderr, "[GX_REPLAY_SKIP] reached frame %u\n", TheGameLogic->getFrame());
			fflush(stderr);
		}
	}
}
