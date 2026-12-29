#!/usr/bin/env python3
# GeneralsX @feature dhaap 27/12/2026 ModernEffekseer stage 1: builds our own Effekseer effects from this script.
#
# What it makes (all in assets/generalsx-big/Data/Effekseer/, packed into generalsx.big by the build):
#   gx_efk_glow.png, gx_efk_smoke.png, gx_efk_dust.png   procedural textures, drawn here (no outside art)
#   gx_test_burst.efkefc                a small explosion: flash, fireball, sparks, a dust ring on the ground, smoke
#
# How: the effect is described below as a nested dict, written as an Effekseer project in the editor's plain XML form
# (only values that differ from the editor's defaults are written), and the Effekseer editor is run WITHOUT its
# window to turn it into an .efkefc: that file holds the project (so it opens in the editor for hand tuning) and the
# runtime data the game loads. Nothing here comes from Effekseer's sample effects.
#
# The editor is a tool on the developer's machine, not part of the build: the .efkefc and the textures are checked in.
# Get it from the official release (https://github.com/effekseer/Effekseer/releases, 1.80.8, check SHA256SUMS), and on
# macOS copy Effekseer.app/Contents/Resources out of the disk image to a writable folder (it writes its settings beside
# itself). Then:
#
#   python3 scripts/tooling/effects/make_effekseer_effects.py --editor /path/to/Resources/Effekseer
#   python3 scripts/tooling/effects/make_effekseer_effects.py --textures-only       (no editor needed)
#
# Units: the game's world units (a tank is about 25 long), frames of 1/60 s, degrees. Effects are authored y-up, the
# game turns them z-up when it plays them (gxeffekseer.cpp). After exporting, the project the editor understood is read
# back from the .efkefc and compared with what was written: a misspelt setting is reported instead of silently dropped.
import argparse
import math
import os
import random
import struct
import subprocess
import sys
import zlib
from xml.sax.saxutils import escape

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import efkefc_dump  # noqa: E402

HERE = os.path.dirname(os.path.abspath(__file__))
OUT_DIR = os.path.normpath(os.path.join(HERE, "../../../assets/generalsx-big/Data/Effekseer"))
TOOL_VERSION = "1.80.8"


# ---------------------------------------------------------------------------------------------------------------------
# Textures
# ---------------------------------------------------------------------------------------------------------------------
def write_png(path, width, height, rgba):
	def chunk(tag, data):
		return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)

	raw = bytearray()
	stride = width * 4
	for y in range(height):
		raw.append(0)
		raw += rgba[y * stride:(y + 1) * stride]
	with open(path, "wb") as f:
		f.write(b"\x89PNG\r\n\x1a\n")
		f.write(chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0)))
		f.write(chunk(b"IDAT", zlib.compress(bytes(raw), 9)))
		f.write(chunk(b"IEND", b""))


def smoothstep(a, b, x):
	t = min(1.0, max(0.0, (x - a) / (b - a)))
	return t * t * (3.0 - 2.0 * t)


def make_glow(size=64):
	# A soft round light: white, alpha falling off smoothly to exactly 0 at the edge
	out = bytearray()
	c = (size - 1) * 0.5
	for y in range(size):
		for x in range(size):
			r = math.hypot(x - c, y - c) / c
			a = (1.0 - smoothstep(0.0, 1.0, r)) ** 1.6
			out += bytes((255, 255, 255, int(a * 255.0 + 0.5)))
	return size, size, out


def value_noise(size, cells, rng):
	grid = [[rng.random() for _ in range(cells + 1)] for _ in range(cells + 1)]
	out = [0.0] * (size * size)
	for y in range(size):
		fy = y * cells / size
		iy = int(fy)
		ty = fy - iy
		ty = ty * ty * (3.0 - 2.0 * ty)
		for x in range(size):
			fx = x * cells / size
			ix = int(fx)
			tx = fx - ix
			tx = tx * tx * (3.0 - 2.0 * tx)
			a = grid[iy][ix] + (grid[iy][ix + 1] - grid[iy][ix]) * tx
			b = grid[iy + 1][ix] + (grid[iy + 1][ix + 1] - grid[iy + 1][ix]) * tx
			out[y * size + x] = a + (b - a) * ty
	return out


