#!/usr/bin/env python3
"""
GeneralsX @feature dhaap 22/12/2026 Concrete debris sprites for ModernBuildingDamage.

  GXChunkFB.dds  4x4 cells of 64 px: 16 different broken concrete pieces (faceted, lit from above, fine grain; some
                 with a rusty rebar stub). RGB = baked light, A = coverage. Alpha blended; one cell per particle
                 (setFlipbook(2, 16)). Everything is generated here: no third-party art.

Usage: make_debris.py [--out DIR] [--preview FILE]     (numpy, scipy, Pillow)
"""

import argparse
import os
import sys

import numpy as np
from PIL import Image
from scipy.ndimage import gaussian_filter

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from make_flipbooks import save_dds  # noqa: E402

CELL = 64
SIDE = 4
SS = 4		# supersampling


def piece(seed):
	rng = np.random.default_rng(seed)
	n = CELL * SS
	y, x = np.mgrid[0:n, 0:n] / n * 2.0 - 1.0
	# irregular convex-ish outline: random radius per angle, smoothed, with a few sharp notches
	k = rng.integers(5, 9)
	ang = np.sort(rng.uniform(0, 2 * np.pi, k))
	rad = rng.uniform(0.45, 0.85, k)
	a = np.arctan2(y, x) % (2 * np.pi)
	# piecewise-linear polygon in polar form (straight broken edges)
	idx = np.searchsorted(ang, a) % k
	prev = (idx - 1) % k
	a0, a1 = ang[prev], ang[idx]
	span = (a1 - a0) % (2 * np.pi)
	t = ((a - a0) % (2 * np.pi)) / np.maximum(span, 1e-3)
	p0 = np.stack([np.cos(a0) * rad[prev], np.sin(a0) * rad[prev]])
	p1 = np.stack([np.cos(a1) * rad[idx], np.sin(a1) * rad[idx]])
	# distance along the ray to the edge p0-p1
	d = p1 - p0
	den = np.cos(a) * d[1] - np.sin(a) * d[0]
	edge_r = np.abs((p0[0] * d[1] - p0[1] * d[0]) / np.where(np.abs(den) < 1e-4, 1e-4, den))
	r = np.sqrt(x * x + y * y)
	rough = gaussian_filter(rng.standard_normal((n, n)), SS * 1.2) * 0.25
	inside = (r < edge_r * (1.0 + rough * 0.25)).astype(np.float32)
	# height field: a low faceted dome (random planes, min of them) plus grain
	h = np.full((n, n), 1.0)
	for _ in range(rng.integers(3, 6)):
		th = rng.uniform(0, 2 * np.pi)
		s = rng.uniform(0.6, 1.4)
		h = np.minimum(h, 0.9 - s * (x * np.cos(th) + y * np.sin(th)) * 0.5 + rng.uniform(-0.1, 0.2))
	h = np.minimum(h, edge_r - r + 0.3)
	h += gaussian_filter(rng.standard_normal((n, n)), SS * 0.8) * 0.06
	h = gaussian_filter(h, SS * 0.7)	# rounded, worn facets (not crisp)
	gy, gx = np.gradient(h * n * 0.25)
	nz = np.ones_like(h)
	nl = np.sqrt(gx * gx + gy * gy + nz * nz)
	L = np.array([-0.45, -0.55, 0.7])
	L /= np.linalg.norm(L)
	lam = np.clip((-gx * L[0] - gy * L[1] + nz * L[2]) / nl, 0, 1)
	shade = 0.6 + 0.45 * lam
	# concrete: grey with aggregate specks; broken faces paler than the weathered outer face
	tone = rng.uniform(0.5, 0.62)
	grain = gaussian_filter(rng.standard_normal((n, n)), SS * 0.5)
	blotch = gaussian_filter(rng.standard_normal((n, n)), SS * 4.0)
	specks = (gaussian_filter(rng.standard_normal((n, n)), SS * 1.0) > 0.9) * rng.uniform(-0.12, 0.1)
	base = tone + grain * 0.06 + blotch * 0.25 + specks
	warm = np.array([1.03, 1.0, 0.94])
	rgb = base[..., None] * warm * shade[..., None]
	# soot on one face of some pieces
	if rng.uniform() < 0.35:
		th = rng.uniform(0, 2 * np.pi)
		soot = np.clip((x * np.cos(th) + y * np.sin(th)) * 2.0, 0, 1)
		rgb *= (1.0 - 0.6 * soot)[..., None]
	# rusty rebar stub sticking out
	if rng.uniform() < 0.3:
		th = rng.uniform(0, 2 * np.pi)
		u = x * np.cos(th) + y * np.sin(th)
		v = -x * np.sin(th) + y * np.cos(th)
		bar = (np.abs(v) < 0.05) & (u > 0.0) & (u < rng.uniform(0.85, 0.98))
		rgb[bar] = np.array([0.32, 0.2, 0.13]) * (0.6 + 0.5 * np.clip(1.0 - np.abs(v[bar]) / 0.05, 0, 1))[..., None]
		inside = np.maximum(inside, bar.astype(np.float32))
	img = np.concatenate([np.clip(rgb, 0, 1), inside[..., None]], -1)
	# box downsample
	img = img.reshape(CELL, SS, CELL, SS, 4).mean((1, 3))
	# premultiply-safe: colour of empty texels = average piece colour (no dark fringes in the mips)
	m = img[..., 3:4]
	avg = (img[..., :3] * m).sum((0, 1)) / max(m.sum(), 1e-3)
	img[..., :3] = np.where(m > 0.01, img[..., :3] / np.maximum(m, 1e-3) * np.minimum(m * 4, 1) + avg * (1 - np.minimum(m * 4, 1)), avg)
	return np.clip(img, 0, 1)


def main():
	ap = argparse.ArgumentParser()
	ap.add_argument("--out", default=os.path.join(os.path.dirname(__file__), "../../assets/generalsx-big/Art/Textures"))
	ap.add_argument("--preview")
	a = ap.parse_args()
	atlas = np.zeros((CELL * SIDE, CELL * SIDE, 4), np.float32)
	for i in range(SIDE * SIDE):
		atlas[(i // SIDE) * CELL:(i // SIDE + 1) * CELL, (i % SIDE) * CELL:(i % SIDE + 1) * CELL] = piece(1000 + i)
	img = Image.fromarray((atlas * 255 + 0.5).astype(np.uint8), "RGBA")
	save_dds(img, os.path.join(a.out, "GXChunkFB.dds"), levels=4)
	if a.preview:
		bg = Image.new("RGBA", img.size, (70, 90, 60, 255))
		Image.alpha_composite(bg, img).convert("RGB").resize((CELL * SIDE * 2,) * 2).save(a.preview)


if __name__ == "__main__":
	main()
