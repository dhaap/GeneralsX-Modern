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

// GeneralsX @feature dhaap 26/12/2026 ModernHUD: see HudArtUpscale.h

#include "W3DDevice/GameClient/HudArtUpscale.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace HudArt
{

namespace
{
	const int NET_SCALE = 4;
	const int NET_REACH = 18;	// one pixel per 3 x 3 layer: tiles overlap by this much
	const int TILE = 160;
	const int BORDER = 10;	// repeated edge around every image, so the network sees no hard border
	const int PIECE = 256;	// large images are made in pieces (memory), with real neighbours around each
	const int SMALL = 64;	// pixels: command buttons and cameos were painted sharp for their size and turn harsh at full strength
	const float SMALL_STRENGTH = 0.55f;
	const int WIDE = 130;	// longer than this it is a bar, not an icon
	const float STRENGTH = 0.75f;	// everything else: more turns soft metal edges into black and white lines
	const int OVERLAP = 24;	// reach of the network, the blur and the correction together

	uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }
	uint32_t rd32(const uint8_t *p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24); }
	int clampInt(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
	uint8_t toByte(float v) { return (uint8_t)clampInt((int)floorf(v + 0.5f), 0, 255); }

	// ------------------------------------------------------------------------------------------------ files
	bool decodeTGA(const uint8_t *d, size_t size, Picture &out)
	{
		if (size < 18 || d[1] != 0 || (d[2] != 2 && d[2] != 10))
			return false;
		const int w = rd16(d + 12), h = rd16(d + 14), bytes = d[16] / 8;
		const bool rle = d[2] == 10, topDown = (d[17] & 0x20) != 0;
		if (w <= 0 || h <= 0 || w > 4096 || h > 4096 || (d[16] != 24 && d[16] != 32))
			return false;
		out.w = w;
		out.h = h;
		out.rgba.assign((size_t)w * h * 4, 255);
		size_t pos = 18 + d[0];
		int run = 0;
		bool repeat = false;
		uint8_t px[4] = { 0, 0, 0, 255 };
		for (int i = 0; i < w * h; ++i)
		{
			bool fetch = true;
			if (rle)
			{
				if (run == 0)
				{
					if (pos >= size)
						return false;
					repeat = (d[pos] & 0x80) != 0;
					run = (d[pos++] & 0x7F) + 1;
				}
				else
					fetch = !repeat;
				--run;
			}
			if (fetch)
			{
				if (pos + bytes > size)
					return false;
				memcpy(px, d + pos, bytes);
				pos += bytes;
			}
			const int y = topDown ? i / w : h - 1 - i / w;
			uint8_t *o = &out.rgba[((size_t)y * w + i % w) * 4];
			o[0] = px[2]; o[1] = px[1]; o[2] = px[0]; o[3] = bytes == 4 ? px[3] : 255;
		}
		return true;
	}

	void unpack565(uint16_t c, int *rgb)
	{
		const int r = c >> 11, g = (c >> 5) & 63, b = c & 31;
		rgb[0] = (r << 3) | (r >> 2); rgb[1] = (g << 2) | (g >> 4); rgb[2] = (b << 3) | (b >> 2);
	}

	bool decodeDDS(const uint8_t *d, size_t size, Picture &out)
	{
		if (size < 128 || (rd32(d + 80) & 4) == 0 || d[84] != 'D' || d[85] != 'X' || d[86] != 'T')
			return false;
		const int kind = d[87] - '0', w = (int)rd32(d + 16), h = (int)rd32(d + 12), block = kind == 1 ? 8 : 16;
		if ((kind != 1 && kind != 3 && kind != 5) || w <= 0 || h <= 0 || w > 4096 || h > 4096)
			return false;
		const int bw = (w + 3) / 4, bh = (h + 3) / 4;
		if (size < 128 + (size_t)bw * bh * block)
			return false;
		out.w = w;
		out.h = h;
		out.rgba.assign((size_t)w * h * 4, 255);
		for (int by = 0; by < bh; ++by)
			for (int bx = 0; bx < bw; ++bx)
			{
				const uint8_t *b = d + 128 + ((size_t)by * bw + bx) * block, *c = kind == 1 ? b : b + 8;
				const uint16_t c0 = rd16(c), c1 = rd16(c + 2);
				int col[4][3];
				unpack565(c0, col[0]);
				unpack565(c1, col[1]);
				const bool four = kind != 1 || c0 > c1;
				for (int k = 0; k < 3; ++k)
				{
					col[2][k] = four ? (2 * col[0][k] + col[1][k]) / 3 : (col[0][k] + col[1][k]) / 2;
					col[3][k] = four ? (col[0][k] + 2 * col[1][k]) / 3 : 0;
				}
				int al[8] = { b[0], b[1] };
				uint64_t bits = 0;
				if (kind == 5)
				{
					for (int k = 2; k < 8; ++k)
						al[k] = b[0] > b[1] ? ((8 - k) * b[0] + (k - 1) * b[1]) / 7 : k < 6 ? ((6 - k) * b[0] + (k - 1) * b[1]) / 5 : k == 6 ? 0 : 255;
					for (int k = 0; k < 6; ++k)
						bits |= (uint64_t)b[2 + k] << (8 * k);
				}
				const uint32_t idx = rd32(c + 4);
				for (int i = 0; i < 16; ++i)
				{
					const int x = bx * 4 + i % 4, y = by * 4 + i / 4;
					if (x >= w || y >= h)
						continue;
					const int s = (idx >> (2 * i)) & 3;
					uint8_t *o = &out.rgba[((size_t)y * w + x) * 4];
					for (int k = 0; k < 3; ++k)
						o[k] = (uint8_t)col[s][k];
					o[3] = kind == 5 ? (uint8_t)al[(bits >> (3 * i)) & 7] : kind == 3 ? (uint8_t)(((b[i / 2] >> (4 * (i & 1))) & 15) * 17)
						: (uint8_t)(!four && s == 3 ? 0 : 255);
				}
			}
		return true;
	}

	float halfToFloat(uint16_t h)
	{
		const int e = (h >> 10) & 31, m = h & 1023;
		const float v = e == 0 ? ldexpf((float)m, -24) : ldexpf((float)(m + 1024), e - 25);
		return (h & 0x8000) ? -v : v;
	}

	// ------------------------------------------------------------------------------------------------ planes of floats
	struct Plane
	{
		int w = 0, h = 0, ch = 0;
		std::vector<float> v;
		Plane() {}
		Plane(int w_, int h_, int ch_) : w(w_), h(h_), ch(ch_), v((size_t)w_ * h_ * ch_) {}
	};

	// Catmull-Rom, pixel centres aligned, edges repeated
	Plane enlarge(const Plane &s, int scale)
	{
		std::vector<float> weight((size_t)scale * 4);
		std::vector<int> first(scale);
		for (int i = 0; i < scale; ++i)
		{
			const float pos = (i + 0.5f) / scale - 0.5f, base = floorf(pos), t = pos - base;
			first[i] = (int)base - 1;
			weight[i * 4 + 0] = ((-0.5f * t + 1.0f) * t - 0.5f) * t;
			weight[i * 4 + 1] = (1.5f * t - 2.5f) * t * t + 1.0f;
			weight[i * 4 + 2] = ((-1.5f * t + 2.0f) * t + 0.5f) * t;
			weight[i * 4 + 3] = (0.5f * t - 0.5f) * t * t;
		}
		Plane mid(s.w * scale, s.h, s.ch), out(s.w * scale, s.h * scale, s.ch);
		for (int y = 0; y < s.h; ++y)
			for (int x = 0; x < mid.w; ++x)
			{
				const float *k = &weight[(x % scale) * 4];
				for (int c = 0; c < s.ch; ++c)
				{
					float sum = 0.0f;
					for (int i = 0; i < 4; ++i)
						sum += k[i] * s.v[((size_t)y * s.w + clampInt(x / scale + first[x % scale] + i, 0, s.w - 1)) * s.ch + c];
					mid.v[((size_t)y * mid.w + x) * s.ch + c] = sum;
				}
			}
		const int row = mid.w * s.ch;
		for (int y = 0; y < out.h; ++y)
		{
			const float *k = &weight[(y % scale) * 4], *r[4];
			for (int i = 0; i < 4; ++i)
				r[i] = &mid.v[(size_t)clampInt(y / scale + first[y % scale] + i, 0, s.h - 1) * row];
			float *o = &out.v[(size_t)y * row];
			for (int x = 0; x < row; ++x)
				o[x] = k[0] * r[0][x] + k[1] * r[1][x] + k[2] * r[2][x] + k[3] * r[3][x];
		}
		return out;
	}

	Plane shrink(const Plane &s, int scale)
	{
		Plane out(s.w / scale, s.h / scale, s.ch);
		const float norm = 1.0f / (scale * scale);
		for (int y = 0; y < out.h * scale; ++y)
			for (int x = 0; x < out.w * scale; ++x)
				for (int c = 0; c < s.ch; ++c)
					out.v[((size_t)(y / scale) * out.w + x / scale) * s.ch + c] += norm * s.v[((size_t)y * s.w + x) * s.ch + c];
		return out;
	}

	void blur(Plane &p, float sigma)
	{
		const int reach = (int)ceilf(sigma * 3.0f);
		std::vector<float> k(reach + 1);
		float sum = 0.0f;
		for (int i = 0; i <= reach; ++i)
			sum += (i ? 2.0f : 1.0f) * (k[i] = expf(-0.5f * i * i / (sigma * sigma)));
		for (float &v : k)
			v /= sum;
		const int row = p.w * p.ch;
		std::vector<float> line(row + 2 * reach * p.ch), copy(p.v.size());
		for (int y = 0; y < p.h; ++y)	// along x
		{
			const float *s = &p.v[(size_t)y * row];
			for (int x = -reach; x < p.w + reach; ++x)
				memcpy(&line[(size_t)(x + reach) * p.ch], s + clampInt(x, 0, p.w - 1) * p.ch, p.ch * sizeof(float));
			float *o = &copy[(size_t)y * row];
			const float *l = &line[(size_t)reach * p.ch];
			for (int x = 0; x < row; ++x)
				o[x] = k[0] * l[x];
			for (int i = 1; i <= reach; ++i)
				for (int x = 0; x < row; ++x)
					o[x] += k[i] * (l[x - i * p.ch] + l[x + i * p.ch]);
		}
		for (int y = 0; y < p.h; ++y)	// along y
		{
			float *o = &p.v[(size_t)y * row];
			const float *m = &copy[(size_t)y * row];
			for (int x = 0; x < row; ++x)
				o[x] = k[0] * m[x];
			for (int i = 1; i <= reach; ++i)
			{
				const float *a = &copy[(size_t)clampInt(y - i, 0, p.h - 1) * row], *b = &copy[(size_t)clampInt(y + i, 0, p.h - 1) * row];
				for (int x = 0; x < row; ++x)
					o[x] += k[i] * (a[x] + b[x]);
			}
		}
	}

	// No darker or brighter than the original around it: keeps small icons free of inked outlines
	void limit(Plane &big, const Plane &original)
	{
		const int row = original.w * original.ch;
		std::vector<float> lo(row), hi(row);
		for (int y = 0; y < original.h; ++y)
		{
			for (int x = 0; x < original.w; ++x)
				for (int c = 0; c < original.ch; ++c)
				{
					float a = 1.0f, b = 0.0f;
					for (int dy = -1; dy <= 1; ++dy)
						for (int dx = -1; dx <= 1; ++dx)
						{
							const float v = original.v[(size_t)clampInt(y + dy, 0, original.h - 1) * row + clampInt(x + dx, 0, original.w - 1) * original.ch + c];
							a = std::min(a, v);
							b = std::max(b, v);
						}
					lo[x * original.ch + c] = a;
					hi[x * original.ch + c] = b;
				}
			for (int sy = y * NET_SCALE; sy < (y + 1) * NET_SCALE; ++sy)
			{
				float *o = &big.v[(size_t)sy * big.w * big.ch];
				for (int x = 0; x < big.w; ++x)
					for (int c = 0; c < big.ch; ++c, ++o)
						*o = std::min(std::min(1.0f, hi[x / NET_SCALE * original.ch + c]), std::max(std::max(0.0f, lo[x / NET_SCALE * original.ch + c]), *o));
			}
		}
	}

	// The network's fine detail on the original's own colours, then corrected until it averages back to the original
	Plane restore(const Plane &original, Plane &net, float strength)
	{
		const Plane smooth = enlarge(original, NET_SCALE);
		Plane out = smooth;
		blur(out, (float)NET_SCALE);
		Plane low = net;
		blur(low, (float)NET_SCALE);
		for (size_t i = 0; i < out.v.size(); ++i)
			out.v[i] = clampInt((int)((out.v[i] + net.v[i] - low.v[i]) * 65536.0f), 0, 65536) / 65536.0f;
		for (int pass = 0; pass < 3; ++pass)
		{
			Plane error = shrink(out, NET_SCALE);
			for (size_t i = 0; i < error.v.size(); ++i)
				error.v[i] = original.v[i] - error.v[i];
			const Plane fix = enlarge(error, NET_SCALE);
			for (size_t i = 0; i < out.v.size(); ++i)
				out.v[i] = std::min(1.0f, std::max(0.0f, out.v[i] + fix.v[i]));
		}
		for (size_t i = 0; i < out.v.size(); ++i)
			out.v[i] = smooth.v[i] + strength * (out.v[i] - smooth.v[i]);
		limit(out, original);
		return out;
	}

	// Colour under fully transparent pixels is often black or a key colour: grow the visible colour into it, no dark fringes
	void growColor(Picture &p, const Rect &r)
	{
		const int w = r.x1 - r.x0, h = r.y1 - r.y0;
		std::vector<uint8_t> known((size_t)w * h), next;
		size_t have = 0;
		for (int y = 0; y < h; ++y)
			for (int x = 0; x < w; ++x)
				have += known[(size_t)y * w + x] = p.rgba[((size_t)(y + r.y0) * p.w + x + r.x0) * 4 + 3] >= 8;
		if (have == 0 || have == known.size())
			return;
		for (int pass = 0; pass < 12; ++pass)
		{
			next = known;
			for (int y = 0; y < h; ++y)
				for (int x = 0; x < w; ++x)
				{
					if (known[(size_t)y * w + x])
						continue;
					int sum[3] = { 0, 0, 0 }, n = 0;
					for (int dy = -1; dy <= 1; ++dy)
						for (int dx = -1; dx <= 1; ++dx)
							if (x + dx >= 0 && y + dy >= 0 && x + dx < w && y + dy < h && known[(size_t)(y + dy) * w + x + dx])
							{
								const uint8_t *s = &p.rgba[((size_t)(y + dy + r.y0) * p.w + x + dx + r.x0) * 4];
								for (int c = 0; c < 3; ++c)
									sum[c] += s[c];
								++n;
							}
					if (n == 0)
						continue;
					uint8_t *o = &p.rgba[((size_t)(y + r.y0) * p.w + x + r.x0) * 4];
					for (int c = 0; c < 3; ++c)
						o[c] = (uint8_t)((sum[c] + n / 2) / n);
					next[(size_t)y * w + x] = 1;
				}
			known.swap(next);
		}
	}

	// ------------------------------------------------------------------------------------------------ DXT5
	uint16_t pack565(const float *c)
	{
		return (uint16_t)((clampInt((int)(c[0] * 31.0f / 255.0f + 0.5f), 0, 31) << 11) | (clampInt((int)(c[1] * 63.0f / 255.0f + 0.5f), 0, 63) << 5)
			| clampInt((int)(c[2] * 31.0f / 255.0f + 0.5f), 0, 31));
	}

	float assign(const float px[16][3], uint16_t c0, uint16_t c1, uint32_t &idx)
	{
		int e[2][3];
		unpack565(c0, e[0]);
		unpack565(c1, e[1]);
		float pal[4][3], total = 0.0f;
		for (int k = 0; k < 3; ++k)
		{
			pal[0][k] = (float)e[0][k];
			pal[1][k] = (float)e[1][k];
			pal[2][k] = (2 * e[0][k] + e[1][k]) / 3.0f;
			pal[3][k] = (e[0][k] + 2 * e[1][k]) / 3.0f;
		}
		idx = 0;
		for (int i = 0; i < 16; ++i)
		{
			float best = 1e30f;
			uint32_t pick = 0;
			for (uint32_t j = 0; j < 4; ++j)
			{
				float d = 0.0f;
				for (int k = 0; k < 3; ++k)
					d += (px[i][k] - pal[j][k]) * (px[i][k] - pal[j][k]);
				if (d < best) { best = d; pick = j; }
			}
			total += best;
			idx |= pick << (2 * i);
		}
		return total;
	}

	void colorBlock(const float px[16][3], uint8_t *out)
	{
		float mean[3] = { 0, 0, 0 }, cov[6] = { 0 };
		for (int i = 0; i < 16; ++i)
			for (int k = 0; k < 3; ++k)
				mean[k] += px[i][k] / 16.0f;
		for (int i = 0; i < 16; ++i)
		{
			const float r = px[i][0] - mean[0], g = px[i][1] - mean[1], b = px[i][2] - mean[2];
			cov[0] += r * r; cov[1] += r * g; cov[2] += r * b; cov[3] += g * g; cov[4] += g * b; cov[5] += b * b;
		}
		float axis[3] = { 1.0f, 1.0f, 1.0f };
		for (int i = 0; i < 6; ++i)
		{
			const float a[3] = { cov[0] * axis[0] + cov[1] * axis[1] + cov[2] * axis[2], cov[1] * axis[0] + cov[3] * axis[1] + cov[4] * axis[2],
				cov[2] * axis[0] + cov[4] * axis[1] + cov[5] * axis[2] };
			const float len = sqrtf(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]);
			if (len < 1e-6f)
				break;
			for (int k = 0; k < 3; ++k)
				axis[k] = a[k] / len;
		}
		const float len2 = axis[0] * axis[0] + axis[1] * axis[1] + axis[2] * axis[2];
		float lo = 1e30f, hi = -1e30f;
		for (int i = 0; i < 16; ++i)
		{
			const float t = ((px[i][0] - mean[0]) * axis[0] + (px[i][1] - mean[1]) * axis[1] + (px[i][2] - mean[2]) * axis[2]) / len2;
			lo = std::min(lo, t);
			hi = std::max(hi, t);
		}
		float a[3], b[3];
		for (int k = 0; k < 3; ++k)
		{
			a[k] = mean[k] + axis[k] * hi;
			b[k] = mean[k] + axis[k] * lo;
		}
		uint16_t c0 = pack565(a), c1 = pack565(b);
		uint32_t idx;
		float error = assign(px, c0, c1, idx);
		for (int pass = 0; pass < 2 && error > 0.0f; ++pass)	// best end colours for the picked steps
		{
			static const float share[4] = { 1.0f, 0.0f, 2.0f / 3.0f, 1.0f / 3.0f };
			float aa = 0, ab = 0, bb = 0, ax[3] = { 0, 0, 0 }, bx[3] = { 0, 0, 0 };
			for (int i = 0; i < 16; ++i)
			{
				const float s = share[(idx >> (2 * i)) & 3], t = 1.0f - s;
				aa += s * s; ab += s * t; bb += t * t;
				for (int k = 0; k < 3; ++k)
				{
					ax[k] += s * px[i][k];
					bx[k] += t * px[i][k];
				}
			}
			const float det = aa * bb - ab * ab;
			if (fabsf(det) < 1e-4f)
				break;
			for (int k = 0; k < 3; ++k)
			{
				a[k] = (ax[k] * bb - bx[k] * ab) / det;
				b[k] = (bx[k] * aa - ax[k] * ab) / det;
			}
			const uint16_t n0 = pack565(a), n1 = pack565(b);
			uint32_t nidx;
			const float nerror = assign(px, n0, n1, nidx);
			if (nerror >= error)
				break;
			c0 = n0; c1 = n1; idx = nidx; error = nerror;
		}
		bool flat = error > 0.0f;	// a smooth gradient: end colours of 5 and 6 bits would show as tinted bands, a mix of two does not
		for (int k = 0; k < 3; ++k)
		{
			float least = 255.0f, most = 0.0f;
			for (int i = 0; i < 16; ++i)
			{
				least = std::min(least, px[i][k]);
				most = std::max(most, px[i][k]);
			}
			flat = flat && most - least < 12.0f;
		}
		if (flat)
		{
			int end[3][2];
			for (int k = 0; k < 3; ++k)
			{
				const int top = k == 1 ? 63 : 31, at = (int)(mean[k] * top / 255.0f);
				float best = 1e30f;
				for (int e0 = std::max(0, at - 1); e0 <= std::min(top, at + 2); ++e0)
					for (int e1 = std::max(0, at - 1); e1 <= std::min(top, at + 2); ++e1)
					{
						const int v0 = k == 1 ? (e0 << 2) | (e0 >> 4) : (e0 << 3) | (e0 >> 2), v1 = k == 1 ? (e1 << 2) | (e1 >> 4) : (e1 << 3) | (e1 >> 2);
						const float off = fabsf((2 * v0 + v1) / 3.0f - mean[k]);
						if (off < best) { best = off; end[k][0] = e0; end[k][1] = e1; }
					}
			}
			const uint16_t n0 = (uint16_t)((end[0][0] << 11) | (end[1][0] << 5) | end[2][0]), n1 = (uint16_t)((end[0][1] << 11) | (end[1][1] << 5) | end[2][1]);
			uint32_t nidx;
			if (n0 != n1 && assign(px, n0, n1, nidx) < error)
			{
				c0 = n0; c1 = n1; idx = nidx;
			}
		}
		if (c0 < c1)	// four colour order
		{
			std::swap(c0, c1);
			idx ^= 0x55555555;
		}
		out[0] = (uint8_t)c0; out[1] = (uint8_t)(c0 >> 8); out[2] = (uint8_t)c1; out[3] = (uint8_t)(c1 >> 8);
		for (int i = 0; i < 4; ++i)
			out[4 + i] = (uint8_t)(idx >> (8 * i));
	}

	void alphaBlock(const uint8_t *al, uint8_t *out)
	{
		int lo = 255, hi = 0;
		for (int i = 0; i < 16; ++i)
		{
			lo = std::min(lo, (int)al[i]);
			hi = std::max(hi, (int)al[i]);
		}
		out[0] = (uint8_t)hi;
		out[1] = (uint8_t)lo;
		uint64_t bits = 0;
		if (hi > lo)
			for (int i = 0; i < 16; ++i)
			{
				const int step = ((hi - al[i]) * 14 + (hi - lo)) / (2 * (hi - lo));	// 0 = hi .. 7 = lo
				bits |= (uint64_t)(step == 0 ? 0 : step == 7 ? 1 : step + 1) << (3 * i);
			}
		for (int i = 0; i < 6; ++i)
			out[2 + i] = (uint8_t)(bits >> (8 * i));
	}

	Picture halve(const Picture &s)
	{
		Picture o;
		o.w = std::max(1, s.w / 2);
		o.h = std::max(1, s.h / 2);
		o.rgba.resize((size_t)o.w * o.h * 4);
		for (int y = 0; y < o.h; ++y)
			for (int x = 0; x < o.w; ++x)
				for (int c = 0; c < 4; ++c)
				{
					const int x1 = std::min(2 * x + 1, s.w - 1), y1 = std::min(2 * y + 1, s.h - 1);
					o.rgba[((size_t)y * o.w + x) * 4 + c] = (uint8_t)((s.rgba[((size_t)2 * y * s.w + 2 * x) * 4 + c] + s.rgba[((size_t)2 * y * s.w + x1) * 4 + c]
						+ s.rgba[((size_t)y1 * s.w + 2 * x) * 4 + c] + s.rgba[((size_t)y1 * s.w + x1) * 4 + c] + 2) / 4);
				}
		return o;
	}
}

