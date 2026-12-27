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

// GeneralsX @feature dhaap 24/12/2026 Classic / modern graphics HUD button (GraphicsMaster).
// GeneralsX @feature dhaap 25/12/2026 Moved into the control bar, beside the money display, with a look per side.
// The button is a child of the control bar window: it slides, lowers and hides with the bar and never lets a click through
// to the world. The side comes from the scheme in use (its options button image) and the place from where the bar art is
// drawn, so the generals, the observer bar, replays and every resolution follow without a list here. W3DGraphicsToggleDraw paints it.
// Client-side only.

#include "PreRTS.h"

#include "GameClient/GeneralsXGraphicsToggle.h"

#include "Common/FunctionLexicon.h"
#include "Common/GraphicsMaster.h"
#include "Common/NameKeyGenerator.h"
#include "GameClient/ControlBar.h"
#include "GameClient/Display.h"
#include "GameClient/Gadget.h"
#include "GameClient/GadgetPushButton.h"
#include "GameClient/GameWindow.h"
#include "GameClient/GameWindowManager.h"
#include "GameClient/Image.h"
#include "GameClient/InGameUI.h"
#include "GameClient/Mouse.h"
#include "GameClient/Shell.h"
#include "GameLogic/GameLogic.h"

namespace
{
	GameWindow *s_button = nullptr;
	GeneralsXGraphicsToggle::Side s_side = GeneralsXGraphicsToggle::SIDE_USA;

	// The button in the 800 x 600 units of ControlBarScheme.ini, right of the money box (which ends at x 439)
	struct Place { Real x0, y0, x1, y1; };
	const Place s_place[GeneralsXGraphicsToggle::SIDE_COUNT] =
	{
		{ 460.5f, 440.0f, 488.0f, 462.8f },	// USA
		{ 460.0f, 440.5f, 488.0f, 463.5f },	// GLA
		{ 460.0f, 436.2f, 487.5f, 459.4f },	// China
	};

	GameWindow *findWindow(const char *name)
	{
		return TheWindowManager->winGetWindowFromId(nullptr, TheNameKeyGenerator->nameToKey(name));
	}

	WindowMsgHandledType toggleSystem(GameWindow *window, UnsignedInt msg, WindowMsgData mData1, WindowMsgData mData2)
	{
		if (msg == GBM_SELECTED && (GameWindow *)mData1 == s_button)
		{
			GraphicsMaster::toggle();
			return MSG_HANDLED;
		}
		return MSG_IGNORED;
	}

	void toggleTooltip(GameWindow *window, WinInstanceData *instData, UnsignedInt mouse)
	{
		TheMouse->setCursorTooltip(UnicodeString(GraphicsMaster::isClassic()
			? L"Graphics: Classic\nClick or press F9 for modern"
			: L"Graphics: Modern\nClick or press F9 for classic"), instData->m_tooltipDelay);
	}

	// the art set the control bar scheme uses: SA* USA (and the observer), SU* GLA, SN* China
	GeneralsXGraphicsToggle::Side currentSide()
	{
		GameWindow *options = findWindow("ControlBar.wnd:ButtonOptions");
		const Image *image = options ? GadgetButtonGetEnabledImage(options) : nullptr;
		if (image != nullptr)
		{
			if (image->getName().startsWithNoCase("SU"))
				return GeneralsXGraphicsToggle::SIDE_GLA;
			if (image->getName().startsWithNoCase("SN"))
				return GeneralsXGraphicsToggle::SIDE_CHINA;
		}
		return GeneralsXGraphicsToggle::SIDE_USA;
	}

	void createButton(GameWindow *bar)
	{
		// its own see-through parent: the click goes to toggleSystem, not to the control bar's callback
		GameWindow *holder = TheWindowManager->winCreate(bar, WIN_STATUS_ENABLED | WIN_STATUS_SEE_THRU, 0, 0, 8, 8, toggleSystem);
		if (holder == nullptr)
			return;
		WinInstanceData instData;
		instData.init();
		BitSet(instData.m_style, GWS_PUSH_BUTTON | GWS_MOUSE_TRACK);
		instData.m_id = TheNameKeyGenerator->nameToKey("GeneralsXGraphicsToggle:Button");
		s_button = TheWindowManager->gogoGadgetPushButton(holder, WIN_STATUS_ENABLED, 0, 0, 8, 8, &instData, nullptr, TRUE);
		if (s_button == nullptr)
		{
			TheWindowManager->winDestroy(holder);
			return;
		}
		if (GameWinDrawFunc draw = TheFunctionLexicon->gameWinDrawFunc(TheNameKeyGenerator->nameToKey("W3DGraphicsToggleDraw")))
			s_button->winSetDrawFunc(draw);
		s_button->winSetTooltipFunc(toggleTooltip);
	}