def make_smoke(size=128, seed=7):
	# A billowing puff: several octaves of value noise, cut by a round falloff whose edge the noise breaks up.
	# Colour is a light grey with the lumps slightly shaded; the effect tints it.
	rng = random.Random(seed)
	octaves = [(value_noise(size, cells, rng), weight) for cells, weight in ((3, 0.5), (6, 0.27), (12, 0.15), (24, 0.08))]
	out = bytearray()
	c = (size - 1) * 0.5
	for y in range(size):
		for x in range(size):
			n = sum(layer[y * size + x] * w for layer, w in octaves)
			r = math.hypot(x - c, y - c) / c
			edge = 1.0 - smoothstep(0.35 + 0.45 * n, 0.98, r)
			a = edge * smoothstep(0.18, 0.62, n + 0.35 * (1.0 - r))
			shade = 0.72 + 0.28 * smoothstep(0.3, 0.75, n)
			v = int(255.0 * shade + 0.5)
			out += bytes((v, v, v, int(min(1.0, a) * 255.0 + 0.5)))
	return size, size, out


def make_dust(width=256, height=32, seed=11):
	# A band for rings: the picture runs once around the ring (u) and across its width (v). Soft towards both edges of
	# the width, lumpy along the ring, and the same at u = 0 and u = 1 so the ring closes without a seam.
	rng = random.Random(seed)
	rows = []
	for cells, weight in ((8, 0.55), (16, 0.3), (32, 0.15)):
		grid = [[rng.random() for _ in range(cells)] for _ in range(5)]
		rows.append((cells, weight, grid))
	out = bytearray()
	for y in range(height):
		v = y / (height - 1)
		band = math.sin(math.pi * v) ** 1.5
		for x in range(width):
			n = 0.0
			for cells, weight, grid in rows:
				fx = x * cells / width
				ix = int(fx)
				tx = fx - ix
				tx = tx * tx * (3.0 - 2.0 * tx)
				fy = v * 3.999
				iy = int(fy)
				ty = fy - iy
				a = grid[iy][ix % cells] + (grid[iy][(ix + 1) % cells] - grid[iy][ix % cells]) * tx
				b = grid[iy + 1][ix % cells] + (grid[iy + 1][(ix + 1) % cells] - grid[iy + 1][ix % cells]) * tx
				n += (a + (b - a) * ty) * weight
			alpha = band * (0.35 + 0.65 * smoothstep(0.25, 0.75, n))
			shade = int(255.0 * (0.8 + 0.2 * n) + 0.5)
			out += bytes((shade, shade, shade, int(alpha * 255.0 + 0.5)))
	return width, height, out


# ---------------------------------------------------------------------------------------------------------------------
# Project description helpers (names are the editor's own property names, Dev/Editor/EffekseerCore/Data)
# ---------------------------------------------------------------------------------------------------------------------
def rnd(lo, hi=None):
	"""A value with a random range (Center / Max / Min); one argument = a fixed value."""
	if hi is None:
		hi = lo
	return {"Center": (lo + hi) * 0.5, "Max": hi, "Min": lo}


