#!/usr/bin/env python3
"""
GeneralsX @feature dhaap 18/12/2026 Animated smoke and fire sprites (flipbooks) for ModernProjectiles.
GeneralsX @tweak dhaap 26/12/2026 Four times the pixels, finer billows, fire stored as heat + density (user report: blocky explosions).

Runs small 3D fluid simulations (MacCormack advection, FFT pressure projection) and ray-marches them into sprite atlases.
Everything is generated here: no third-party art.

  GXSmokeFB.dds  16x16 cells: 4 variants x 64 frames. RGB = baked light (self shadow), A = opacity. Alpha blended.
  GXBlastFB.dds   8x8  cells: 4 variants x 16 frames. A = heat (the colour ramp is in SoftParticlePS), G = opacity: burning gas
                  that also hides what is behind it. DXT5 keeps A smooth, so the orange gradients have no 4x4 blocks.
                  Only the soft particle shader can draw it; without it the game uses GXFireFB.dds (RGB on black, additive).
  GXSparkFB.dds   4x4  cells: sparks and glowing splinters, from a dot to a long streak along +x (cell chosen by speed).

A variant's frames run from the birth to the death of a particle; the game blends neighbouring frames. Usage:
  make_flipbooks.py [--kind smoke|blast|spark|all] [--out DIR] [--preview DIR]     (numpy, scipy, numba, Pillow)
"""

import argparse
import os
import struct

import numba as nb
import numpy as np
import scipy.fft as sf
from PIL import Image
from scipy.ndimage import gaussian_filter

N = 112			# simulation grid (cube)
R = 320			# render grid across the picture
RZ = 160		# render steps in depth
CELL = 256		# sprite cell in the atlas
VARIANTS = 4
KINDS = {"smoke": dict(frames=64, side=16, file="GXSmokeFB.dds"), "blast": dict(frames=16, side=8, file="GXBlastFB.dds")}
W = -1			# FFT threads
REST = 14		# steps before a set of noise coordinates starts over


def noise(n, seed, beta, lo=2.0):
	"""tileable random volume with a power-law spectrum, zero mean, unit deviation"""
	rng = np.random.default_rng(seed)
	f = sf.rfftn(rng.standard_normal((n, n, n)).astype(np.float32), workers=W)
	k = np.sqrt(sum(np.meshgrid(*[q ** 2 for q in (sf.fftfreq(n) * n, sf.fftfreq(n) * n, sf.rfftfreq(n) * n)], indexing="ij", sparse=True)))
	k[0, 0, 0] = 1.0
	f *= np.where(k < lo, 0.0, k ** (-beta))
	v = sf.irfftn(f, s=(n, n, n), workers=W).astype(np.float32)
	return (v - v.mean()) / v.std()


def smooth(a, b, x):
	t = np.clip((x - a) / (b - a), 0.0, 1.0)
	return t * t * (3.0 - 2.0 * t)


@nb.njit(fastmath=True)
def tri(q, x, y, z, wrap):
	n = q.shape[0]
	if wrap:
		x -= np.floor(x / n) * n; y -= np.floor(y / n) * n; z -= np.floor(z / n) * n
	else:
		x = min(max(x, 0.0), n - 1.001); y = min(max(y, 0.0), n - 1.001); z = min(max(z, 0.0), n - 1.001)
	i, j, k = int(x), int(y), int(z)
	fx, fy, fz = x - i, y - j, z - k
	i %= n; j %= n; k %= n
	a, b, c = (i + 1) % n, (j + 1) % n, (k + 1) % n
	return ((q[i, j, k] * (1 - fz) + q[i, j, c] * fz) * (1 - fy) + (q[i, b, k] * (1 - fz) + q[i, b, c] * fz) * fy) * (1 - fx) \
		+ ((q[a, j, k] * (1 - fz) + q[a, j, c] * fz) * (1 - fy) + (q[a, b, k] * (1 - fz) + q[a, b, c] * fz) * fy) * fx


