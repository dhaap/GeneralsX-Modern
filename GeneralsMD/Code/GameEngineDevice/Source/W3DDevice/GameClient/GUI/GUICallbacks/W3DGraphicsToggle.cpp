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

// GeneralsX @feature dhaap 25/12/2026 Look of the classic / modern graphics button beside the money display.
// Metal: drawn from the installed game's own HUD textures by reference. The money housing's right shoulder is redrawn a
// little further right to make room, and the frame is the side's communicator button in the matching state with its picture
// covered by its own plate. Icon: rasterised here at the exact pixel size, a framed picture showing a mountain and a sun in blocks
// (classic) or in smooth shapes (modern), in the yellow of the bar's other icons. No art files of our own.

#include "GameClient/Display.h"
#include "GameClient/GameWindow.h"
#include "GameClient/GeneralsXGraphicsToggle.h"
#include "GameClient/Image.h"
#include "Common/GraphicsMaster.h"
#include "W3DDevice/GameClient/W3DGUICallbacks.h"
#include "WW3D2/surfaceclass.h"
#include "WW3D2/texture.h"
#include <math.h>
#include <string.h>

namespace
{
	enum State { STATE_NORMAL, STATE_HOVER, STATE_PRESSED, STATE_DISABLED, STATE_COUNT };

	struct IconColor { UnsignedByte edge[3], core[3], back[3]; Real backAlpha; };

	// Layout values are 800 x 600 units of ControlBarScheme.ini, texel values belong to the 34 x 24 button image
	struct Graft	///< a piece of the bar art drawn again further right
	{
		Real sx0, sx1, sy0, sy1;	///< source; sx0 == sx1 ends the list
		Real dx0, dx1, dy0, dy1;
		Real alpha;
		Bool copy;	///< same size as the source: texels stay on whole pixels
	};

	struct Look
	{
		const char *barImage;
		Real barY, barH;	///< the scheme's ImagePart
		Graft graft[11];
		const char *button[STATE_COUNT];
		UnsignedByte hover[3];	///< light over the plate under the cursor
		Real hoverAlpha;
		IconColor icon[STATE_COUNT];
	};

	const Look s_look[GeneralsXGraphicsToggle::SIDE_COUNT] =
	{
		{ "InGameUIAmericaBase", 408, 191,
			{
				{ 460, 466, 439.5f, 462.8f, 466, 486, 439.5f, 462.8f, 1, FALSE },
				{ 466, 493, 439.5f, 462.8f, 486, 513, 439.5f, 462.8f, 1, TRUE },
			},
			{ "SAChat", "SAChatH", "SAChatP", "SAChatI" }, { 190, 210, 235 }, 0.26f,
			{ { { 240, 140, 8 }, { 255, 213, 0 }, { 10, 14, 18 }, 0.80f }, { { 255, 215, 70 }, { 255, 255, 220 }, { 10, 14, 18 }, 0.80f },
				{ { 235, 170, 25 }, { 250, 228, 95 }, { 10, 14, 18 }, 0.80f }, { { 36, 33, 31 }, { 44, 40, 37 }, { 150, 148, 145 }, 0.45f } } },
		{ "InGameUIGLABase", 399, 200,
			{
				{ 470.8f, 472.2f, 437, 463.6f, 464, 490, 437, 463.6f, 1, FALSE },
				{ 472, 493, 437, 463.6f, 490, 511, 437, 463.6f, 1, TRUE },
				// fading in over the money box's own rounded edge
				{ 470.8f, 472.2f, 441.5f, 463.6f, 458, 459, 441.5f, 463.6f, 0.20f, FALSE },
				{ 470.8f, 472.2f, 441.5f, 463.6f, 459, 460, 441.5f, 463.6f, 0.45f, FALSE },
				{ 470.8f, 472.2f, 441.5f, 463.6f, 460, 461, 441.5f, 463.6f, 0.65f, FALSE },
				{ 470.8f, 472.2f, 441.5f, 463.6f, 461, 462, 441.5f, 463.6f, 0.80f, FALSE },
				{ 470.8f, 472.2f, 441.5f, 463.6f, 462, 463, 441.5f, 463.6f, 0.90f, FALSE },
				{ 470.8f, 472.2f, 441.5f, 463.6f, 463, 464, 441.5f, 463.6f, 0.96f, FALSE },
			},
			{ "SUChat", "SUChatH", "SUChatP", "SUChatI" }, { 255, 215, 150 }, 0.26f,
			{ { { 240, 140, 8 }, { 255, 216, 0 }, { 22, 16, 8 }, 0.80f }, { { 255, 215, 70 }, { 255, 255, 220 }, { 22, 16, 8 }, 0.80f },
				{ { 235, 170, 25 }, { 250, 228, 95 }, { 22, 16, 8 }, 0.80f }, { { 14, 14, 14 }, { 22, 22, 22 }, { 150, 150, 150 }, 0.35f } } },
		{ "InGameUIChinaBase", 414, 184,
			{
				{ 465.2f, 466.2f, 433, 470, 466, 491, 433, 470, 1, FALSE },
				{ 466, 504, 433, 470, 491, 529, 433, 470, 1, TRUE },
				{ 459, 463.5f, 457, 466.5f, 459, 491, 457, 466.5f, 1, FALSE },	// plain plate over the stretched rivet
				{ 459, 463.5f, 458, 464, 486, 491, 450, 457, 1, FALSE },
				{ 459, 463.5f, 458, 464, 491, 492, 450, 457, 0.65f, FALSE },
				{ 459, 463.5f, 457, 466.5f, 491, 492, 457, 466.5f, 0.65f, FALSE },
				{ 459, 463.5f, 458, 464, 492, 493, 450, 457, 0.30f, FALSE },
				{ 459, 463.5f, 457, 466.5f, 492, 493, 457, 466.5f, 0.30f, FALSE },
			},
			{ "SNChat", "SNChatH", "SNChatP", "SNChatI" }, { 255, 120, 90 }, 0.10f,
			{ { { 240, 140, 8 }, { 255, 216, 0 }, { 66, 0, 0 }, 0.85f }, { { 255, 205, 50 }, { 255, 255, 215 }, { 90, 8, 0 }, 0.85f },
				{ { 235, 175, 45 }, { 250, 232, 150 }, { 90, 8, 0 }, 0.85f }, { { 28, 28, 28 }, { 36, 36, 36 }, { 165, 150, 140 }, 0.45f } } },
	};