bool decode(const uint8_t *data, size_t size, Picture &out)
{
	if (size > 4 && memcmp(data, "DDS ", 4) == 0)
		return decodeDDS(data, size, out);
	return decodeTGA(data, size, out);
}

// ---------------------------------------------------------------------------------------------------- network
bool Network::load(const uint8_t *data, size_t size)
{
	const int LAYERS = 18;
	m_convs.clear();
	size_t pos = 0;
	for (int i = 0; i < LAYERS; ++i)
	{
		Conv c;
		c.in = i == 0 ? 3 : 64;
		c.out = i == LAYERS - 1 ? 48 : 64;
		const int n = 9 * c.in * c.out;
		const size_t need = 4 + (size_t)n * 2 + c.out * 4 + (i < LAYERS - 1 ? 64 * 4 : 0);
		if (pos + need > size || rd32(data + pos) != 0x01306B47)	// half floats
		{
			m_convs.clear();
			return false;
		}
		pos += 4;
		c.weights.resize(n);	// file: out, in, 3 x 3; here: 16 of out, 3 x 3, in
		for (int o = 0; o < c.out; ++o)
			for (int in = 0; in < c.in; ++in)
				for (int k = 0; k < 9; ++k, pos += 2)
					c.weights[((size_t)(o / 16) * 9 * c.in + k * c.in + in) * 16 + o % 16] = halfToFloat(rd16(data + pos));
		c.bias.resize(c.out);
		memcpy(c.bias.data(), data + pos, c.out * 4);
		pos += c.out * 4;
		if (i < LAYERS - 1)
		{
			c.slope.resize(64);
			memcpy(c.slope.data(), data + pos, 64 * 4);
			pos += 64 * 4;
		}
		m_convs.push_back(std::move(c));
	}
	return pos == size;
}

