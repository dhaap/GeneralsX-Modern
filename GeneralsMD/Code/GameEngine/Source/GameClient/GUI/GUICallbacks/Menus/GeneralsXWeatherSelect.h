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

// FILE: GeneralsXWeatherSelect.h /////////////////////////////////////////////////////////////////
// GeneralsX @feature dhaap 17/12/2026 ModernWeather choice in the match setup screens
///////////////////////////////////////////////////////////////////////////////////////////////////
#pragma once

class GameWindow;

/// Loads Menus/GeneralsXWeatherCombo.wnd and moves its label + combo box (off / auto / rain / sandstorm / snow) into
/// the given setup screen parent, at the WND position offset by (dx, dy) in 800x600 creation units. The selection is
/// TheGlobalData's mode. Returns the combo box (nullptr when the WND is missing).
GameWindow *GXWeatherSelectAttach(GameWindow *parent, Int dx = 0, Int dy = 0);
/// GCM_SELECTED handler: TRUE when the control is the weather combo (the choice is applied and saved as the default).
Bool GXWeatherSelectHandle(GameWindow *control);
/// Forget the combo (its windows go with the screen's layout).
void GXWeatherSelectDetach();