	Int roundInt(Real v) { return (Int)floorf(v + 0.5f); }

	// part of a mapped image, u / v in 0..1 of that image
	void drawPart(const Image *image, Real u0, Real v0, Real u1, Real v1, Int x0, Int y0, Int x1, Int y1, Real alpha, Real light = 1.0f)
	{
		if (x1 <= x0 || y1 <= y0)
			return;
		static Image *s_part = nullptr;
		if (s_part == nullptr)
			s_part = newInstance(Image);
		const Region2D *uv = image->getUV();
		const Real w = uv->hi.x - uv->lo.x, h = uv->hi.y - uv->lo.y;
		Region2D part;
		part.lo.x = uv->lo.x + u0 * w;
		part.lo.y = uv->lo.y + v0 * h;
		part.hi.x = uv->lo.x + u1 * w;
		part.hi.y = uv->lo.y + v1 * h;
		s_part->setFilename(image->getFilename());
		s_part->setUV(&part);
		const Int l = roundInt(light * 255.0f);
		TheDisplay->drawImage(s_part, x0, y0, x1, y1, GameMakeColor(l, l, l, roundInt(alpha * 255.0f)));
	}

	void drawHousing(const Look &look)
	{
		const Image *bar = TheMappedImageCollection->findImageByName(look.barImage);
		if (bar == nullptr)
			return;
		const Real sx = (Real)TheDisplay->getUILayoutWidth() / 800.0f;
		const Real sy = (Real)TheDisplay->getHeight() / 600.0f;
		ICoord2D o;
		GeneralsXGraphicsToggle::getArtOrigin(o);
		// the rect the bar art really covers (ControlBarScheme::drawBackground truncates), else the seams slip by a pixel
		const Int bx0 = o.x, bx1 = (Int)(800.0f * sx + o.x);
		const Int by0 = (Int)(look.barY * sy + o.y), by1 = (Int)((look.barY + look.barH) * sy + o.y);
		const Real iw = 1.0f / (bx1 - bx0), ih = 1.0f / (by1 - by0);
		for (const Graft *g = look.graft; g->sx1 > g->sx0; ++g)
		{
			const Int x0 = o.x + roundInt(g->dx0 * sx), x1 = o.x + roundInt(g->dx1 * sx);
			const Int y0 = o.y + roundInt(g->dy0 * sy), y1 = o.y + roundInt(g->dy1 * sy);
			Real u0 = o.x + g->sx0 * sx, u1 = o.x + g->sx1 * sx;
			Real v0 = o.y + g->sy0 * sy, v1 = o.y + g->sy1 * sy;
			if (g->copy)
			{
				u0 = (Real)(o.x + roundInt(g->sx0 * sx));
				u1 = u0 + (x1 - x0);
			}
			if (g->sy0 == g->dy0 && g->sy1 == g->dy1)
			{
				v0 = (Real)y0;
				v1 = (Real)y1;
			}
			drawPart(bar, (u0 - bx0) * iw, (v0 - by0) * ih, (u1 - bx0) * iw, (v1 - by0) * ih, x0, y0, x1, y1, g->alpha);
		}
	}

