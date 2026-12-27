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


// FILE: GeneralsXVersionsMenu.cpp ////////////////////////////////////////////////////////////////
// GeneralsX @feature dhaap 27/12/2026 "Versions" window of the main menu (Menus/GeneralsXVersions.wnd in generalsx.big):
// lists the published GeneralsX Modern releases (UpdateChecker, fetched in the background), marks the running one and
// opens the page of the selected release in the browser, where the player downloads that version's installer.
// Nothing is downloaded or replaced from inside the game.
///////////////////////////////////////////////////////////////////////////////////////////////////

#include "PreRTS.h"	// This must go first in EVERY cpp file in the GameEngine

#ifdef SAGE_UPDATE_CHECK

#include "Common/NameKeyGenerator.h"
#include "Common/UpdateChecker.h"
#include "GameClient/GameWindowManager.h"
#include "GameClient/Gadget.h"
#include "GameClient/GadgetListBox.h"
#include "GameClient/GadgetPushButton.h"
#include "GameClient/GadgetStaticText.h"
#include "GameClient/GUICallbacks.h"
#include "GameClient/KeyDefs.h"
#include "GameClient/WindowLayout.h"

static GameWindow *s_parent = nullptr;
static GameWindow *s_listVersions = nullptr;
static GameWindow *s_listDetails = nullptr;
static GameWindow *s_buttonOpen = nullptr;
static NameKeyType s_buttonOpenID = NAMEKEY_INVALID;
static NameKeyType s_buttonAllID = NAMEKEY_INVALID;
static NameKeyType s_buttonCloseID = NAMEKEY_INVALID;
static NameKeyType s_listVersionsID = NAMEKEY_INVALID;
static Int s_shownState = -1;	// UpdateChecker::ListState the window currently shows
static Int s_shownRow = -2;		// row the details pane currently describes
// Rows of the list: a published release, or nullptr for the running version when it is not among them (a development
// build or a version that has not been published yet); that row sits where the version sorts.
enum { MAX_ROWS = 80 };
static const UpdateChecker::ReleaseInfo *s_rows[MAX_ROWS];
static Int s_rowCount = 0;

static const Color COLOR_TEXT = GameMakeColor(255, 255, 255, 255);
static const Color COLOR_INSTALLED = GameMakeColor(255, 220, 60, 255);
static const Color COLOR_DIM = GameMakeColor(180, 180, 200, 255);

//-------------------------------------------------------------------------------------------------
static GameWindow *child(const char *name)
{
	return TheWindowManager->winGetWindowFromId(s_parent, TheNameKeyGenerator->nameToKey(name));
}

//-------------------------------------------------------------------------------------------------
static void detailLine(const WideChar *text, Color color = COLOR_TEXT)
{
	if (s_listDetails)
		GadgetListBoxAddEntryText(s_listDetails, UnicodeString(text), color, -1, 0);
}

//-------------------------------------------------------------------------------------------------
static Int selectedRow()
{
	Int row = -1;
	if (s_listVersions && UpdateChecker::getReleaseListState() == UpdateChecker::LIST_READY)
		GadgetListBoxGetSelected(s_listVersions, &row);
	return row;
}

//-------------------------------------------------------------------------------------------------
/** Right pane: what the selected release is and what the buttons do */
static void showDetails(Int row)
{
	s_shownRow = row;
	if (!s_listDetails)
		return;
	GadgetListBoxReset(s_listDetails);

	const UpdateChecker::ReleaseInfo *info = (row >= 0 && row < s_rowCount) ? s_rows[row] : nullptr;
	if (s_buttonOpen)
		s_buttonOpen->winEnable(info != nullptr);
	if (row < 0 || row >= s_rowCount)
		return;

	UnicodeString line;
	if (info == nullptr)
	{
		line.format(L"GeneralsX Modern v%hs", UpdateChecker::getInstalledVersion());
		detailLine(line.str(), COLOR_INSTALLED);
		detailLine(L"");
		detailLine(L"This is the version you are running.");
		detailLine(L"It has not been published as a release.");
		return;
	}
	line.format(L"GeneralsX Modern %hs", info->tag);
	detailLine(line.str(), COLOR_INSTALLED);
	if (info->published[0] != '\0')
	{
		line.format(L"Published %hs", info->published);
		detailLine(line.str());
	}
	if (info->prerelease)
		detailLine(L"Pre-release");
	detailLine(L"");
	if (info->installed)
	{
		detailLine(L"This is the version you are running.");
	}
	else
	{
		const Bool newer = UpdateChecker::compareVersions(info->tag, UpdateChecker::getInstalledVersion()) > 0;
		detailLine(newer ? L"Newer than the version you are running." : L"Older than the version you are running.");
	}
	detailLine(L"");
	detailLine(L"\"Download page\" opens this version on", COLOR_DIM);
	detailLine(L"GitHub in your browser. Download its", COLOR_DIM);
	detailLine(L"installer there and run it to switch", COLOR_DIM);
	detailLine(L"to this version.", COLOR_DIM);
}