namespace
{
	const int LANES = 16;	// output channels worked on together

#if defined(__GNUC__) || defined(__clang__)
	typedef float Vec4 __attribute__((vector_size(16), aligned(4), may_alias));
#else
	struct Vec4
	{
		float f[4];
		Vec4 &operator+=(const Vec4 &o) { for (int i = 0; i < 4; ++i) f[i] += o.f[i]; return *this; }
		Vec4 operator*(float s) const { Vec4 r; for (int i = 0; i < 4; ++i) r.f[i] = f[i] * s; return r; }
	};
#endif

	// N neighbouring pixels, 16 output channels: few enough sums to stay in registers over all 9 * in inputs
	template <int N> void kernel(const float *const *rows, const float *m, int in, const float *bias, float *out, int stride)
	{
		Vec4 acc[N][4];
		for (int p = 0; p < N; ++p)
			memcpy(acc[p], bias, sizeof(acc[p]));
		for (int k = 0; k < 9; ++k)
		{
			const float *s = rows[k / 3] + (k % 3) * in;
			for (int i = 0; i < in; ++i, m += LANES)
			{
				const Vec4 *w = (const Vec4 *)m;
				for (int p = 0; p < N; ++p)
				{
					const float a = s[p * in + i];
					acc[p][0] += w[0] * a;
					acc[p][1] += w[1] * a;
					acc[p][2] += w[2] * a;
					acc[p][3] += w[3] * a;
				}
			}
		}
		for (int p = 0; p < N; ++p)
			memcpy(out + p * stride, acc[p], sizeof(acc[p]));
	}
}

