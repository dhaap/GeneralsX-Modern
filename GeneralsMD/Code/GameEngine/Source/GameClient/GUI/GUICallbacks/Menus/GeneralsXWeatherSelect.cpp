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

// FILE: GeneralsXWeatherSelect.cpp ///////////////////////////////////////////////////////////////
// GeneralsX @feature dhaap 17/12/2026 ModernWeather choice in the match setup screens (skirmish, LAN), next to the map
// selection. Client-side visual only: W3DWeather resolves the mode at match start, nothing reaches game logic or the
// network, so in a multiplayer match each player sees their own choice. The last choice is saved to Options.ini as the
// default (it replaces the old GeneralsX options menu slider).
///////////////////////////////////////////////////////////////////////////////////////////////////

#include "PreRTS.h"
#include "Common/GlobalData.h"
#include "Common/NameKeyGenerator.h"
#include "Common/OptionPreferences.h"
#include "GameClient/GameWindow.h"
#include "GameClient/GameWindowManager.h"
#include "GameClient/GadgetComboBox.h"
#include "GameClient/GameText.h"
#include "GeneralsXWeatherSelect.h"

#include <stdio.h>
#include <stdlib.h>

static GameWindow *s_weatherCombo = nullptr;

GameWindow *GXWeatherSelectAttach(GameWindow *parent, Int dx, Int dy)
{
	s_weatherCombo = nullptr;
	if (parent == nullptr || TheWindowManager == nullptr)
		return nullptr;
	GameWindow *loader = TheWindowManager->winCreateFromScript("Menus/GeneralsXWeatherCombo.wnd");
	if (loader == nullptr)
		return nullptr;
	GameWindow *label = TheWindowManager->winGetWindowFromId(loader, TheNameKeyGenerator->nameToKey("GeneralsXWeatherCombo.wnd:StaticTextWeather"));
	GameWindow *combo = TheWindowManager->winGetWindowFromId(loader, TheNameKeyGenerator->nameToKey("GeneralsXWeatherCombo.wnd:ComboBoxWeather"));
	// the loader spans the same 800x600 layout rect as the setup screen's parent, so child positions carry over as they are
	Int lx, ly, px, py;
	loader->winGetScreenPosition(&lx, &ly);
	parent->winGetScreenPosition(&px, &py);
	Int sw, sh;
	loader->winGetSize(&sw, &sh);
	const Int ox = lx - px + dx * sw / 800, oy = ly - py + dy * sh / 600;
	GameWindow *moved[2] = { label, combo };
	for (Int i = 0; i < 2; ++i)
	{
		if (moved[i] == nullptr)
			continue;
		Int x, y;
		moved[i]->winGetPosition(&x, &y);
		moved[i]->winSetParent(parent);
		moved[i]->winSetOwner(parent);	// GCM_SELECTED goes to the setup screen's system callback
		moved[i]->winSetPosition(x + ox, y + oy);
	}
	TheWindowManager->winDestroy(loader);
	if (combo == nullptr)
		return nullptr;

	static const char *const modes[5] = { "GUI:WeatherOff", "GUI:WeatherAuto", "GUI:WeatherRain", "GUI:WeatherSandstorm", "GUI:WeatherSnow" };
	const Color white = GameMakeColor(255, 255, 255, 255);
	GadgetComboBoxReset(combo);
	for (Int i = 0; i < 5; ++i)
		GadgetComboBoxAddEntry(combo, TheGameText->fetch(modes[i]), white);
	Int mode = TheGlobalData ? TheGlobalData->m_modernWeather : 1;
	if (mode < 0 || mode > 4)
		mode = 1;
	GadgetComboBoxSetSelectedPos(combo, mode);
	s_weatherCombo = combo;
	if (getenv("GX_DEV"))
		fprintf(stderr, "[GXMENU] weather combo attached mode %d\n", mode);
	return combo;
}

Bool GXWeatherSelectHandle(GameWindow *control)
{
	if (s_weatherCombo == nullptr || control != s_weatherCombo)
		return FALSE;
	Int pos = -1;
	GadgetComboBoxGetSelectedPos(s_weatherCombo, &pos);
	if (pos < 0 || pos > 4 || TheWritableGlobalData == nullptr)
		return TRUE;
	if (pos != TheWritableGlobalData->m_modernWeather)
	{
		TheWritableGlobalData->m_modernWeather = pos;
		OptionPreferences pref;
		pref.setModernWeather(pos);
		pref.write();
	}
	if (getenv("GX_DEV"))
		fprintf(stderr, "[GXMENU] weather combo selected mode %d\n", pos);
	return TRUE;
}

void GXWeatherSelectDetach()
{
	s_weatherCombo = nullptr;
}