@nb.njit(parallel=True, fastmath=True)
def carry(q, v, s):
	"""semi-Lagrangian step of a field; s = time step in cells"""
	n = q.shape[0]
	out = np.empty_like(q)
	for i in nb.prange(n):
		for j in range(n):
			for k in range(n):
				out[i, j, k] = tri(q, i - v[0, i, j, k] * s, j - v[1, i, j, k] * s, k - v[2, i, j, k] * s, False)
	return out


def mac(q, v, s):
	"""MacCormack: gives back the detail that the plain step smears, limited to the range around the old value"""
	a = carry(q, v, s)
	c = a + 0.5 * (q - carry(a, v, -s))
	return np.clip(c, a - 0.12, a + 0.12)


class Sim:
	"""axes: 0 = up, 1 = right, 2 = toward the viewer; the domain is [-1, 1]"""

	def __init__(self, seed, kind):
		rng = np.random.default_rng(1000 + seed)
		ax = (np.arange(N, dtype=np.float32) + 0.5) / N * 2 - 1
		g = np.stack(np.meshgrid(ax, ax, ax, indexing="ij"))
		self.k = np.meshgrid(sf.fftfreq(N) * N * np.pi, sf.fftfreq(N) * N * np.pi, sf.rfftfreq(N) * N * np.pi, indexing="ij", sparse=True)
		self.k2 = sum(q ** 2 for q in self.k)
		self.k2[0, 0, 0] = 1.0
		self.v = np.stack([noise(N, seed * 10 + i, 2.2) for i in range(3)]) * (0.55 if kind == "smoke" else 0.75)
		d = np.zeros((N, N, N), np.float32)
		# a cluster of lumps, each thrown its own way: lobes and gaps, never a ball
		for _ in range(16 if kind == "smoke" else 13):
			c = rng.normal(0, 1, 3); c /= np.linalg.norm(c)
			c *= rng.uniform(0.08, 0.34)
			r = rng.uniform(0.15, 0.26)
			b = smooth(1.25, 0.55, np.sqrt(sum((g[i] - c[i]) ** 2 for i in range(3))) / r)
			d = np.maximum(d, b)
			for i in range(3):
				self.v[i] += b * c[i] * rng.uniform(1.0, 4.0)
		self.d = np.clip(d * (1.0 + 0.22 * noise(N, seed * 10 + 8, 1.6)), 0, 1).astype(np.float32)
		self.t = self.d.copy()
		self.g = g
		# two sets of noise coordinates, started over in turns: one set alone is stretched into sheets
		self.rest = [g.copy(), g + np.float32(0.37)]
		self.age = [0, REST // 2]
		self.rng = rng
		self.seed = seed * 100
		self.steps = 0
		self.v = self.v.astype(np.float32)
		self.project(0.0)

	def project(self, source):
		"""divergence of the gas = source x its density (expansion)"""
		f = [sf.rfftn(q, workers=W) for q in self.v]
		div = sum(1j * k * q for k, q in zip(self.k, f))
		if source:
			div = div - sf.rfftn((self.d * source).astype(np.float32), workers=W)
		p = div / -self.k2
		p[0, 0, 0] = 0.0
		self.v = np.stack([sf.irfftn(q - 1j * k * p, s=(N, N, N), workers=W) for k, q in zip(self.k, f)]).astype(np.float32)

	def confine(self, eps, dt):
		"""vorticity confinement: gives back the small eddies the grid eats"""
		g = [np.gradient(q, 2.0 / N) for q in self.v]
		w = np.stack([g[2][1] - g[1][2], g[0][2] - g[2][0], g[1][0] - g[0][1]])
		m = np.sqrt((w ** 2).sum(0))
		e = np.stack(np.gradient(m, 2.0 / N))
		e /= np.sqrt((e ** 2).sum(0)) + 1e-3
		self.v += (eps * dt * 2.0 / N) * np.stack([e[1] * w[2] - e[2] * w[1], e[2] * w[0] - e[0] * w[2], e[0] * w[1] - e[1] * w[0]]).astype(np.float32)

	def weight(self):
		"""share of the first noise set: none at the moment it starts over"""
		return np.float32(1.0 - abs(2.0 * self.age[0] / REST - 1.0))

	def step(self, dt, source, buoy, drag, cool, stir):
		self.v[0] += dt * buoy * self.t
		# small eddies the grid cannot make by itself: a new kick every few steps
		if self.steps % 3 == 0:
			f = np.stack([noise(N, self.seed + self.steps * 3 + i, 1.5, lo=5.0) for i in range(3)])
			self.v += f * (self.d * np.float32(dt * stir))
		self.steps += 1
		self.confine(7.0, dt)
		self.v *= np.exp(-drag * dt)
		self.project(source)
		# stay with the cloud: the sprite must not wander out of its cell
		self.v -= ((self.v * self.d).sum((1, 2, 3)) / (self.d.sum() + 1e-3))[:, None, None, None]
		s = dt * N / 2
		v = np.ascontiguousarray(self.v)
		self.d = np.clip(mac(self.d, v, s), 0, 1)
		self.t = np.clip(mac(self.t, v, s), 0, 1) * np.float32(np.exp(-cool * dt))
		for i in range(2):
			self.age[i] += 1
			if self.age[i] >= REST:
				self.age[i] = 0
				self.rest[i] = self.g + self.rng.uniform(-1, 1, (3, 1, 1, 1)).astype(np.float32)
			else:
				self.rest[i] = np.stack([carry(q, v, s) for q in self.rest[i]])
		self.v = np.stack([carry(q, v, s) for q in v])


@nb.njit(parallel=True, fastmath=True)
def sample(d, t, ra, rb, wa, vol, fine):
	"""the gas on the render grid + noise carried along by it: billows that curl and stretch instead of sliding (3 octaves)"""
	n, m = d.shape[0], vol.shape[0]
	D = np.empty((R, R, RZ), np.float32); T = np.empty_like(D); X = np.zeros_like(D)
	for i in nb.prange(R):
		x = (i + 0.5) / R * n - 0.5
		for j in range(R):
			y = (j + 0.5) / R * n - 0.5
			for k in range(RZ):
				z = (k + 0.5) / RZ * n - 0.5
				q = tri(d, x, y, z, False)
				D[i, j, k] = q
				T[i, j, k] = tri(t, x, y, z, False)
				if q < 0.004:
					continue
				o1 = o2 = o3 = 0.0
				for h in range(2):
					rs, w = (ra, wa) if h == 0 else (rb, 1.0 - wa)
					if w < 0.01:
						continue
					w = w / np.sqrt(wa * wa + (1.0 - wa) * (1.0 - wa))		# two noises averaged are weaker: keep the contrast
					a, b, c = (tri(rs[0], x, y, z, False) * 0.5 + 0.5) * m, (tri(rs[1], x, y, z, False) * 0.5 + 0.5) * m, (tri(rs[2], x, y, z, False) * 0.5 + 0.5) * m
					o1 += w * tri(vol, a, b, c, True)
					o2 += w * tri(vol, a * 2.17 + 31.0, b * 2.17 + 7.0, c * 2.17 + 53.0, True)
					o3 += w * tri(vol, a * 4.6 + 11.0, b * 4.6 + 71.0, c * 4.6 + 23.0, True)
				# ridged octaves: round billows with sharp creases between them (cauliflower), not grain
				X[i, j, k] = 0.62 * o1 + 0.52 * (0.4 + 0.6 * fine) * (abs(o2) * 1.6 - 1.25) + 0.30 * fine * (abs(o3) * 1.6 - 1.25)
	return D, T, X


@nb.njit(parallel=True, fastmath=True)
def march(ext, val, floor):
	"""front to back (the viewer is at the high end of axis 2): opacity and opacity-weighted value"""
	A = np.empty((R, R), np.float32); V = np.empty((R, R), np.float32)
	for i in nb.prange(R):
		for j in range(R):
			tr = 1.0; s = 0.0
			for k in range(RZ - 1, -1, -1):
				e = ext[i, j, k]
				if e < 1e-5:
					continue
				a = tr * (1.0 - np.exp(-e))
				s += a * val[i, j, k]; tr *= np.exp(-e)
				if tr < floor:
					break
			A[i, j] = 1.0 - tr; V[i, j] = s
	return A, V


@nb.njit(parallel=True, fastmath=True)
def shade(ext):
	"""optical depth toward a sun high up, a little to the viewer's side"""
	out = np.zeros_like(ext)
	for j in nb.prange(R):
		for i in range(R - 2, -1, -1):
			for k in range(RZ):
				kk = k + 1 if (i % 4 == 0 and k < RZ - 1) else k
				out[i, j, k] = out[i + 1, j, kk] + ext[i, j, k]
	return out


def half(q):
	"""filtered reduction of the render grid to the cell"""
	return np.asarray(Image.fromarray(q.astype(np.float32), "F").resize((CELL, CELL), Image.LANCZOS))


def edge():
	"""fade to nothing before the cell border (neighbouring cells, mip levels)"""
	ax = np.abs((np.arange(R) + 0.5) / R * 2 - 1)
	e = smooth(0.97, 0.80, ax)
	return (e[:, None] * e[None, :]).astype(np.float32)


EDGE = edge()


def spread(val, alpha):
	"""value where there is gas, its blurred neighbourhood outside: filtering never picks up black"""
	ga, gv = gaussian_filter(alpha, 5.0) + 1e-4, gaussian_filter(val, 5.0)
	m = smooth(0.02, 0.15, alpha)
	return np.where(alpha > 0.02, val / np.maximum(alpha, 1e-4), gv / ga) * m + (gv / ga) * (1 - m)


OMEGA0 = np.array([0.0, 0.89, 0.45], np.float32)	# (right, up, toward the viewer): the light of the plain picture (RGB, shade())
OMEGA0 /= np.linalg.norm(OMEGA0)
LM_SCALE = 1.0		# GXSmokeLM stores 0.5 + LM_SCALE * b


def six_way(rho):
	"""light reaching every cell from the six axis directions: (+right, -right, +up, -up, +viewer, -viewer)"""
	sx, sz = np.float32(2.0 / R), np.float32(2.0 / RZ)
	tau = [np.cumsum(rho[:, ::-1], 1)[:, ::-1] * sx, np.cumsum(rho, 1) * sx,
		np.cumsum(rho[::-1], 0)[::-1] * sx, np.cumsum(rho, 0) * sx,
		np.cumsum(rho[:, :, ::-1], 2)[:, :, ::-1] * sz, np.cumsum(rho, 2) * sz]
	# single scattering + a broad share that has bounced around inside + a floor
	# the blur: a sun is a disc and light scatters sideways; straight rays alone draw streaks through thin smoke
	return [gaussian_filter((0.10 + 0.72 * np.exp(-9.0 * t) + 0.18 * np.exp(-2.0 * t)).astype(np.float32), (3.0, 3.0, 1.5)) for t in tau]


def render_smoke(sim, age, vol):
	# GeneralsX @feature dhaap 28/12/2026 (blind review: "smoke is unlit, flat single value") the light is no longer baked from one
	# direction: the cloud is lit from six sides and the result is stored as a mean and a direction vector (first order),
	#   light(w) = DC + b . w      (w = direction to the light in the sprite's frame: right, up, toward the viewer)
	# GXSmokeFB RGB = the plain picture lit from OMEGA0 as before (about light(OMEGA0)), GXSmokeLM = b: the lit particle
	# program takes DC = RGB - b . OMEGA0 and lights the puff from the real sun, the sky and nearby fire.
	# thin old smoke loses its fine folds: on a small puff they read as grain
	d, _, n = sample(sim.d, sim.t, sim.rest[0], sim.rest[1], sim.weight(), vol, np.float32(0.9 - 0.8 * age))
	# thick and closed when young; the noise eats holes and torn edges into it as it ages
	cut = 0.12 + 0.26 * age
	rho = smooth(cut, cut + 0.36 + 0.34 * age, d * (1.05 + 0.1 * age) + 0.20 * n * (1.25 - 0.35 * age) * smooth(0.0, 0.2, d))
	rho = (rho * np.sqrt(d) * (1.0 - 0.60 * age)).astype(np.float32)
	dz = 2.0 / RZ
	soft = gaussian_filter(rho, (8, 8, 4))
	crease = (0.45 + 0.75 * np.exp(-2.0 * soft)).astype(np.float32)		# creases between the billows are dark
	ext = (11.0 * dz * rho).astype(np.float32)
	alpha, e = None, []
	for light in six_way(rho):
		alpha, lum = march(ext, light * crease, 0.004)
		e.append(spread(lum, alpha))
	dc = sum(e) / 6.0
	b = np.stack([e[0] - e[1], e[2] - e[3], e[4] - e[5]], -1) * 0.5
	# the plain picture is the one this script always made (lit from above, a little from the viewer's side): with
	# ModernSmokeLighting off the smoke looks as it did before the light vectors
	top = shade(rho * np.float32(2.0 / R))
	light = (0.22 + 0.64 * np.exp(-9.0 * top) + 0.16 * np.exp(-2.0 * top)) * crease
	alpha, lum = march(ext, light.astype(np.float32), 0.004)
	col = spread(lum, alpha)
	col = np.clip(col * 0.74 / ((col * alpha).sum() / (alpha.sum() + 1e-3)), 0, 1)	# the tint sets the mean brightness
	fit = dc + (b * OMEGA0).sum(-1)
	k = 0.74 / ((fit * alpha).sum() / (alpha.sum() + 1e-3))		# the vectors on the same scale as the picture
	c, a = half(col), half(alpha * EDGE)
	lm = np.stack([half(0.5 + LM_SCALE * k * b[..., i]) for i in range(3)], -1)
	return np.clip(np.stack([c, c, c, a], -1)[::-1], 0, 1), np.clip(lm[::-1], 0, 1)


def render_blast(sim, age, vol):
	d, t, n = sample(sim.d, sim.t, sim.rest[0], sim.rest[1], sim.weight(), vol, np.float32(1.0))
	cut = 0.10 + 0.52 * age ** 1.5
	rho = smooth(cut, cut + 0.46, d + 0.17 * n * smooth(0.0, 0.15, d)).astype(np.float32)
	deep = gaussian_filter(rho, (9, 9, 5))
	# hot inside and in the creases; the crests cool first and carry soot, more of it as the gas burns out
	t = t / (d + 0.06)		# temperature of the gas itself: thin edges are as hot as the middle, no dark outline
	heat = t * (1.00 - 0.30 * age) - (0.16 + 0.24 * age) * n - (0.02 + 0.62 * age ** 1.1) + 0.30 * (deep - 0.55)
	heat = np.clip(heat, 0.0, 1.0).astype(np.float32)
	alpha, h = march(((17.0 - 6.0 * age) * rho * 2.0 / RZ).astype(np.float32), heat, 0.004)
	a = alpha * EDGE * (1.0 - smooth(0.50, 1.0, np.float32(age)))
	z = np.zeros((CELL, CELL), np.float32)
	return np.clip(np.stack([z, half(a), z, half(spread(h, alpha))], -1)[::-1], 0, 1)


CACHE = None	# --cache DIR: rendered cells are kept there (the simulation is the slow part; packing can then be redone alone)


def run(kind, variant):
	frames = KINDS[kind]["frames"]
	path = os.path.join(CACHE, "%s%d.npz" % (kind, variant)) if CACHE else None
	if path and os.path.exists(path):
		z = np.load(path)
		return list(zip(z["c"], z["l"])) if "l" in z else list(z["c"])
	out = run_sim(kind, variant)
	if path:
		os.makedirs(CACHE, exist_ok=True)
		if kind == "smoke":
			np.savez_compressed(path, c=np.stack([c[0] for c in out]).astype(np.float16), l=np.stack([c[1] for c in out]).astype(np.float16))
		else:
			np.savez_compressed(path, c=np.stack(out).astype(np.float16))
	return out


def run_sim(kind, variant):
	frames = KINDS[kind]["frames"]
	sim = Sim(7 + variant * 13 + (500 if kind == "blast" else 0), kind)
	vol = noise(128, 90 + variant, 1.9, lo=4.0)
	out = []
	for f in range(frames):
		age = f / (frames - 1)
		out.append((render_smoke if kind == "smoke" else render_blast)(sim, age, vol))		# smoke: (cell, light vectors)
		for _ in range(1 if kind == "smoke" else 3):
			if kind == "smoke":
				sim.step(0.030, 4.2 * np.exp(-5.0 * age), 0.35, 0.5 + 1.0 * age, 1.2, 1.6)
			else:
				sim.step(0.020, 5.2 * np.exp(-4.5 * age), 0.9, 0.9, 0.40, 3.2)
	return out


def sparks():
	"""4 rows of 4: from a glowing splinter to a long thin streak, the head at +x, a cooling tail"""
	rng = np.random.default_rng(5)
	n = 4 * CELL // 2
	cells = []
	for i in range(16):
		f, s = (i // 4) / 3.0, n
		y, x = np.meshgrid((np.arange(s) + 0.5) / s * 2 - 1, (np.arange(s) + 0.5) / s * 2 - 1, indexing="ij")
		length = 0.12 + 0.68 * f					# half length
		wid = rng.uniform(0.050, 0.085) * (1.0 - 0.45 * f)
		u = np.clip((x + length) / (2 * length), 0, 1)
		bend = 0.05 * f * rng.uniform(-1, 1) * (1 - u) ** 2 + (1 - f) * 0.05 * np.sin(6 * x + rng.uniform(0, 6))
		over = np.maximum(np.abs(x) - length, 0)
		r = np.sqrt((y - bend) ** 2 + over ** 2) / (wid * (0.30 + 0.70 * u ** 0.6))
		I = np.exp(-r ** 2 * 1.4) * (0.10 + 0.90 * u ** 1.5) + 0.10 * np.exp(-r * 0.9) * u
		I *= smooth(0.95, 0.70, np.maximum(np.abs(x), np.abs(y)))
		col = np.stack([np.clip(1.25 * I, 0, 1), np.clip(1.15 * I ** 1.35, 0, 1), np.clip(I ** 2.3, 0, 1)], -1)
		im = Image.fromarray((col * 255 + 0.5).astype(np.uint8)).resize((CELL // 2, CELL // 2), Image.BOX)
		a = np.asarray(im).astype(np.float32) / 255
		cells.append(np.concatenate([a, a.max(-1, keepdims=True)], -1))
	return cells


def atlas(side, cells):
	c = cells[0].shape[0]
	img = np.zeros((side * c, side * c, 4), np.float32)
	for i, q in enumerate(cells):
		y, x = divmod(i, side)
		img[y * c:(y + 1) * c, x * c:(x + 1) * c] = q
	return Image.fromarray((img * 255 + 0.5).astype(np.uint8), "RGBA")


def dxt5(px):
	"""GeneralsX @build dhaap 28/12/2026 DXT5 blocks of an RGBA image (uint8, sides multiples of 4), in numpy: the result does not
	depend on the Pillow version (9.x writes no DXT5 at all). Colour: end points at the extremes along the block's main axis;
	alpha: end points at its range, 8 steps."""
	h, w = px.shape[:2]
	blk = px.reshape(h // 4, 4, w // 4, 4, 4).transpose(0, 2, 1, 3, 4).reshape(-1, 16, 4)
	return b"".join(dxt5_blocks(blk[i:i + 65536]) for i in range(0, len(blk), 65536))		# in parts: the working arrays are a hundred times the picture


def dxt5_blocks(blk):
	blk = blk.astype(np.float32)
	rgb, al = blk[..., :3], blk[..., 3]
	n = len(blk)
	# main axis of the colours of a block (power iteration on the covariance)
	d = rgb - rgb.mean(1, keepdims=True)
	cov = np.einsum("nij,nik->njk", d, d)
	ax = np.tile(np.array([0.5, 1.0, 0.5], np.float32), (n, 1))
	for _ in range(4):
		ax = np.einsum("njk,nk->nj", cov, ax)
		ax /= np.linalg.norm(ax, axis=1, keepdims=True) + 1e-6
	t = np.einsum("nij,nj->ni", d, ax)
	rows = np.arange(n)
	e0, e1 = rgb[rows, t.argmax(1)], rgb[rows, t.argmin(1)]

	def to565(c):
		c = np.clip(np.rint(c * np.array([31, 63, 31], np.float32) / 255.0), 0, [31, 63, 31]).astype(np.uint32)
		return (c[:, 0] << 11) | (c[:, 1] << 5) | c[:, 2]

	def from565(v):
		return np.stack([((v >> 11) & 31) * (255.0 / 31), ((v >> 5) & 63) * (255.0 / 63), (v & 31) * (255.0 / 31)], -1).astype(np.float32)

	c0, c1 = to565(e0), to565(e1)
	swap = c0 < c1
	c0, c1 = np.where(swap, c1, c0), np.where(swap, c0, c1)		# c0 >= c1: the four colour form (equal: every index 0)
	p0, p1 = from565(c0), from565(c1)
	pal = np.stack([p0, p1, (2 * p0 + p1) / 3, (p0 + 2 * p1) / 3], 1)
	idx = ((rgb[:, :, None, :] - pal[:, None, :, :]) ** 2).sum(-1).argmin(-1).astype(np.uint32)
	idx[c0 == c1] = 0
	bits = (idx << (2 * np.arange(16, dtype=np.uint32))).sum(1).astype(np.uint32)
	a0, a1 = al.max(1), al.min(1)
	k = np.arange(1, 7, dtype=np.float32)
	apal = np.concatenate([a0[:, None], a1[:, None], ((7 - k) * a0[:, None] + k * a1[:, None]) / 7], 1)
	aidx = np.abs(al[:, :, None] - apal[:, None, :]).argmin(-1).astype(np.uint64)
	aidx[a0 == a1] = 0
	abits = (aidx << (3 * np.arange(16, dtype=np.uint64))).sum(1).astype(np.uint64)
	out = np.zeros((n, 16), np.uint8)
	out[:, 0], out[:, 1] = a0.astype(np.uint8), a1.astype(np.uint8)
	for i in range(6):
		out[:, 2 + i] = ((abits >> np.uint64(8 * i)) & np.uint64(255)).astype(np.uint8)
	out[:, 8], out[:, 9], out[:, 10], out[:, 11] = c0 & 255, c0 >> 8, c1 & 255, c1 >> 8
	for i in range(4):
		out[:, 12 + i] = (bits >> (8 * i)) & 255
	return out.tobytes()


def save_dds(img, path, levels=6):
	"""DXT5 with mip levels down to 8 px cells (smaller ones would mix neighbouring cells)"""
	w, h = img.size
	hdr = bytearray(128)
	struct.pack_into("<4sIIIIIII", hdr, 0, b"DDS ", 124, 0x1 | 0x2 | 0x4 | 0x1000 | 0x20000 | 0x80000, h, w, w * h, 0, levels)	# caps, height, width, pixel format, mip count, linear size
	struct.pack_into("<II4s", hdr, 76, 32, 0x4, b"DXT5")		# DDPF_FOURCC
	struct.pack_into("<I", hdr, 108, 0x401008)				# texture | mipmap | complex
	data = b""
	for i in range(levels):
		data += dxt5(np.asarray(img.resize((w >> i, h >> i), Image.BOX).convert("RGBA")))
	with open(path, "wb") as f:
		f.write(bytes(hdr) + data)


# preview only: the same ramp as BlastRamp() in SoftParticlePS
RAMP_T = [0.0, 0.10, 0.25, 0.42, 0.60, 0.80, 1.0]
RAMP = np.array([[0.060, 0.053, 0.048], [0.09, 0.050, 0.035], [0.36, 0.075, 0.02], [0.86, 0.27, 0.05], [1.0, 0.52, 0.15], [1.0, 0.78, 0.40], [1.0, 0.95, 0.78]])


def preview(kind, cells, path):
	"""moments of each variant on sand and on dark ground, as the game would blend them"""
	frames = KINDS[kind]["frames"]
	pick = [int(round(q * (frames - 1))) for q in (0.0, 0.07, 0.14, 0.27, 0.4, 0.55, 0.7, 0.85)]
	rows = []
	for v in range(len(cells) // frames):
		row = []
		for p in pick:
			c = cells[v * frames + p]
			bg = np.array([0.66, 0.58, 0.45]) if v % 2 == 0 else np.array([0.16, 0.17, 0.15])
			if kind == "smoke":
				a, col = c[..., 3:], c[..., :3]
			else:
				a, col = c[..., 1:2], np.stack([np.interp(c[..., 3], RAMP_T, RAMP[:, i]) for i in range(3)], -1)
			row.append(bg * (1 - a) + col * a)
		rows.append(np.concatenate(row, 1))
	Image.fromarray((np.clip(np.concatenate(rows, 0), 0, 1) * 255).astype(np.uint8)).save(path)



def preview_lit(cells, lms, path):
	"""the lit program's result for a few sun directions (rows): from the left, from above, from behind, low from the right"""
	frames = KINDS["smoke"]["frames"]
	pick = [int(round(q * (frames - 1))) for q in (0.0, 0.1, 0.25, 0.4, 0.6, 0.8)]
	suns = [(-0.8, 0.5, 0.33), (0.0, 0.64, 0.77), (0.2, 0.5, -0.84), (0.9, 0.15, 0.4)]
	rows = []
	for w in suns:
		w = np.array(w, np.float32); w /= np.linalg.norm(w)
		row = []
		for p in pick:
			c, b = cells[p], (lms[p] - 0.5) / LM_SCALE
			dc = c[..., 0] - (b * OMEGA0).sum(-1)
			lit = 1.5 * np.maximum(dc + (b * w).sum(-1), 0.02) + 0.35 * (dc + 0.5 * b[..., 1])
			a = c[..., 3:]
			row.append(np.array([0.66, 0.58, 0.45]) * (1 - a) + (np.array([0.62, 0.60, 0.58]) * lit[..., None]) * a)
		rows.append(np.concatenate(row, 1))
	Image.fromarray((np.clip(np.concatenate(rows, 0), 0, 1) * 255).astype(np.uint8)).save(path)


def main():
	ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
	ap.add_argument("--kind", default="all")
	ap.add_argument("--variants", type=int, default=VARIANTS, help="fewer: preview only, nothing is written")
	ap.add_argument("--out", default=os.path.join(os.path.dirname(__file__), "../../assets/generalsx-big/Art/Textures"))
	ap.add_argument("--preview")
	ap.add_argument("--cache", help="keep the rendered cells here and reuse them")
	a = ap.parse_args()
	global CACHE
	CACHE = a.cache
	os.makedirs(a.out, exist_ok=True)
	if a.preview:
		os.makedirs(a.preview, exist_ok=True)
	if a.kind in ("spark", "all"):
		img = atlas(4, sparks())
		save_dds(img, os.path.join(a.out, "GXSparkFB.dds"), 5)
		if a.preview:
			img.convert("RGB").save(os.path.join(a.preview, "spark.png"))
	for k in KINDS:
		if a.kind not in (k, "all"):
			continue
		cells = [c for v in range(a.variants) for c in run(k, v)]
		lms = None
		if k == "smoke":
			cells, lms = [c[0] for c in cells], [c[1] for c in cells]
		if a.preview:
			preview(k, cells, os.path.join(a.preview, k + ".png"))
			if lms:
				preview_lit(cells, lms, os.path.join(a.preview, "smoke_lit.png"))
		if a.variants == VARIANTS:
			save_dds(atlas(KINDS[k]["side"], cells), os.path.join(a.out, KINDS[k]["file"]))
			if lms:
				# b: right in G, up in A (the two the eye sees most, DXT5 keeps both apart), toward the viewer in R and B; half size
				m = atlas(KINDS[k]["side"], [np.stack([q[..., 2], q[..., 0], q[..., 2], q[..., 1]], -1) for q in lms])
				save_dds(m.resize((m.width // 2, m.height // 2), Image.BOX), os.path.join(a.out, "GXSmokeLM.dds"), 5)


if __name__ == "__main__":
	main()