//-------------------------------------------------------------------------------------------------
/** Left pane: follows the state of the background request */
static void showState(UpdateChecker::ListState state)
{
	s_shownState = state;
	if (!s_listVersions)
		return;
	GadgetListBoxReset(s_listVersions);
	if (s_listDetails)
		GadgetListBoxReset(s_listDetails);
	if (s_buttonOpen)
		s_buttonOpen->winEnable(FALSE);
	s_rowCount = 0;

	switch (state)
	{
		case UpdateChecker::LIST_READY:
		{
			Int installedRow = -1;
			s_rowCount = 0;
			const Int count = UpdateChecker::getReleaseCount();
			for (Int i = 0; i <= count && s_rowCount < MAX_ROWS; ++i)
			{
				const UpdateChecker::ReleaseInfo *info = UpdateChecker::getRelease(i);	// nullptr after the last one
				if (installedRow < 0 && (info == nullptr || info->installed ||
					UpdateChecker::compareVersions(info->tag, UpdateChecker::getInstalledVersion()) < 0))
				{
					installedRow = s_rowCount;
					if (info == nullptr || !info->installed)
					{
						UnicodeString own;
						own.format(L"v%hs   (installed)", UpdateChecker::getInstalledVersion());
						GadgetListBoxAddEntryText(s_listVersions, own, COLOR_INSTALLED, -1, 0);
						s_rows[s_rowCount++] = nullptr;
					}
				}
				if (info == nullptr || s_rowCount >= MAX_ROWS)
					break;
				UnicodeString line;
				if (info->installed)
					line.format(L"%hs   (installed)", info->tag);
				else if (info->prerelease)
					line.format(L"%hs   (pre-release)", info->tag);
				else
					line.format(L"%hs", info->tag);
				GadgetListBoxAddEntryText(s_listVersions, line, info->installed ? COLOR_INSTALLED : COLOR_TEXT, -1, 0);
				s_rows[s_rowCount++] = info;
			}
			GadgetListBoxSetSelected(s_listVersions, installedRow);
			showDetails(installedRow);
			break;
		}

		case UpdateChecker::LIST_FAILED:
			GadgetListBoxAddEntryText(s_listVersions, UnicodeString(L"Could not load the version list"), COLOR_TEXT, -1, 0);
			detailLine(L"Could not load the version list.", COLOR_INSTALLED);
			detailLine(L"");
			detailLine(L"Check your internet connection, or use");
			detailLine(L"\"All releases\" to open the list on");
			detailLine(L"GitHub in your browser:");
			detailLine(L"");
			detailLine(L"github.com/dhaap/GeneralsX-Modern/releases", COLOR_DIM);
			s_shownRow = -1;
			break;

		default:
			GadgetListBoxAddEntryText(s_listVersions, UnicodeString(L"Loading the version list..."), COLOR_DIM, -1, 0);
			s_shownRow = -1;
			break;
	}
}

//-------------------------------------------------------------------------------------------------
static void closeWindow(GameWindow *window)
{
	GameWindow *parent = s_parent;
	s_parent = nullptr;
	s_listVersions = nullptr;
	s_listDetails = nullptr;
	s_buttonOpen = nullptr;
	if (parent == nullptr)
		return;
	TheWindowManager->winUnsetModal(parent);
	WindowLayout *layout = parent->winGetLayout();
	if (layout)
	{
		layout->destroyWindows();
		deleteInstance(layout);
	}
}

//-------------------------------------------------------------------------------------------------
static void openSelected()
{
	const Int row = selectedRow();
	if (row >= 0 && row < s_rowCount && s_rows[row] != nullptr)
		UpdateChecker::openUrl(s_rows[row]->url);
}

//-------------------------------------------------------------------------------------------------
/** Opens the window over the main menu (no-op while it is open) */
void GeneralsXVersionsOpen()
{
	if (s_parent != nullptr || TheWindowManager == nullptr)
		return;
	WindowLayout *layout = TheWindowManager->winCreateLayout("Menus/GeneralsXVersions.wnd");
	if (layout == nullptr)
	{
		// generalsx.big without the window: the releases page still gets the player there
		UpdateChecker::openUrl(UpdateChecker::getAllReleasesUrl());
		return;
	}
	layout->runInit();
	layout->hide(FALSE);
	layout->bringForward();
}

//-------------------------------------------------------------------------------------------------
Bool GeneralsXVersionsIsOpen()
{
	return s_parent != nullptr;
}

//-------------------------------------------------------------------------------------------------
/** Called every frame by the main menu: shows the answer of the background request when it arrives */
void GeneralsXVersionsUpdate()
{
	if (s_parent == nullptr)
		return;
	const UpdateChecker::ListState state = UpdateChecker::getReleaseListState();
	if (state != s_shownState)
		showState(state);
	else if (state == UpdateChecker::LIST_READY)
	{
		const Int row = selectedRow();
		if (row != s_shownRow)
			showDetails(row);
	}
}