	// beside the money display, wherever the resolution and the bar's stage (raised, lowered, sliding) put the bar art
	void placeButton(GameWindow *bar)
	{
		s_side = currentSide();
		const Place &p = s_place[s_side];
		const Real sx = (Real)TheDisplay->getUILayoutWidth() / 800.0f;
		const Real sy = (Real)TheDisplay->getHeight() / 600.0f;
		ICoord2D origin, barPos;
		GeneralsXGraphicsToggle::getArtOrigin(origin);
		bar->winGetScreenPosition(&barPos.x, &barPos.y);
		const Int x = REAL_TO_INT_FLOOR(p.x0 * sx + 0.5f), y = REAL_TO_INT_FLOOR(p.y0 * sy + 0.5f);
		const Int w = REAL_TO_INT_FLOOR(p.x1 * sx + 0.5f) - x, h = REAL_TO_INT_FLOOR(p.y1 * sy + 0.5f) - y;
		const Int px = x + origin.x - barPos.x, py = y + origin.y - barPos.y;
		GameWindow *holder = s_button->winGetParent();
		Int oldX, oldY, oldW, oldH;
		holder->winGetPosition(&oldX, &oldY);
		holder->winGetSize(&oldW, &oldH);
		if (oldX != px || oldY != py)
			holder->winSetPosition(px, py);
		if (oldW != w || oldH != h)
		{
			holder->winSetSize(w, h);
			s_button->winSetSize(w, h);
		}
	}

	// The replay speed panel starts on top of the button's place: start it above, the viewer can still drag it anywhere
	void clearReplayPanel()
	{
		GameWindow *panel = findWindow("ReplayControl.wnd:ParentReplayControl");
		if (panel == nullptr)
			return;
		const Int top = REAL_TO_INT_FLOOR(s_place[s_side].y0 * TheDisplay->getHeight() / 600.0f);
		Int left, unused, width, x, y, w, h;
		s_button->winGetScreenPosition(&left, &unused);
		s_button->winGetSize(&width, &unused);
		panel->winGetScreenPosition(&x, &y);
		panel->winGetSize(&w, &h);
		if (x <= left + width && x + w >= left && y + h >= top)
			panel->winSetPosition(x, top - h - 1);
	}
}

void GeneralsXGraphicsToggle::getArtOrigin(ICoord2D &origin)
{
	// as W3DCommandBarBackgroundDraw places the scheme's art
	origin.x = TheDisplay->getUILayoutOriginX();
	origin.y = 0;
	GameWindow *marker = findWindow("ControlBar.wnd:BackgroundMarker");
	if (marker == nullptr || TheControlBar == nullptr)
		return;
	ICoord2D base, pos;
	TheControlBar->getBackgroundMarkerPos(&base.x, &base.y);
	marker->winGetScreenPosition(&pos.x, &pos.y);
	origin.x += pos.x - base.x;
	origin.y += pos.y - base.y;
}

GeneralsXGraphicsToggle::Side GeneralsXGraphicsToggle::getSide()
{
	return s_side;
}

void GeneralsXGraphicsToggle::update()
{
	if (TheWindowManager == nullptr || TheDisplay == nullptr || TheGameLogic == nullptr || TheInGameUI == nullptr)
		return;
	// the window manager drops every window with the match: never keep a stale pointer
	if (s_button != nullptr && findWindow("GeneralsXGraphicsToggle:Button") != s_button)
		s_button = nullptr;
	const Bool want = TheGameLogic->isInGame() && !TheGameLogic->isInShellGame() && !TheGameLogic->isLoadingMap()
		&& !(TheShell && TheShell->isShellActive());
	GameWindow *bar = want ? findWindow("ControlBar.wnd:ControlBarParent") : nullptr;
	if (bar == nullptr)
	{
		reset();
		return;
	}
	const Bool create = s_button == nullptr;
	if (create)
		createButton(bar);
	if (s_button == nullptr)
		return;
	placeButton(bar);
	if (create)
		clearReplayPanel();
	const Bool enable = TheInGameUI->getInputEnabled();
	if ((BitIsSet(s_button->winGetStatus(), WIN_STATUS_ENABLED) != 0) != (enable != FALSE))
		s_button->winEnable(enable);
}

void GeneralsXGraphicsToggle::reset()
{
	if (s_button != nullptr && TheWindowManager != nullptr && findWindow("GeneralsXGraphicsToggle:Button") == s_button)
		TheWindowManager->winDestroy(s_button->winGetParent());
	s_button = nullptr;
}