void Network::convolve(const Conv &c, const std::vector<float> &src, int w, int h, std::vector<float> &dst)
{
	const int in = c.in, out = c.out, padded = w + 2;
	std::vector<float> area((size_t)padded * (h + 2) * in);	// zeros around, as the network was trained
	for (int y = 0; y < h; ++y)
		memcpy(&area[((size_t)(y + 1) * padded + 1) * in], &src[(size_t)y * w * in], w * in * sizeof(float));
	dst.resize((size_t)w * h * out);
	for (int y = 0; y < h; ++y)
	{
		for (int o = 0; o < out; o += LANES)
		{
			const float *m = &c.weights[(size_t)o * 9 * in], *bias = &c.bias[o];
			float *d = &dst[(size_t)y * w * out + o];
			const float *rows[3] = { &area[(size_t)y * padded * in], &area[(size_t)(y + 1) * padded * in], &area[(size_t)(y + 2) * padded * in] };
			int x = 0;
			for (; x + 4 <= w; x += 4, d += 4 * out)
			{
				kernel<4>(rows, m, in, bias, d, out);
				for (const float *&r : rows)
					r += 4 * in;
			}
			for (; x < w; ++x, d += out)
			{
				kernel<1>(rows, m, in, bias, d, out);
				for (const float *&r : rows)
					r += in;
			}
		}
		if (!c.slope.empty())
		{
			float *d = &dst[(size_t)y * w * out];
			for (int x = 0; x < w; ++x, d += out)
				for (int o = 0; o < out; ++o)
					d[o] = d[o] < 0.0f ? d[o] * c.slope[o] : d[o];
		}
	}
}