//-------------------------------------------------------------------------------------------------
void GeneralsXVersionsInit(WindowLayout *layout, void *userData)
{
	s_parent = TheWindowManager->winGetWindowFromId(nullptr, TheNameKeyGenerator->nameToKey("GeneralsXVersions.wnd:Parent"));
	if (s_parent == nullptr)
		return;
	s_listVersionsID = TheNameKeyGenerator->nameToKey("GeneralsXVersions.wnd:ListBoxVersions");
	s_buttonOpenID = TheNameKeyGenerator->nameToKey("GeneralsXVersions.wnd:ButtonOpen");
	s_buttonAllID = TheNameKeyGenerator->nameToKey("GeneralsXVersions.wnd:ButtonAllReleases");
	s_buttonCloseID = TheNameKeyGenerator->nameToKey("GeneralsXVersions.wnd:ButtonClose");
	s_listVersions = child("GeneralsXVersions.wnd:ListBoxVersions");
	s_listDetails = child("GeneralsXVersions.wnd:ListBoxDetails");
	s_buttonOpen = child("GeneralsXVersions.wnd:ButtonOpen");

	if (GameWindow *w = child("GeneralsXVersions.wnd:StaticTitle"))
		GadgetStaticTextSetText(w, UnicodeString(L"VERSIONS"));
	if (GameWindow *w = child("GeneralsXVersions.wnd:StaticInstalled"))
	{
		UnicodeString text;
		text.format(L"Installed: GeneralsX Modern v%hs", UpdateChecker::getInstalledVersion());
		GadgetStaticTextSetText(w, text);
	}
	if (GameWindow *w = child("GeneralsXVersions.wnd:StaticCredit"))
		GadgetStaticTextSetText(w, UnicodeString(L"GeneralsX Modern by dhaap - github.com/dhaap/GeneralsX-Modern - based on GeneralsX by fbraz3 and contributors"));
	if (s_buttonOpen)
		GadgetButtonSetText(s_buttonOpen, UnicodeString(L"DOWNLOAD PAGE"));
	if (GameWindow *w = child("GeneralsXVersions.wnd:ButtonAllReleases"))
		GadgetButtonSetText(w, UnicodeString(L"ALL RELEASES"));
	if (GameWindow *w = child("GeneralsXVersions.wnd:ButtonClose"))
		GadgetButtonSetText(w, UnicodeString(L"CLOSE"));

	TheWindowManager->winSetFocus(s_parent);
	TheWindowManager->winSetModal(s_parent);

	// a fresh list every time the window opens, unless a request is still running
	UpdateChecker::requestReleaseList();
	showState(UpdateChecker::getReleaseListState());
}

//-------------------------------------------------------------------------------------------------
WindowMsgHandledType GeneralsXVersionsSystem(GameWindow *window, UnsignedInt msg, WindowMsgData mData1, WindowMsgData mData2)
{
	switch (msg)
	{
		case GWM_CREATE:
		case GWM_DESTROY:
			break;

		case GWM_INPUT_FOCUS:
			if (mData1 == TRUE)
				*(Bool *)mData2 = TRUE;
			return MSG_HANDLED;

		case GLM_DOUBLE_CLICKED:
		{
			GameWindow *control = (GameWindow *)mData1;
			if (control && control->winGetWindowId() == s_listVersionsID)
			{
				openSelected();
				return MSG_HANDLED;
			}
			break;
		}

		case GBM_SELECTED:
		{
			GameWindow *control = (GameWindow *)mData1;
			const Int controlID = control->winGetWindowId();
			if (controlID == s_buttonOpenID)
			{
				openSelected();
				return MSG_HANDLED;
			}
			if (controlID == s_buttonAllID)
			{
				UpdateChecker::openUrl(UpdateChecker::getAllReleasesUrl());
				return MSG_HANDLED;
			}
			if (controlID == s_buttonCloseID)
			{
				closeWindow(window);
				return MSG_HANDLED;
			}
			break;
		}

		default:
			break;
	}
	return MSG_IGNORED;
}

//-------------------------------------------------------------------------------------------------
WindowMsgHandledType GeneralsXVersionsInput(GameWindow *window, UnsignedInt msg, WindowMsgData mData1, WindowMsgData mData2)
{
	if (msg == GWM_CHAR)
	{
		const UnsignedByte key = mData1;
		const UnsignedByte state = mData2;
		if (key == KEY_ESC)
		{
			if (BitIsSet(state, KEY_STATE_UP))
				closeWindow(window);
			return MSG_HANDLED;
		}
	}
	return MSG_IGNORED;
}

#endif // SAGE_UPDATE_CHECK
