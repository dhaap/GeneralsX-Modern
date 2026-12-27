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

// GeneralsX @feature dhaap 26/12/2026 ModernHUD: see W3DHudArt.cpp

#pragma once

#include <string>

class TextureClass;

namespace W3DHudArt
{
	/// The sharp copy of a HUD texture for this frame, or null: draw the original. No reference is added.
	TextureClass *find(const char *filename, TextureClass *original);
	void update();	///< once a frame, render thread
	void shutdown();	///< stops the workers, drops the textures
	std::string status();	///< for gxdev
}
