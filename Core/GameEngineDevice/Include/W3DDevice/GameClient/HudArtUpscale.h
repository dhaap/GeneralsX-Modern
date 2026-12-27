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

// GeneralsX @feature dhaap 26/12/2026 ModernHUD: sharp copies of the HUD textures, made on the player's own machine from the
// installed game's art. No engine code in here: bytes in, bytes out, safe to call from any thread.
// The picture comes from a small super-resolution network (realesr-animevideov3, BSD-3-Clause, about 620 000 weights); only its
// fine detail is used. Colours, brightness and grain are taken from the original: scaled back down the result is the original.

#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace HudArt
{
	struct Picture
	{
		int w = 0, h = 0;
		std::vector<uint8_t> rgba;
	};

	struct Rect { int x0, y0, x1, y1; };

	/// TGA (24 / 32 bit, plain or RLE) or DDS (DXT1 / 3 / 5, top level)
	bool decode(const uint8_t *data, size_t size, Picture &out);

	class Network
	{
	public:
		bool load(const uint8_t *data, size_t size);	///< ncnn .bin of realesr-animevideov3-x4
		bool isLoaded() const { return !m_convs.empty(); }
		/// rgb: w * h * 3 floats 0..1; out: 4w * 4h * 3
		bool run(const std::vector<float> &rgb, int w, int h, std::vector<float> &out, const std::atomic<bool> &cancel) const;

	private:
		struct Conv { int in, out; std::vector<float> weights, bias, slope; };
		std::vector<Conv> m_convs;
		static void convolve(const Conv &c, const std::vector<float> &src, int w, int h, std::vector<float> &dst);
	};

	/// The texture at 4 or 2 times its size. Every image of the atlas is worked on alone, so neighbours do not bleed in.
	bool upscale(const Network &net, const Picture &src, const std::vector<Rect> &images, int scale, Picture &out, const std::atomic<bool> &cancel);

	/// DXT5 blocks of the picture and of levels - 1 halvings, largest first
	void compress(const Picture &src, int levels, std::vector<uint8_t> &out);
}
