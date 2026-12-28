#!/usr/bin/env python3
# GeneralsX @feature dhaap 27/12/2026 UV atlas for the rebuilt unit models (own sheet instead of the original one).
"""Unwrap a kit.Model into one square atlas.

Charts: every primitive of the model ("part") is split by `ckey` (kit.py): flat faces with their bevels are
projected onto the face plane, lathe walls are unrolled. Parts that carry the same `share` key (wheels) use the
charts of the first such part. Charts are packed on shelves; the texel density (pixels per world unit) is the
largest one that fits, scaled per face by its `weight`. Deterministic: fixed order, no random numbers.
"""
import math

import numpy as np


def _basis(n):
    a = np.array([0.0, 0.0, 1.0]) if abs(n[2]) < 0.9 else np.array([1.0, 0.0, 0.0])
    e1 = np.cross(a, n)
    e1 /= np.linalg.norm(e1)
    return e1, np.cross(n, e1)


class Chart:
    __slots__ = ("sub", "part", "ckey", "polys", "c2d", "lo", "size", "weight", "rot", "x", "y", "w", "h")


def collect(model):
    """-> (charts, copies). charts own polys (sub, index); copies = [(sub, index, src_sub, src_index)]."""
    charts, order, copies = {}, [], []
    first_of_share = {}      # share key -> part id
    part_polys = {}          # part id -> [(sub, index)]
    for so in model.ref["sub_objects"]:
        sub = so["name"].upper()
        if sub in model.legacy:
            continue
        for i, meta in enumerate(model.meta[sub]):
            if meta["tile"]:
                continue
            part_polys.setdefault(meta["part"], []).append((sub, i))
    for so in model.ref["sub_objects"]:
        sub = so["name"].upper()
        if sub in model.legacy:
            continue
        for i, meta in enumerate(model.meta[sub]):
            if meta["tile"]:
                continue
            if meta["share"] is not None:
                src = first_of_share.setdefault(meta["share"], meta["part"])
                if src != meta["part"]:
                    k = part_polys[meta["part"]].index((sub, i))
                    assert len(part_polys[src]) == len(part_polys[meta["part"]]), "shared parts differ: %r" % (meta["share"],)
                    copies.append((sub, i) + part_polys[src][k])
                    continue
            key = (sub, meta["part"], meta["ckey"])
            if key not in charts:
                c = Chart()
                c.sub, c.part, c.ckey, c.polys, c.c2d, c.weight = sub, meta["part"], meta["ckey"], [], [], 0.0
                charts[key] = c
                order.append(key)
            c = charts[key]
            pts = model.polys[sub][i][0]
            if meta["c2d"] is not None:
                c2 = np.asarray(meta["c2d"], dtype=np.float64)
            else:
                e1, e2 = _basis(np.asarray(meta["cn"], dtype=np.float64))
                c2 = np.stack([pts @ e1, pts @ e2], 1)
            c.polys.append((sub, i))
            c.c2d.append(c2)
            c.weight = max(c.weight, meta["weight"])
    out = [charts[k] for k in order]
    for c in out:
        allc = np.concatenate(c.c2d)
        c.lo = allc.min(0)
        c.size = allc.max(0) - c.lo
        c.rot = bool(c.size[1] > c.size[0])     # lay the long side along the shelf
    return out, copies


def _pack(charts, ppu, size, pad):
    for c in charts:
        w, h = (c.size[1], c.size[0]) if c.rot else (c.size[0], c.size[1])
        c.w = int(math.ceil(w * ppu * c.weight)) + 1 + 2 * pad
        c.h = int(math.ceil(h * ppu * c.weight)) + 1 + 2 * pad
    idx = sorted(range(len(charts)), key=lambda i: (-charts[i].h, -charts[i].w, i))
    x = y = shelf = 0
    for i in idx:
        c = charts[i]
        if c.w > size:
            return False
        if x + c.w > size:
            x, y, shelf = 0, y + shelf, 0
        c.x, c.y = x, y
        x += c.w
        shelf = max(shelf, c.h)
        if y + shelf > size:
            return False
    return True


def build(model, size=1024, pad=2):
    """Assign atlas UVs to every non-legacy, non-tiling face of `model`. -> dict(ppu, charts, used)."""
    charts, copies = collect(model)
    lo, hi = 0.5, 400.0
    for _ in range(40):
        mid = (lo + hi) / 2
        if _pack(charts, mid, size, pad):
            lo = mid
        else:
            hi = mid
    ppu = math.floor(lo * 1000.0) / 1000.0
    assert _pack(charts, ppu, size, pad)
    used = 0
    for c in charts:
        s = ppu * c.weight
        for (sub, i), c2 in zip(c.polys, c.c2d):
            q = (c2 - c.lo) * s
            if c.rot:
                q = q[:, ::-1]
            px = np.stack([c.x + pad + 0.5 + q[:, 0], c.y + pad + 0.5 + q[:, 1]], 1)
            model.polys[sub][i][2] = np.stack([px[:, 0] / size, 1.0 - px[:, 1] / size], 1)
        used += c.w * c.h
    for sub, i, ssub, si in copies:
        model.polys[sub][i][2] = model.polys[ssub][si][2].copy()
    return {"ppu": ppu, "charts": charts, "copies": copies, "used": used / float(size * size), "size": size,
            "pad": pad, "index": {(c.sub, c.part, c.ckey): c for c in charts}}


def map_like(model, atl):
    """Give the faces of `model` (the same description built at a lower level of detail: same parts, fewer faces)
    the texture coordinates of the charts in `atl`, so that both levels share one sheet."""
    size, pad, ppu = atl["size"], atl["pad"], atl["ppu"]
    for so in model.ref["sub_objects"]:
        sub = so["name"].upper()
        if sub in model.legacy:
            continue
        for i, meta in enumerate(model.meta[sub]):
            if meta["tile"]:
                continue
            c = atl["index"].get((sub, meta["part"], meta["ckey"]))
            assert c is not None, "far level: no chart for %s part %d %r" % (sub, meta["part"], meta["ckey"])
            pts = model.polys[sub][i][0]
            if meta["c2d"] is not None:
                c2 = np.asarray(meta["c2d"], dtype=np.float64)
            else:
                e1, e2 = _basis(np.asarray(meta["cn"], dtype=np.float64))
                c2 = np.stack([pts @ e1, pts @ e2], 1)
            q = (c2 - c.lo) * (ppu * c.weight)
            if c.rot:
                q = q[:, ::-1]
            # stay inside the chart and its gutter (a face without bevels reaches a little past the baked area)
            qx = np.clip(q[:, 0], -0.5, c.w - 2 * pad - 0.5)
            qy = np.clip(q[:, 1], -0.5, c.h - 2 * pad - 0.5)
            model.polys[sub][i][2] = np.stack([(c.x + pad + 0.5 + qx) / size, 1.0 - (c.y + pad + 0.5 + qy) / size], 1)