	void drawFrame(const Image *image, State state, Real first, Int x, Int y, Int w, Int h)
	{
		const Real o = state == STATE_PRESSED ? 2.0f : 0.0f;	// the pressed art sits two texels lower
		const Real top = 4.0f + o, bottom = 18.0f + o;
		struct Slice { Real sx0, sy0, sx1, sy1, dx0, dy0, dx1, dy1, alpha; };
		Slice slices[5 + 7] =
		{
			{ 0, first, 7, 24, 0, first, 7, 24, 1 },
			{ 28, first, 34, 24, 28, first, 34, 24, 1 },
			{ 7, first, 28, top, 7, first, 28, top, 1 },
			{ 7, bottom, 28, 24, 7, bottom, 28, 24, 1 },
			{ 3, top, 7, bottom, 7, top, 28, bottom, 1 },	// the plate left of the picture, over the picture
		};
		for (Int k = 0; k < 7; ++k)	// fading into the plate right of it
		{
			const Slice fade = { 28 + 4 * k / 7.0f, top, 28 + 4 * (k + 1) / 7.0f, bottom, 7.0f + 3 * k, top, 10.0f + 3 * k, bottom, (k + 0.5f) / 7.0f };
			slices[5 + k] = fade;
		}
		for (const Slice &s : slices)
			drawPart(image, s.sx0 / 34, s.sy0 / 24, s.sx1 / 34, s.sy1 / 24, x + roundInt(w * s.dx0 / 34), y + roundInt(h * s.dy0 / 24),
				x + roundInt(w * s.dx1 / 34), y + roundInt(h * s.dy1 / 24), s.alpha, state == STATE_PRESSED ? 0.8f : 1.0f);
	}

	// modern picture: filled below the ridge line, or inside the sun (u, v in 0..1 of the inner box, v down)
	Bool inPeaks(Real u, Real v, Int iw, Int ih)
	{
		static const Real ridge[5][2] = { { 0.0f, 1.0f }, { 0.36f, 0.12f }, { 0.60f, 0.64f }, { 0.75f, 0.44f }, { 1.0f, 1.0f } };
		for (Int i = 0; i < 4; ++i)
			if (u <= ridge[i + 1][0])
			{
				const Real t = (u - ridge[i][0]) / (ridge[i + 1][0] - ridge[i][0]);
				if (v > ridge[i][1] + t * (ridge[i + 1][1] - ridge[i][1]))
					return TRUE;
				break;
			}
		const Real dx = (u - 0.82f) * iw, dy = (v - 0.17f) * ih, r = 0.16f * ih;
		return dx * dx + dy * dy < r * r;
	}

	Real iconCoverage(Int x, Int y, Int w, Int h, Bool classic)
	{
		if (x < 0 || y < 0 || x >= w || y >= h)
			return 0.0f;
		const Int line = std::max(1, roundInt(0.09f * h)), gap = std::max(1, roundInt(0.075f * h));
		if (x < line || y < line || x >= w - line || y >= h - line)
			return 1.0f;
		const Int inset = line + gap, iw = w - 2 * inset, ih = h - 2 * inset;
		const Int ix = x - inset, iy = y - inset;
		if (ix < 0 || iy < 0 || ix >= iw || iy >= ih)
			return 0.0f;
		if (classic)
		{
			static const char *const blocks[5] = { "......##", "..##..##", ".####...", "######..", "########" };
			Int column = 0, row = 0;
			while (column < 7 && ix >= roundInt((column + 1) * iw / 8.0f)) ++column;
			while (row < 4 && iy >= roundInt((row + 1) * ih / 5.0f)) ++row;
			return blocks[row][column] == '#' ? 1.0f : 0.0f;
		}
		Int hits = 0;
		for (Int sy = 0; sy < 8; ++sy)
			for (Int sx = 0; sx < 8; ++sx)
				hits += inPeaks((ix + (sx + 0.5f) / 8) / iw, (iy + (sy + 0.5f) / 8) / ih, iw, ih) ? 1 : 0;
		return hits / 64.0f;
	}

