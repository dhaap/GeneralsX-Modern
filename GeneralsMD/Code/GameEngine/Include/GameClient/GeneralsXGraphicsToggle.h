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

// GeneralsX @feature dhaap 24/12/2026 Classic / modern graphics HUD button (see GraphicsMaster.h)

#pragma once

#include "Lib/BaseType.h"

namespace GeneralsXGraphicsToggle
{
	enum Side { SIDE_USA, SIDE_GLA, SIDE_CHINA, SIDE_COUNT };	///< art sets of the control bar; the generals use their parent side's

	Side getSide();	///< the look W3DGraphicsToggleDraw paints
	void getArtOrigin(ICoord2D &origin);	///< screen pixel of the control bar scheme's (0, 0)
	void update();	///< every client frame: creates / places / enables the button beside the money display
	void reset();	///< the window manager is about to drop its windows, or the match ended
}