bool Network::run(const std::vector<float> &rgb, int w, int h, std::vector<float> &out, const std::atomic<bool> &cancel) const
{
	out.assign((size_t)w * h * NET_SCALE * NET_SCALE * 3, 0.0f);
	std::vector<float> a, b;
	for (int ty = 0; ty < h; ty += TILE)
		for (int tx = 0; tx < w; tx += TILE)
		{
			const int x0 = std::max(0, tx - NET_REACH), y0 = std::max(0, ty - NET_REACH);
			const int x1 = std::min(w, tx + TILE + NET_REACH), y1 = std::min(h, ty + TILE + NET_REACH), tw = x1 - x0, th = y1 - y0;
			a.resize((size_t)tw * th * 3);
			for (int y = 0; y < th; ++y)
				memcpy(&a[(size_t)y * tw * 3], &rgb[((size_t)(y + y0) * w + x0) * 3], tw * 3 * sizeof(float));
			for (const Conv &c : m_convs)
			{
				if (cancel)
					return false;
				convolve(c, a, tw, th, b);
				a.swap(b);
			}
			for (int y = ty; y < std::min(h, ty + TILE); ++y)
				for (int x = tx; x < std::min(w, tx + TILE); ++x)
				{
					const float *s = &a[((size_t)(y - y0) * tw + x - x0) * 48], *base = &rgb[((size_t)y * w + x) * 3];
					for (int c = 0; c < 3; ++c)
						for (int j = 0; j < 16; ++j)
							out[((size_t)(y * NET_SCALE + j / 4) * w * NET_SCALE + x * NET_SCALE + j % 4) * 3 + c] = s[c * 16 + j] + base[c];
				}
		}
	return true;
}

