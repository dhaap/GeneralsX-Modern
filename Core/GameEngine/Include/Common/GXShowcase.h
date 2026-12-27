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

// FILE: GXShowcase.h /////////////////////////////////////////////////////////
// GeneralsX @feature dhaap 09/12/2026 Showcase: test / presentation aids for the side-by-side stock vs modern viewer
// (scripts/tooling/record_showcase.sh, side_by_side.sh --showcase). Everything is inactive unless its env var is set:
//   GX_STOCK=1                 vanilla look: do not load the GeneralsX visual INI overrides (FXListGeneralsX.ini,
//                              ParticleSystemGeneralsX.ini; client-only data, not part of the logic CRC)
//   GX_SKIRMISH=<map>|<slot>|<slot>...   start an unattended skirmish at launch (like GX_TEST_MAP, with -quickstart).
//                              slot = observer | <easy|medium|hard>:<PlayerTemplate name or -1>:<team or -1>
//                              GX_SKIRMISH_CASH=<n> starting money, GX_SKIRMISH_SEED=<n> random seed (default 4242)
//   GX_RECORD_FAST=1           allow the replay fast-forward mode (TiVO mode: logic as fast as possible, every 30th
//                              frame drawn) while recording a skirmish too
//   GX_RECORD_FRAMES=<n>       while recording: at logic frame n end the match like "quit to menu" (the replay is
//                              finalised), then quit the game
//   GX_REPLAY_SKIP=<seconds>   replay playback: fast-forward to that game time, then play at normal speed
//   GX_HIDE_CONTROLBAR=1       hide the command bar once in a match (the TOGGLE_CONTROL_BAR key does the same)
///////////////////////////////////////////////////////////////////////////////

#pragma once

#include "Lib/BaseType.h"

Bool GXShowcase_StockLook();				///< GX_STOCK=1
Bool GXShowcase_FastForwardAllowed();		///< TiVO fast mode outside replays (GX_RECORD_FAST=1)
Bool GXShowcase_IsSkippingReplay();			///< GX_REPLAY_SKIP is still fast-forwarding
Bool GXShowcase_StartSkirmish();			///< GX_SKIRMISH: queue the new-game message; FALSE = not set / failed
void GXShowcase_Update();					///< once per engine update (before the logic step)