def irnd(lo, hi=None):
	if hi is None:
		hi = lo
	return {"Center": (lo + hi) // 2, "Max": hi, "Min": lo}


def vec3(x, y, z):
	return {"X": x, "Y": y, "Z": z}


def colour(r, g, b, a):
	return {"R": r, "G": g, "B": b, "A": a}


def colour_rnd(r, g, b, a):
	return {"R": irnd(r), "G": irnd(g), "B": irnd(b), "A": irnd(a)}


BLEND, ADD = 1, 2			# AlphaBlendType
PVA = 1						# LocationValues / RotationValues: position, velocity, acceleration
SCALE_SINGLE_PVA, SCALE_SINGLE_EASING = 3, 4
COLOUR_EASING = 2			# StandardColorType / ring ColorType
RENDER_SPRITE, RENDER_RING = 2, 4
FAST_START, SLOW_START, SLOW_END = 30, -20, -30	# EasingStart / EasingEnd: how a change over the life is paced


def common(count, life_lo, life_hi, spawn_frames=0.0, delay=0.0):
	"""count instances of life_lo..life_hi frames, spawned over spawn_frames frames after delay."""
	out = {"MaxGeneration": {"Value": count}, "Life": irnd(life_lo, life_hi)}
	gen = {}
	if count > 1:
		gen["GenerationTime"] = rnd(max(spawn_frames / count, 0.001))
	if delay:
		gen["GenerationTimeOffset"] = rnd(delay)
	if gen:
		out["Generation"] = gen
	return out


MATERIAL_LIT = 7			# RendererCommonValues.Material "Lighting": takes the scene's sun and ambient light from the game


def render_common(texture, blend, emissive=1.0, fade_in=0.0, fade_out=0.0, lit=False):
	out = {}
	if lit:
		out["Material"] = MATERIAL_LIT
	out.update({"ColorTexture": texture, "Wrap": 1})
	if blend != BLEND:
		out["AlphaBlend"] = blend
	if emissive != 1.0:
		out["EmissiveScaling"] = emissive
	if fade_in:
		out["FadeInType"] = 1
		out["FadeIn"] = {"Frame": fade_in}
	if fade_out:
		out["FadeOutType"] = 1
		out["FadeOut"] = {"Frame": fade_out}
	return out


def easing(start, end, start_speed=0, end_speed=0):
	out = {"Start": start, "End": end}
	if start_speed:
		out["StartSpeed"] = start_speed
	if end_speed:
		out["EndSpeed"] = end_speed
	return out


def sprite(start, end, start_speed=0):
	# the colour of the whole particle over its life (since 1.7 this lives beside the sprite settings, not in them)
	return {"Type": RENDER_SPRITE, "ColorAll": {"Type": COLOUR_EASING, "Easing": easing(start, end, start_speed)}}


def burst_effect():
	glow = "gx_efk_glow.png"
	smoke = "gx_efk_smoke.png"
	dust = "gx_efk_dust.png"
	flash = {
		"Name": "Flash",
		"CommonValues": common(1, 7, 7),
		"LocationValues": {"Fixed": {"Location": vec3(0, 5, 0)}},
		"ScalingValues": {"Type": SCALE_SINGLE_EASING, "SingleEasing": {"Start": rnd(16), "End": rnd(58)}},
		"RendererCommonValues": render_common(glow, ADD, emissive=2.0),
		"DrawingValues": sprite(colour_rnd(255, 236, 196, 255), colour_rnd(255, 150, 60, 0)),
	}
	fire = {
		"Name": "Fireball",
		"CommonValues": common(16, 22, 40, spawn_frames=4),
		"LocationValues": {"Type": PVA, "PVA": {
			"Location": {"X": rnd(-3, 3), "Y": rnd(2, 6), "Z": rnd(-3, 3)},
			"Velocity": {"X": rnd(-0.85, 0.85), "Y": rnd(0.45, 1.5), "Z": rnd(-0.85, 0.85)},
			"Acceleration": {"X": rnd(0), "Y": rnd(-0.03, -0.012), "Z": rnd(0)}}},
		"RotationValues": {"Type": PVA, "PVA": {
			"Rotation": {"X": rnd(0), "Y": rnd(0), "Z": rnd(0, 360)},
			"Velocity": {"X": rnd(0), "Y": rnd(0), "Z": rnd(-1.6, 1.6)}}},
		"ScalingValues": {"Type": SCALE_SINGLE_PVA, "SinglePVA": {
			"Scale": rnd(9, 13), "Velocity": rnd(0.5, 0.85), "Acceleration": rnd(-0.016, -0.01)}},
		"RendererCommonValues": render_common(smoke, ADD, emissive=1.5),
		"DrawingValues": sprite(colour_rnd(255, 214, 132, 255), colour_rnd(176, 52, 12, 0), SLOW_START),
	}
	sparks = {
		"Name": "Sparks",
		"CommonValues": common(28, 16, 40, spawn_frames=2),
		"LocationValues": {"Type": PVA, "PVA": {
			"Location": {"X": rnd(-1.5, 1.5), "Y": rnd(2, 4), "Z": rnd(-1.5, 1.5)},
			"Velocity": {"X": rnd(-2.1, 2.1), "Y": rnd(1.0, 3.3), "Z": rnd(-2.1, 2.1)},
			"Acceleration": {"X": rnd(0), "Y": rnd(-0.1, -0.075), "Z": rnd(0)}}},
		"ScalingValues": {"Type": SCALE_SINGLE_EASING, "SingleEasing": {"Start": rnd(1.4, 2.4), "End": rnd(0.3, 0.6)}},
		"RendererCommonValues": render_common(glow, ADD, emissive=2.6),
		"DrawingValues": sprite(colour_rnd(255, 222, 150, 255), colour_rnd(255, 96, 24, 0)),
	}
	# The ring lies on the ground (the node is turned 90 degrees about x: a ring is drawn in its xy plane) and runs
	# outward fast, slowing down, as low dust
	ring_colour_edge = colour(240, 226, 204, 0)
	ring = {
		"Name": "DustRing",
		"CommonValues": common(1, 50, 50),
		"LocationValues": {"Fixed": {"Location": vec3(0, 1.5, 0)}},
		"RotationValues": {"Fixed": {"Rotation": vec3(90, 0, 0)}},
		"RendererCommonValues": render_common(dust, BLEND, lit=True),
		"DrawingValues": {"Type": RENDER_RING, "Ring": {
			"VertexCount": 48,
			"Outer": 2, "Outer_Easing": easing({"X": rnd(6), "Y": rnd(0)}, {"X": rnd(46), "Y": rnd(0)}, FAST_START, SLOW_END),
			"Inner": 2, "Inner_Easing": easing({"X": rnd(1), "Y": rnd(0)}, {"X": rnd(30), "Y": rnd(0)}, FAST_START, SLOW_END),
			"CenterRatio_Fixed": 0.6,
			"OuterColor_Fixed": ring_colour_edge,
			"CenterColor": COLOUR_EASING,
			"CenterColor_Easing": easing(colour_rnd(240, 226, 204, 210), colour_rnd(240, 226, 204, 0)),
			"InnerColor_Fixed": ring_colour_edge,
		}},
	}
	smoke_node = {
		"Name": "Smoke",
		"CommonValues": common(22, 120, 180, spawn_frames=12, delay=6),
		"LocationValues": {"Type": PVA, "PVA": {
			"Location": {"X": rnd(-4, 4), "Y": rnd(3, 9), "Z": rnd(-4, 4)},
			"Velocity": {"X": rnd(-0.32, 0.32), "Y": rnd(0.2, 0.55), "Z": rnd(-0.32, 0.32)},
			"Acceleration": {"X": rnd(0.0006), "Y": rnd(-0.0016, -0.0008), "Z": rnd(0)}}},
		"RotationValues": {"Type": PVA, "PVA": {
			"Rotation": {"X": rnd(0), "Y": rnd(0), "Z": rnd(0, 360)},
			"Velocity": {"X": rnd(0), "Y": rnd(0), "Z": rnd(-0.35, 0.35)}}},
		"ScalingValues": {"Type": SCALE_SINGLE_PVA, "SinglePVA": {
			"Scale": rnd(10, 15), "Velocity": rnd(0.13, 0.21), "Acceleration": rnd(-0.0006, -0.0003)}},
		"RendererCommonValues": render_common(smoke, BLEND, fade_in=8, lit=True),
		"DrawingValues": sprite(colour_rnd(212, 202, 190, 160), colour_rnd(238, 234, 228, 0)),
	}
	# Drawn in this order: smoke behind the fire it came from
	return {"nodes": [ring, smoke_node, fire, sparks, flash], "end_frame": 190}


# ---------------------------------------------------------------------------------------------------------------------
# Stage 2 (29/12/2026): the effects the game plays (W3DEffekseer::burst). Scale 1 = a tank dying.
# ---------------------------------------------------------------------------------------------------------------------
BILLBOARD_DIRECTIONAL = 4	# the sprite's y axis lies along its flight
FOLLOW_WHEN_CREATED = 1		# LocationEffectType: born at the parent, then on its own
SOFT = {"SoftParticleParams": {"Enabled": True, "Distance": 5, "DistanceNear": 1, "DistanceNearOffset": 0}}


def pva(location, velocity, acceleration):
	"""each argument: three (lo, hi) pairs"""
	def vec(v):
		return {"X": rnd(*v[0]), "Y": rnd(*v[1]), "Z": rnd(*v[2])}
	return {"Type": PVA, "PVA": {"Location": vec(location), "Velocity": vec(velocity), "Acceleration": vec(acceleration)}}


def streaks(name, count, life, out, up, fall, width, length, glow, start, end):
	"""glowing fragments drawn as streaks along their flight, shorter as they slow down"""
	shrink = length[0] / life[1]
	node_sprite = sprite(colour_rnd(*start), colour_rnd(*end))
	node_sprite["Sprite"] = {"Billboard": BILLBOARD_DIRECTIONAL}
	return {
		"Name": name,
		"CommonValues": common(count, life[0], life[1], spawn_frames=1),
		"LocationValues": pva(((-0.6, 0.6), (0.2, 1.6), (-0.6, 0.6)), ((-out, out), up, (-out, out)), ((0, 0), (-1.15 * fall, -0.85 * fall), (0, 0))),
		"ScalingValues": {"Type": 1, "PVA": {
			"Scale": {"X": rnd(*width), "Y": rnd(*length), "Z": rnd(1)},
			"Velocity": {"X": rnd(0), "Y": rnd(-shrink, -0.6 * shrink), "Z": rnd(0)},
			"Acceleration": {"X": rnd(0), "Y": rnd(0), "Z": rnd(0)}}},
		"RendererCommonValues": render_common("gx_efk_glow.png", ADD, emissive=glow),
		"DrawingValues": node_sprite,
	}


def shock_ring(texture, blend, life, reach, colour_start, colour_end, emissive=1.0, lit=False, inner=0.3):
	edge_out = colour(colour_start[0], colour_start[1], colour_start[2], 0)
	ring = {
		"Name": "Ring",
		"CommonValues": common(1, life, life),
		"LocationValues": {"Fixed": {"Location": vec3(0, 1.8, 0)}},
		"RotationValues": {"Fixed": {"Rotation": vec3(90, 0, 0)}},
		"RendererCommonValues": render_common(texture, blend, emissive=emissive, lit=lit),
		"DrawingValues": {"Type": RENDER_RING, "Ring": {
			"VertexCount": 64,
			"Outer": 2, "Outer_Easing": easing({"X": rnd(6), "Y": rnd(0)}, {"X": rnd(reach), "Y": rnd(0)}, FAST_START, SLOW_END),
			"Inner": 2, "Inner_Easing": easing({"X": rnd(1), "Y": rnd(0)}, {"X": rnd(inner * reach), "Y": rnd(0)}, FAST_START, SLOW_END),
			"CenterRatio_Fixed": 0.6,
			"OuterColor_Fixed": edge_out,
			"CenterColor": COLOUR_EASING,
			"CenterColor_Easing": easing(colour_rnd(*colour_start), colour_rnd(*colour_end)),
			"InnerColor_Fixed": edge_out,
		}},
	}
	ring["AdvancedRendererCommonValuesValues"] = SOFT
	return ring


def fragment_with_trail(count):
	"""burning pieces on high arcs; each leaves its own thin smoke behind it in the air"""
	piece = streaks("Piece", count, (34, 60), 1.25, (1.3, 2.7), 0.075, (0.5, 0.8), (1.6, 2.6), 2.4, (255, 206, 128, 255), (220, 60, 12, 0))
	puff = {
		"Name": "PieceSmoke",
		"CommonValues": {"MaxGeneration": {"Infinite": True}, "Life": irnd(38, 62), "Generation": {"GenerationTime": rnd(0.5)},
			"LocationEffectType": FOLLOW_WHEN_CREATED, "RotationEffectType": 0, "ScaleEffectType": 0, "RemoveWhenParentIsRemoved": False},
		"LocationValues": pva(((-0.1, 0.1),) * 3, ((-0.03, 0.03), (0.01, 0.06), (-0.03, 0.03)), ((0, 0),) * 3),
		"RotationValues": {"Type": PVA, "PVA": {
			"Rotation": {"X": rnd(0), "Y": rnd(0), "Z": rnd(0, 360)}, "Velocity": {"X": rnd(0), "Y": rnd(0), "Z": rnd(-1, 1)}}},
		"ScalingValues": {"Type": SCALE_SINGLE_PVA, "SinglePVA": {"Scale": rnd(2.6, 3.8), "Velocity": rnd(0.05, 0.09), "Acceleration": rnd(0)}},
		"RendererCommonValues": render_common("gx_efk_smoke.png", BLEND, fade_in=2, lit=True),
		"DrawingValues": sprite(colour_rnd(104, 96, 90, 60), colour_rnd(140, 134, 128, 0)),
		"AdvancedRendererCommonValuesValues": SOFT,
	}
	piece["Children"] = {"Node": puff}
	return piece


def streaks_effect():
	return {"nodes": [fragment_with_trail(6),
		streaks("Streaks", 26, (16, 46), 1.9, (0.5, 3.0), 0.075, (0.30, 0.55), (3.2, 6.5), 2.6, (255, 214, 140, 255), (255, 70, 14, 0))], "end_frame": 120}


def chips_effect():
	return {"nodes": [
		streaks("Chips", 11, (8, 24), 1.5, (0.3, 1.9), 0.09, (0.20, 0.36), (2.0, 4.0), 2.4, (255, 226, 168, 255), (255, 96, 24, 0))], "end_frame": 40}


def ring_effect():
	# white and unlit: the game tints it with the lit colour of the ground
	return {"nodes": [shock_ring("gx_efk_dust.png", BLEND, 64, 46, (255, 255, 255, 130), (255, 255, 255, 0))], "end_frame": 70}


def emp_effect():
	flash = {
		"Name": "Flash",
		"CommonValues": common(1, 9, 9),
		"LocationValues": {"Fixed": {"Location": vec3(0, 5, 0)}},
		"ScalingValues": {"Type": SCALE_SINGLE_EASING, "SingleEasing": {"Start": rnd(14), "End": rnd(60)}},
		"RendererCommonValues": render_common("gx_efk_glow.png", ADD, emissive=1.6),
		"DrawingValues": sprite(colour_rnd(200, 220, 255, 255), colour_rnd(70, 100, 255, 0)),
	}
	return {"nodes": [
		shock_ring("gx_efk_dust.png", ADD, 26, 50, (120, 160, 255, 70), (50, 80, 255, 0), emissive=1.3),
		streaks("Bolts", 34, (10, 30), 2.6, (0.1, 1.6), 0.02, (0.22, 0.45), (5.0, 10.0), 2.4, (210, 228, 255, 255), (60, 90, 255, 0)),
		flash], "end_frame": 40}


EFFECTS = {"gx_test_burst": burst_effect, "gx_streaks": streaks_effect, "gx_chips": chips_effect, "gx_ring": ring_effect, "gx_emp": emp_effect}


# ---------------------------------------------------------------------------------------------------------------------
# XML project, export, check
# ---------------------------------------------------------------------------------------------------------------------
def fmt(value):
	if isinstance(value, bool):
		return "True" if value else "False"
	if isinstance(value, float):
		text = ("%.6f" % value).rstrip("0").rstrip(".")
		return text if text not in ("", "-0") else "0"
	return escape(str(value))


def to_xml(name, value, depth, lines):
	pad = "  " * depth
	if isinstance(value, dict):
		lines.append("%s<%s>" % (pad, name))
		for key, child in value.items():
			to_xml(key, child, depth + 1, lines)
		lines.append("%s</%s>" % (pad, name))
	else:
		lines.append("%s<%s>%s</%s>" % (pad, name, fmt(value), name))


def project_xml(effect):
	lines = ['<?xml version="1.0" encoding="utf-8"?>', "<EffekseerProject>", "  <Root>", "    <Name>Root</Name>", "    <Children>"]
	for node in effect["nodes"]:
		to_xml("Node", node, 3, lines)
	lines += ["    </Children>", "  </Root>", "  <ToolVersion>%s</ToolVersion>" % TOOL_VERSION, "  <Version>3</Version>",
		"  <StartFrame>0</StartFrame>", "  <EndFrame>%d</EndFrame>" % effect["end_frame"], "  <IsLoop>False</IsLoop>", "</EffekseerProject>", ""]
	return "\n".join(lines)


def leaves(prefix, value, out):
	if isinstance(value, dict):
		for key, child in value.items():
			leaves(prefix + "/" + key, child, out)
	else:
		out.append((prefix, fmt(value)))


def check_roundtrip(effect, efkefc_path):
	"""Every setting we wrote must be in the project the editor saved (it drops what it does not know)."""
	blob = open(efkefc_path, "rb").read()
	chunks = dict(efkefc_dump.chunks(blob))
	if "BIN_" not in chunks or "EDIT" not in chunks:
		raise SystemExit("%s: no runtime / editor data inside" % efkefc_path)
	saved = efkefc_dump.editor_xml(chunks["EDIT"])
	# node blocks of the saved project in order, as text: a simple containment check per leaf is enough here
	blocks = saved.split("<Node>")[1:]
	problems = []
	nodes = []
	for node in effect["nodes"]:
		nodes.append({key: value for key, value in node.items() if key != "Children"})
		if "Children" in node:
			nodes.append(node["Children"]["Node"])
	if len(blocks) != len(nodes):
		problems.append("node count %d, expected %d" % (len(blocks), len(nodes)))
	for node, block in zip(nodes, blocks):
		wanted = []
		leaves("", node, wanted)
		for path, text in wanted:
			leaf = path.rsplit("/", 1)[1]
			if "<%s>%s</%s>" % (leaf, text, leaf) not in block:
				# values equal to the editor's default are not saved: only names that never appear are suspicious
				if "<%s>" % leaf not in block:
					problems.append("%s%s = %s: not in the saved project (unknown name, or the editor's default)" % (node["Name"], path, text))
	return problems, len(chunks["BIN_"])


def main():
	ap = argparse.ArgumentParser(description="Builds the GeneralsX Effekseer effects (textures + .efkefc)")
	ap.add_argument("--editor", default=os.environ.get("EFFEKSEER_EDITOR", ""), help="path of the Effekseer editor executable (run without window)")
	ap.add_argument("--out", default=OUT_DIR)
	ap.add_argument("--textures-only", action="store_true")
	ap.add_argument("--keep-project", action="store_true", help="keep the intermediate XML project (<name>.efkproj)")
	args = ap.parse_args()
	os.makedirs(args.out, exist_ok=True)

	for name, maker in (("gx_efk_glow.png", make_glow), ("gx_efk_smoke.png", make_smoke), ("gx_efk_dust.png", make_dust)):
		w, h, pixels = maker()
		write_png(os.path.join(args.out, name), w, h, pixels)
		print("texture %s %dx%d, %d bytes" % (name, w, h, os.path.getsize(os.path.join(args.out, name))))
	if args.textures_only:
		return 0
	if not args.editor or not os.path.isfile(args.editor):
		raise SystemExit("the effect files need the Effekseer editor: --editor /path/to/Effekseer (see the top of this script)")

	failed = False
	for name, build in EFFECTS.items():
		effect = build()
		# beside the textures, so the editor stores their paths relative to the effect
		project = os.path.join(args.out, name + ".efkproj")
		target = os.path.join(args.out, name + ".efkefc")
		with open(project, "w", encoding="utf-8") as f:
			f.write(project_xml(effect))
		if os.path.exists(target):
			os.remove(target)
		try:
			result = subprocess.run([os.path.abspath(args.editor), "-cui", "-in", project, "-o", target],
				cwd=os.path.dirname(os.path.abspath(args.editor)), capture_output=True, text=True, timeout=180)
		finally:
			if not args.keep_project:
				os.remove(project)
		if result.returncode != 0 or not os.path.isfile(target):
			print("%s: the editor failed (exit %d)\n%s%s" % (name, result.returncode, result.stdout, result.stderr))
			failed = True
			continue
		problems, runtime_bytes = check_roundtrip(effect, target)
		print("effect %s.efkefc: %d bytes (runtime data %d), %d nodes" % (name, os.path.getsize(target), runtime_bytes, len(effect["nodes"])))
		for problem in problems:
			print("  CHECK " + problem)
	return 1 if failed else 0


if __name__ == "__main__":
	sys.exit(main())