// ---------------------------------------------------------------------------------------------------- texture
static bool makePiece(const Network &net, const Picture &src, const Rect &image, const Rect &piece, int scale, Picture &out, const std::atomic<bool> &cancel)
{
	const int left = piece.x0 - (piece.x0 > image.x0 ? OVERLAP : BORDER), top = piece.y0 - (piece.y0 > image.y0 ? OVERLAP : BORDER);
	const int w = piece.x1 + (piece.x1 < image.x1 ? OVERLAP : BORDER) - left, h = piece.y1 + (piece.y1 < image.y1 ? OVERLAP : BORDER) - top;
	Plane color(w, h, 3), alpha(w, h, 3);
	int lowest = 255, highest = 0;
	for (int y = 0; y < h; ++y)
		for (int x = 0; x < w; ++x)
		{
			const uint8_t *s = &src.rgba[((size_t)clampInt(y + top, image.y0, image.y1 - 1) * src.w + clampInt(x + left, image.x0, image.x1 - 1)) * 4];
			for (int c = 0; c < 3; ++c)
			{
				color.v[((size_t)y * w + x) * 3 + c] = s[c] / 255.0f;
				alpha.v[((size_t)y * w + x) * 3 + c] = s[3] / 255.0f;
			}
			lowest = std::min(lowest, (int)s[3]);
			highest = std::max(highest, (int)s[3]);
		}
	Plane made(w * NET_SCALE, h * NET_SCALE, 3);
	if (!net.run(color.v, w, h, made.v, cancel))
		return false;
	const int across = image.x1 - image.x0, down = image.y1 - image.y0;
	const float strength = std::min(across, down) <= SMALL && std::max(across, down) <= WIDE ? SMALL_STRENGTH : STRENGTH;
	Plane rgb = restore(color, made, strength), shape;
	if (lowest != highest)
	{
		if (!net.run(alpha.v, w, h, made.v, cancel))
			return false;
		shape = restore(alpha, made, strength);
	}
	if (scale != NET_SCALE)
	{
		rgb = shrink(rgb, NET_SCALE / scale);
		if (lowest != highest)
			shape = shrink(shape, NET_SCALE / scale);
	}
	for (int y = piece.y0 * scale; y < piece.y1 * scale; ++y)
		for (int x = piece.x0 * scale; x < piece.x1 * scale; ++x)
		{
			uint8_t *o = &out.rgba[((size_t)y * out.w + x) * 4];
			const size_t i = ((size_t)(y - top * scale) * rgb.w + x - left * scale) * 3;
			for (int c = 0; c < 3; ++c)
				o[c] = toByte(rgb.v[i + c] * 255.0f);
			o[3] = lowest == highest ? (uint8_t)lowest : toByte((shape.v[i] + shape.v[i + 1] + shape.v[i + 2]) * 85.0f);
		}
	return true;
}