	// the lit part of the plate: button texels 1.5..32.5 x 3..18.5 with the lower corners cut
	Real plateCoverage(Int x, Int y, Int w, Int h)
	{
		Int hits = 0;
		for (Int sy = 0; sy < 4; ++sy)
			for (Int sx = 0; sx < 4; ++sx)
			{
				const Real tx = (x + (sx + 0.5f) / 4) * 34 / w, ty = (y + (sy + 0.5f) / 4) * 24 / h;
				hits += tx > 1.5f && tx < 32.5f && ty > 3.0f && ty < 18.5f && std::min(tx - 1.5f, 32.5f - tx) + (18.5f - ty) > 3.5f ? 1 : 0;
			}
		return hits / 16.0f;
	}

	struct Pixel
	{
		Real rgb[3], alpha;
		void over(Real r, Real g, Real b, Real a)
		{
			const Real below = alpha * (1.0f - a), sum = a + below;
			const Real top[3] = { r, g, b };
			for (Int c = 0; c < 3; ++c)
				rgb[c] = sum > 0.0f ? (top[c] * a + rgb[c] * below) / sum : 0.0f;
			alpha = sum;
		}
	};

	enum { RASTER_TEXTURE_W = 256, RASTER_TEXTURE_H = 128 };

	struct Raster { Image *image; TextureClass *texture; Int w, h; };

	// w x h pixels painted by paint(x, y, pixel) into a texture of our own, redone when the size changes
	template <class Paint> const Image *getRaster(Raster &raster, Int w, Int h, const Paint &paint)
	{
		if (raster.w == w && raster.h == h)
			return raster.image;
		if (w > RASTER_TEXTURE_W || h > RASTER_TEXTURE_H)
			return nullptr;
		if (raster.texture == nullptr)
		{
			raster.texture = NEW_REF(TextureClass, (RASTER_TEXTURE_W, RASTER_TEXTURE_H, WW3D_FORMAT_A8R8G8B8, MIP_LEVELS_1));
			raster.texture->Get_Filter().Set_U_Addr_Mode(TextureFilterClass::TEXTURE_ADDRESS_CLAMP);
			raster.texture->Get_Filter().Set_V_Addr_Mode(TextureFilterClass::TEXTURE_ADDRESS_CLAMP);
			raster.texture->Get_Filter().Set_Mip_Mapping(TextureFilterClass::FILTER_TYPE_NONE);
			raster.image = newInstance(Image);
			raster.image->setStatus(IMAGE_STATUS_RAW_TEXTURE);
			raster.image->setRawTextureData(raster.texture);
		}
		SurfaceClass *surface = raster.texture->Get_Surface_Level();
		Int pitch = 0;
		UnsignedByte *bits = surface ? (UnsignedByte *)surface->Lock(&pitch) : nullptr;
		if (bits == nullptr)
		{
			REF_PTR_RELEASE(surface);
			return nullptr;
		}
		for (Int y = 0; y < RASTER_TEXTURE_H; ++y)
		{
			UnsignedInt *row = (UnsignedInt *)(bits + y * pitch);
			for (Int x = 0; x < RASTER_TEXTURE_W; ++x)
			{
				Pixel p = { { 0.0f, 0.0f, 0.0f }, 0.0f };
				if (x < w && y < h)
					paint(x, y, p);
				row[x] = GameMakeColor(roundInt(p.rgb[0]), roundInt(p.rgb[1]), roundInt(p.rgb[2]), roundInt(p.alpha * 255.0f));
			}
		}
		surface->Unlock();
		REF_PTR_RELEASE(surface);
		Region2D uv;
		uv.lo.x = uv.lo.y = 0.0f;
		uv.hi.x = (Real)w / RASTER_TEXTURE_W;
		uv.hi.y = (Real)h / RASTER_TEXTURE_H;
		raster.image->setUV(&uv);
		raster.w = w;
		raster.h = h;
		return raster.image;
	}