bool upscale(const Network &net, const Picture &source, const std::vector<Rect> &images, int scale, Picture &out, const std::atomic<bool> &cancel)
{
	if (!net.isLoaded() || source.w <= 0 || source.h <= 0 || (scale != 4 && scale != 2))
		return false;
	std::vector<Rect> todo;
	for (Rect r : images)
	{
		r.x0 = clampInt(r.x0, 0, source.w); r.x1 = clampInt(r.x1, 0, source.w);
		r.y0 = clampInt(r.y0, 0, source.h); r.y1 = clampInt(r.y1, 0, source.h);
		if (r.x1 - r.x0 >= 2 && r.y1 - r.y0 >= 2)
			todo.push_back(r);
	}
	const auto area = [](const Rect &r) { return (r.x1 - r.x0) * (r.y1 - r.y0); };
	std::stable_sort(todo.begin(), todo.end(), [&](const Rect &a, const Rect &b) { return area(a) > area(b); });
	std::vector<Rect> done;

	Picture src = source;
	Plane whole(src.w, src.h, 4);
	for (size_t i = 0; i < whole.v.size(); ++i)
		whole.v[i] = src.rgba[i] / 255.0f;
	Plane base = enlarge(whole, scale);	// what no image covers
	whole = Plane();
	out.w = base.w;
	out.h = base.h;
	out.rgba.resize(base.v.size());
	for (size_t i = 0; i < base.v.size(); ++i)
		out.rgba[i] = toByte(base.v[i] * 255.0f);
	base = Plane();

	for (const Rect &r : todo)
	{
		bool inside = false;	// a part of an image that is done already
		for (const Rect &d : done)
			inside = inside || (r.x0 >= d.x0 && r.y0 >= d.y0 && r.x1 <= d.x1 && r.y1 <= d.y1);
		if (inside)
			continue;
		done.push_back(r);
		growColor(src, r);
		for (int py = r.y0; py < r.y1; py += PIECE)
			for (int px = r.x0; px < r.x1; px += PIECE)
			{
				const Rect piece = { px, py, std::min(r.x1, px + PIECE), std::min(r.y1, py + PIECE) };
				if (!makePiece(net, src, r, piece, scale, out, cancel))
					return false;
			}
	}
	return true;
}

void compress(const Picture &src, int levels, std::vector<uint8_t> &out)
{
	out.clear();
	Picture level = src;
	for (int l = 0; l < levels; ++l)
	{
		if (l > 0)
			level = halve(level);
		const int bw = (level.w + 3) / 4, bh = (level.h + 3) / 4;
		size_t pos = out.size();
		out.resize(pos + (size_t)bw * bh * 16);
		for (int by = 0; by < bh; ++by)
			for (int bx = 0; bx < bw; ++bx, pos += 16)
			{
				float px[16][3];
				uint8_t al[16];
				for (int i = 0; i < 16; ++i)
				{
					const uint8_t *s = &level.rgba[((size_t)std::min(by * 4 + i / 4, level.h - 1) * level.w + std::min(bx * 4 + i % 4, level.w - 1)) * 4];
					for (int k = 0; k < 3; ++k)
						px[i][k] = s[k];
					al[i] = s[3];
				}
				alphaBlock(al, &out[pos]);
				colorBlock(px, &out[pos + 8]);
			}
	}
}

}	// namespace HudArt