	// Hover light, icon shadow and icon over the whole w x h button
	const Image *getOverlay(Int side, State state, Bool classic, Int w, Int h, Int lift)
	{
		static Raster s_overlays[GeneralsXGraphicsToggle::SIDE_COUNT][STATE_COUNT][2];
		const Look &look = s_look[side];
		const IconColor &color = look.icon[state];
		const Int iconH = roundInt(h * 14.0f / 24.0f), iconW = roundInt(w * 0.56f), shadow = std::max(1, roundInt(iconH / 20.0f));
		const Int left = roundInt((w - iconW) * 0.5f);
		const Int top = roundInt(h * 4.4f / 24.0f) + (state == STATE_PRESSED ? roundInt(h * 2.0f / 24.0f) - lift : 0);
		return getRaster(s_overlays[side][state][classic ? 1 : 0], w, h, [&](Int x, Int y, Pixel &p)
		{
			const Int ix = x - left, iy = y - top;
			if (state == STATE_HOVER)
				p.over(look.hover[0], look.hover[1], look.hover[2], look.hoverAlpha * plateCoverage(x, y, w, h));
			p.over(color.back[0], color.back[1], color.back[2], color.backAlpha * iconCoverage(ix - shadow, iy - shadow, iconW, iconH, classic));
			const Real u = 2.0f * (ix + 0.5f) / iconW - 1.0f, v = 2.0f * (iy + 0.5f) / iconH - 1.0f;
			const Real k = std::max(0.0f, 1.0f - u * u) * (1.0f - 0.5f * v * v);
			p.over(color.edge[0] + (color.core[0] - color.edge[0]) * k, color.edge[1] + (color.core[1] - color.edge[1]) * k,
				color.edge[2] + (color.core[2] - color.edge[2]) * k, iconCoverage(ix, iy, iconW, iconH, classic));
		});
	}

	// Dark gap around the w x h frame at x, y: sets the brown button apart from brown metal (GLA), seats the red one (China)
	void drawGap(Int side, Bool pressed, Int x, Int y, Int w, Int h)
	{
		static Raster s_gaps[GeneralsXGraphicsToggle::SIDE_COUNT][2];
		const Bool gla = side == GeneralsXGraphicsToggle::SIDE_GLA;
		const Int gap = std::max(1, roundInt(h / 36.0f)), margin = gap + 2;
		const Real cut = h * 3.0f / 24.0f;
		const Int top = pressed ? roundInt(h * (gla ? 4.0f : 2.0f) / 24.0f) : 0, bottom = roundInt(h * (pressed ? 23.5f : 21.5f) / 24.0f);
		const Image *image = getRaster(s_gaps[side][pressed ? 1 : 0], w + 2 * margin, h + 2 * margin, [&](Int px, Int py, Pixel &p)
		{
			for (Int grow = gap + 1; grow >= gap; --grow)
			{
				Int hits = 0;
				for (Int sy = 0; sy < 4; ++sy)
					for (Int sx = 0; sx < 4; ++sx)
					{
						const Real fx = px - margin + (sx + 0.5f) / 4, fy = py - margin + (sy + 0.5f) / 4;
						const Real ex = std::min(fx, w - fx), ey = std::min(fy - top, bottom - fy);
						hits += ex > -grow && ey > -grow && ex + ey > cut - 1.4f * grow ? 1 : 0;
					}
				p.over(gla ? 14 : 18, gla ? 10 : 4, gla ? 5 : 3, (grow > gap ? 0.35f : 0.90f) * hits / 16.0f);
			}
		});
		if (image != nullptr)
			TheDisplay->drawImage(image, x - margin, y - margin, x + w + margin, y + h + margin);
	}
}

void W3DGraphicsToggleDraw(GameWindow *window, WinInstanceData *instData)
{
	const Int side = GeneralsXGraphicsToggle::getSide();
	const Look &look = s_look[side];
	const State state = !BitIsSet(window->winGetStatus(), WIN_STATUS_ENABLED) ? STATE_DISABLED
		: BitIsSet(instData->getState(), WIN_STATE_SELECTED) ? STATE_PRESSED
		: BitIsSet(instData->getState(), WIN_STATE_HILITED) ? STATE_HOVER : STATE_NORMAL;
	Int x, y, w, h;
	window->winGetScreenPosition(&x, &y);
	window->winGetSize(&w, &h);

	drawHousing(look);
	const Int lift = std::max(1, roundInt(h / 24.0f));	// the pressed art sits low enough to touch the rail below
	const Bool gla = side == GeneralsXGraphicsToggle::SIDE_GLA, pressed = state == STATE_PRESSED;
	const Int frameY = pressed ? y - lift : y;
	if (side != GeneralsXGraphicsToggle::SIDE_USA)
		drawGap(side, pressed, x, frameY, w, h);
	if (const Image *button = TheMappedImageCollection->findImageByName(look.button[state]))
		drawFrame(button, state, gla && pressed ? 4.0f : 0.0f, x, frameY, w, h);
	if (const Image *overlay = getOverlay(side, state, GraphicsMaster::isClassic(), w, h, lift))
		TheDisplay->drawImage(overlay, x, y, x + w, y + h);
}
