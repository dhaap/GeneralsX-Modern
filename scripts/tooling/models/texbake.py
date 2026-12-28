#!/usr/bin/env python3
# GeneralsX @feature dhaap 27/12/2026 Texture bake for the rebuilt unit models: paint transfer + own computed layers.
"""Bake the texture set of a rebuilt model (kit.Model with an atlas from atlas.py).

For every texel of the new atlas the point and normal on the new surface are known. From them:

  1. paint transfer  the closest point on the ORIGINAL mesh (distance + normal mismatch) gives a place on the
                     player's original sheet; its colour is the base paint (camouflage, markings, panels).
  2. paints          faces whose detail is real geometry now do not take the painted fake: "base" flattens the
                     transferred paint of a part to its median, {"rect": ...} takes a robust colour from a region of
                     the original sheet (rubber, dark metal), see `resolve_paints`.
  3. own layers      voxel ambient occlusion (fixed ray set), cavity dust, edge wear on bevels, grooves and bolts from
                     the unit description, relief of fine painted lines; written as albedo, tangent-space normal map
                     (R = +u, G = +v down, B = out, as MeshLitPS expects) and roughness / metal / AO map.

Only numpy, fixed iteration order, fixed ray set, hashed lattice noise: the same input gives the same bytes.
"""
import math

import numpy as np

# ---- small helpers --------------------------------------------------------------------------------------------------


def luma(rgb):
    return rgb[..., 0] * 0.299 + rgb[..., 1] * 0.587 + rgb[..., 2] * 0.114


def smoothstep(e0, e1, x):
    t = np.clip((x - e0) / (e1 - e0), 0.0, 1.0)
    return t * t * (3.0 - 2.0 * t)


def blur(a, sigma):
    """Separable gaussian with edge clamping (2D or 2D + channels)."""
    if sigma <= 0:
        return a
    r = max(1, int(math.ceil(sigma * 3)))
    k = np.exp(-(np.arange(-r, r + 1, dtype=np.float64) ** 2) / (2 * sigma * sigma))
    k /= k.sum()
    for axis in (0, 1):
        pad = [(0, 0)] * a.ndim
        pad[axis] = (r, r)
        p = np.pad(a, pad, mode="edge")
        out = np.zeros_like(a)
        n = a.shape[axis]
        for i, w in enumerate(k):
            sl = [slice(None)] * a.ndim
            sl[axis] = slice(i, i + n)
            out += w * p[tuple(sl)]
        a = out
    return a


def masked_blur(a, mask, sigma):
    m = mask.astype(np.float64)
    w = blur(m, sigma)
    v = blur(a * (m if a.ndim == 2 else m[..., None]), sigma)
    return v / np.maximum(w if a.ndim == 2 else w[..., None], 1e-6)


def _hash3(ix, iy, iz, seed):
    h = (ix.astype(np.uint64) * np.uint64(73856093)) ^ (iy.astype(np.uint64) * np.uint64(19349663)) ^ \
        (iz.astype(np.uint64) * np.uint64(83492791)) ^ np.uint64(seed * 2654435761 & 0xFFFFFFFF)
    h &= np.uint64(0xFFFFFFFF)
    h ^= h >> np.uint64(16)
    h = (h * np.uint64(0x7FEB352D)) & np.uint64(0xFFFFFFFF)
    h ^= h >> np.uint64(15)
    h = (h * np.uint64(0x846CA68B)) & np.uint64(0xFFFFFFFF)
    h ^= h >> np.uint64(16)
    return h.astype(np.float64) / 4294967295.0


def noise3(p, freq, seed=0):
    """Value noise 0..1 on a hashed integer lattice at world points p (n, 3)."""
    q = p * freq + 1000.0
    i = np.floor(q).astype(np.int64)
    f = q - i
    f = f * f * (3.0 - 2.0 * f)
    out = np.zeros(len(p))
    for dx in (0, 1):
        for dy in (0, 1):
            for dz in (0, 1):
                w = (f[:, 0] if dx else 1 - f[:, 0]) * (f[:, 1] if dy else 1 - f[:, 1]) * (f[:, 2] if dz else 1 - f[:, 2])
                out += w * _hash3(i[:, 0] + dx, i[:, 1] + dy, i[:, 2] + dz, seed)
    return out


def fbm(p, freq, seed=0, octaves=3):
    out, amp, tot = np.zeros(len(p)), 1.0, 0.0
    for o in range(octaves):
        out += amp * noise3(p, freq * (2 ** o), seed + o * 17)
        tot += amp
        amp *= 0.5
    return out / tot


def bilinear(img, u, v, wrap=True):
    """Sample img (h, w, c) at texture coordinates (u right, v DOWN, 0..1)."""
    h, w = img.shape[:2]
    x, y = u * w - 0.5, v * h - 0.5
    x0, y0 = np.floor(x).astype(np.int64), np.floor(y).astype(np.int64)
    fx, fy = (x - x0)[:, None], (y - y0)[:, None]
    if wrap:
        xa, xb, ya, yb = x0 % w, (x0 + 1) % w, y0 % h, (y0 + 1) % h
    else:
        xa, xb = np.clip(x0, 0, w - 1), np.clip(x0 + 1, 0, w - 1)
        ya, yb = np.clip(y0, 0, h - 1), np.clip(y0 + 1, 0, h - 1)
    return (img[ya, xa] * (1 - fx) + img[ya, xb] * fx) * (1 - fy) + (img[yb, xa] * (1 - fx) + img[yb, xb] * fx) * fy


def halve(img):
    return (img[0::2, 0::2] + img[1::2, 0::2] + img[0::2, 1::2] + img[1::2, 1::2]) * 0.25


# ---- rasterise the atlas --------------------------------------------------------------------------------------------

def raster(model, charts, size):
    """Per-texel surface data of the new model. -> dict of arrays over the covered texels (n,) plus `iy`, `ix`."""
    H = W = size
    poly_id = np.full((H, W), -1, dtype=np.int64)
    pos = np.zeros((H, W, 3))
    nrm = np.zeros((H, W, 3))
    polys = []     # (sub, index)
    for c in charts:
        for sub, i in c.polys:
            pts, normals, uvs = model.polys[sub][i]
            pid = len(polys)
            polys.append((sub, i))
            px = np.stack([uvs[:, 0] * W, (1.0 - uvs[:, 1]) * H], 1)
            for k in range(1, len(pts) - 1):
                ids = (0, k, k + 1)
                (x0, y0), (x1, y1), (x2, y2) = px[ids[0]], px[ids[1]], px[ids[2]]
                area = (x1 - x0) * (y2 - y0) - (x2 - x0) * (y1 - y0)
                if abs(area) < 1e-9:
                    continue
                xa, xb = max(int(math.floor(min(x0, x1, x2) - 1)), 0), min(int(math.ceil(max(x0, x1, x2) + 1)), W - 1)
                ya, yb = max(int(math.floor(min(y0, y1, y2) - 1)), 0), min(int(math.ceil(max(y0, y1, y2) + 1)), H - 1)
                gx, gy = np.meshgrid(np.arange(xa, xb + 1) + 0.5, np.arange(ya, yb + 1) + 0.5)
                w0 = ((x1 - gx) * (y2 - gy) - (x2 - gx) * (y1 - gy)) / area
                w1 = ((x2 - gx) * (y0 - gy) - (x0 - gx) * (y2 - gy)) / area
                w2 = 1.0 - w0 - w1
                # a little over the edge (0.75 texel) so that bilinear filtering never meets an unbaked texel
                tol = 0.75 * max(math.hypot(x1 - x0, y1 - y0), math.hypot(x2 - x1, y2 - y1),
                                 math.hypot(x0 - x2, y0 - y2)) / abs(area)
                inside = (w0 >= -tol) & (w1 >= -tol) & (w2 >= -tol)
                strict = (w0 >= 0) & (w1 >= 0) & (w2 >= 0)
                sub_id = poly_id[ya:yb + 1, xa:xb + 1]
                take = inside & ((sub_id < 0) | strict)
                if not take.any():
                    continue
                sub_id[take] = pid
                pos[ya:yb + 1, xa:xb + 1][take] = (w0[..., None] * pts[ids[0]] + w1[..., None] * pts[ids[1]] +
                                                   w2[..., None] * pts[ids[2]])[take]
                nrm[ya:yb + 1, xa:xb + 1][take] = (w0[..., None] * normals[ids[0]] + w1[..., None] * normals[ids[1]] +
                                                   w2[..., None] * normals[ids[2]])[take]
    iy, ix = np.nonzero(poly_id >= 0)
    n = nrm[iy, ix]
    n /= np.maximum(np.sqrt((n * n).sum(1, keepdims=True)), 1e-9)
    return {"iy": iy, "ix": ix, "pid": poly_id[iy, ix], "pos": pos[iy, ix], "nrm": n, "polys": polys,
            "mask": poly_id >= 0}


# ---- paint transfer -------------------------------------------------------------------------------------------------

def _closest(P, A, B, C):
    """Closest points of triangles (A, B, C: (t, 3)) to points P (m, 3). -> squared distance (m, t), v, w (m, t)
    with closest = A + v (B - A) + w (C - A). (Ericson, Real-Time Collision Detection 5.1.5, vectorised.)"""
    P = P[:, None, :]
    ab, ac = (B - A)[None], (C - A)[None]
    ap, bp, cp = P - A[None], P - B[None], P - C[None]
    d1, d2 = (ab * ap).sum(2), (ac * ap).sum(2)
    d3, d4 = (ab * bp).sum(2), (ac * bp).sum(2)
    d5, d6 = (ab * cp).sum(2), (ac * cp).sum(2)
    va, vb, vc = d3 * d6 - d5 * d4, d5 * d2 - d1 * d6, d1 * d4 - d3 * d2
    den = va + vb + vc
    den = np.where(np.abs(den) < 1e-12, 1.0, den)
    v, w = vb / den, vc / den
    with np.errstate(divide="ignore", invalid="ignore"):
        m = (va <= 0) & ((d4 - d3) >= 0) & ((d5 - d6) >= 0)
        t = np.where(m, (d4 - d3) / np.where(m, (d4 - d3) + (d5 - d6), 1.0), 0.0)
        v, w = np.where(m, 1.0 - t, v), np.where(m, t, w)
        m = (vb <= 0) & (d2 >= 0) & (d6 <= 0)
        t = np.where(m, d2 / np.where(m, d2 - d6, 1.0), 0.0)
        v, w = np.where(m, 0.0, v), np.where(m, t, w)
        m = (vc <= 0) & (d1 >= 0) & (d3 <= 0)
        t = np.where(m, d1 / np.where(m, d1 - d3, 1.0), 0.0)
        v, w = np.where(m, t, v), np.where(m, 0.0, w)
    m = (d6 >= 0) & (d5 <= d6)
    v, w = np.where(m, 0.0, v), np.where(m, 1.0, w)
    m = (d3 >= 0) & (d4 <= d3)
    v, w = np.where(m, 1.0, v), np.where(m, 0.0, w)
    m = (d1 <= 0) & (d2 <= 0)
    v, w = np.where(m, 0.0, v), np.where(m, 0.0, w)
    v, w = np.nan_to_num(v), np.nan_to_num(w)
    q = ap - v[..., None] * ab - w[..., None] * ac
    return (q * q).sum(2), v, w


def original_triangles(meshes):
    """Flatten the textured triangles of the original model (preview.load_model). Degenerate ones are dropped."""
    out = {"A": [], "B": [], "C": [], "n": [], "ua": [], "ub": [], "uc": [], "mesh": [], "tex": []}
    names = []
    for mi, m in enumerate(meshes):
        names.append(m["name"].upper())
        if m["uv"] is None or m["texture"] is None or "FX" in m["name"].upper():
            continue
        for a, b, c in m["tris"]:
            n = np.cross(m["verts"][b] - m["verts"][a], m["verts"][c] - m["verts"][a])
            ln = np.linalg.norm(n)
            if ln < 1e-9:
                continue
            out["A"].append(m["verts"][a]); out["B"].append(m["verts"][b]); out["C"].append(m["verts"][c])
            out["n"].append(n / ln)
            out["ua"].append(m["uv"][a]); out["ub"].append(m["uv"][b]); out["uc"].append(m["uv"][c])
            out["mesh"].append(mi)
            out["tex"].append(m["texture"].lower().rsplit(".", 1)[0])
    res = {k: np.array(v) for k, v in out.items() if k != "tex"}
    res["tex"] = out["tex"]
    res["names"] = names
    return res


def transfer_map(tx, subi, sub_names, sources, orig, normal_weight=2.0, chunk=3072):
    """For every texel: the original triangle and texture coordinate that carries its paint.
    `sources`: {new sub: [original mesh names]}. -> (tri index (n,), uv (n, 2) with v DOWN, distance (n,))."""
    n = len(tx["pos"])
    tri = np.zeros(n, dtype=np.int64)
    uv = np.zeros((n, 2))
    dist = np.zeros(n)
    mesh_name = [orig["names"][i] for i in orig["mesh"]]
    for si, sub in enumerate(sub_names):
        sel = np.nonzero(subi == si)[0]
        if not len(sel):
            continue
        want = [s.upper() for s in sources.get(sub, [sub])]
        cand = np.array([i for i, nm in enumerate(mesh_name) if nm in want], dtype=np.int64)
        assert len(cand), "no original triangles for " + sub
        A, B, C, N = orig["A"][cand], orig["B"][cand], orig["C"][cand], orig["n"][cand]
        for s in range(0, len(sel), chunk):
            ids = sel[s:s + chunk]
            d2, v, w = _closest(tx["pos"][ids], A, B, C)
            dot = tx["nrm"][ids] @ N.T
            score = np.sqrt(d2) + normal_weight * (1.0 - dot)
            best = score.argmin(1)
            r = np.arange(len(ids))
            bv, bw = v[r, best], w[r, best]
            g = cand[best]
            tri[ids] = g
            t = orig["ua"][g] * (1 - bv - bw)[:, None] + orig["ub"][g] * bv[:, None] + orig["uc"][g] * bw[:, None]
            uv[ids, 0], uv[ids, 1] = t[:, 0], 1.0 - t[:, 1]
            dist[ids] = np.sqrt(d2[r, best])
    return tri, uv, dist


def source_density(orig, tex_size):
    """Median texel density (pixels per world unit) of the original sheet over the original surface."""
    a3 = 0.5 * np.linalg.norm(np.cross(orig["B"] - orig["A"], orig["C"] - orig["A"]), axis=1)
    e1, e2 = orig["ub"] - orig["ua"], orig["uc"] - orig["ua"]
    a2 = 0.5 * np.abs(e1[:, 0] * e2[:, 1] - e1[:, 1] * e2[:, 0]) * tex_size * tex_size
    ok = (a3 > 1e-6) & (a2 > 1e-9)
    return float(np.median(np.sqrt(a2[ok] / a3[ok])))


def sample_sources(orig, tri, uv, images, ppu):
    """Colour of every texel from the original sheets. `images`: {texture base name: float RGBA}. A sheet much denser
    than the atlas (upscaled source) is box-filtered down first so that it is not point-sampled."""
    out = np.zeros((len(tri), 3))
    tex_of = np.array(orig["tex"], dtype=object)[tri]
    for name in sorted(set(orig["tex"])):
        sel = np.nonzero(tex_of == name)[0]
        if not len(sel):
            continue
        img = images[name][..., :3]
        dens = source_density(orig, img.shape[0])
        while dens >= 2.0 * ppu and img.shape[0] > 64 and img.shape[0] % 2 == 0 and img.shape[1] % 2 == 0:
            img, dens = halve(img), dens / 2
        out[sel] = bilinear(img, uv[sel, 0], uv[sel, 1])
    return out


def rect_colour(img, rect, pct, band=12.0):
    """Robust colour of a region of a sheet: mean of the pixels whose luminance lies within `band` percent around
    percentile `pct`. rect = (u0, v0, u1, v1), v down."""
    h, w = img.shape[:2]
    u0, v0, u1, v1 = rect
    reg = img[int(v0 * h):max(int(v1 * h), int(v0 * h) + 1), int(u0 * w):max(int(u1 * w), int(u0 * w) + 1), :3]
    reg = reg.reshape(-1, 3)
    l = luma(reg)
    lo, hi = np.percentile(l, max(pct - band, 0.0)), np.percentile(l, min(pct + band, 100.0))
    sel = (l >= lo) & (l <= hi)
    return reg[sel].mean(0)


# ---- ambient occlusion ----------------------------------------------------------------------------------------------

def voxelize(tris, lo, hi, vs):
    """Boolean occupancy grid of the triangle surfaces (list of (3, 3) arrays)."""
    dims = np.ceil((hi - lo) / vs).astype(np.int64) + 1
    occ = np.zeros(dims, dtype=bool)
    for t in tris:
        e = max(np.linalg.norm(t[1] - t[0]), np.linalg.norm(t[2] - t[1]), np.linalg.norm(t[0] - t[2]))
        k = max(int(math.ceil(e / (vs * 0.45))), 1)
        a, b = np.meshgrid(np.arange(k + 1), np.arange(k + 1), indexing="ij")
        ok = a + b <= k
        a, b = a[ok] / k, b[ok] / k
        p = t[0] + a[:, None] * (t[1] - t[0]) + b[:, None] * (t[2] - t[0])
        i = np.floor((p - lo) / vs).astype(np.int64)
        i = np.clip(i, 0, dims - 1)
        occ[i[:, 0], i[:, 1], i[:, 2]] = True
    return occ


def hemisphere(n):
    """n fixed cosine-weighted directions around +z (sunflower pattern)."""
    k = np.arange(n) + 0.5
    r = np.sqrt(k / n)
    phi = k * 2.399963229728653
    return np.stack([r * np.cos(phi), r * np.sin(phi), np.sqrt(1.0 - r * r)], 1)


def ambient_occlusion(pos, nrm, occ, lo, vs, rays=24, reach=7.0, ground=0.0, start=0.42):
    """Fraction of the sky hemisphere that is open, 0..1, per texel. A hit near the surface counts fully, one at
    `reach` not at all. Everything below z = `ground` is solid."""
    dims = np.array(occ.shape)
    up = np.where(np.abs(nrm[:, 2:3]) < 0.9, np.array([[0.0, 0.0, 1.0]]), np.array([[1.0, 0.0, 0.0]]))
    t1 = np.cross(up, nrm)
    t1 /= np.sqrt((t1 * t1).sum(1, keepdims=True))
    t2 = np.cross(nrm, t1)
    steps = []
    t = vs
    while t < reach:
        steps.append(t)
        t *= 1.22
    origin = pos + nrm * start
    total = np.zeros(len(pos))
    for d in hemisphere(rays):
        wd = t1 * d[0] + t2 * d[1] + nrm * d[2]
        hit = np.zeros(len(pos))
        for t in steps:
            p = origin + wd * t
            i = np.floor((p - lo) / vs).astype(np.int64)
            inside = ((i >= 0) & (i < dims)).all(1)
            i = np.clip(i, 0, dims - 1)
            h = (occ[i[:, 0], i[:, 1], i[:, 2]] & inside) | (p[:, 2] < ground)
            hit = np.maximum(hit, h * (1.0 - t / reach))
        total += hit
    return 1.0 - total / rays


# ---- the bake -------------------------------------------------------------------------------------------------------

MATERIALS = {            # roughness, metal
    "paint": (0.46, 0.06),     # satin military paint: a soft highlight, no mirror reflections
    "rubber": (0.9, 0.0),
    "steel": (0.42, 0.85),
    "dark": (0.8, 0.05),
    "team": (0.42, 0.0),
}


def dilate(img, mask, rounds=10):
    """Grow the baked texels into the gutters (mean of the baked 4-neighbours), then fill the rest with the mean."""
    img = img.copy()
    mask = mask.copy()
    for _ in range(rounds):
        acc = np.zeros_like(img)
        cnt = np.zeros(mask.shape)
        for dy, dx in ((0, 1), (0, -1), (1, 0), (-1, 0)):
            sm = np.roll(mask, (dy, dx), (0, 1))
            si = np.roll(img, (dy, dx), (0, 1))
            if dy == 1: sm[0, :] = False
            if dy == -1: sm[-1, :] = False
            if dx == 1: sm[:, 0] = False
            if dx == -1: sm[:, -1] = False
            acc += si * sm[..., None]
            cnt += sm
        new = (~mask) & (cnt > 0)
        img[new] = acc[new] / cnt[new][:, None]
        mask |= new
    if (~mask).any() and mask.any():
        img[~mask] = img[mask].mean(0)
    return img


def normal_from_height(h, scale):
    """Height (world units) on the atlas grid -> tangent-space normal, `scale` = texels per world unit."""
    p = np.pad(h, 1, mode="edge")
    gx = ((p[:-2, 2:] + 2 * p[1:-1, 2:] + p[2:, 2:]) - (p[:-2, :-2] + 2 * p[1:-1, :-2] + p[2:, :-2])) / 8.0
    gy = ((p[2:, :-2] + 2 * p[2:, 1:-1] + p[2:, 2:]) - (p[:-2, :-2] + 2 * p[:-2, 1:-1] + p[:-2, 2:])) / 8.0
    nx, ny = -gx * scale, -gy * scale
    g = np.sqrt(nx * nx + ny * ny)
    lim = 1.2 * np.tanh(g / 1.2) / np.maximum(g, 1e-6)
    nx, ny = nx * lim, ny * lim
    inv = 1.0 / np.sqrt(nx * nx + ny * ny + 1.0)
    return np.stack([nx * inv, ny * inv, inv], 2)


class Bake:
    """State shared by the intact and the damaged sheet (same geometry, same atlas, other source paint)."""

    def __init__(self, model, atl, size, orig_meshes, sources, log=print):
        self.model, self.size, self.ppu, self.log = model, size, atl["ppu"], log
        self.tx = raster(model, atl["charts"], size)
        tx = self.tx
        self.sub_names = sorted({s for s, _ in tx["polys"]})
        self.subi = np.array([self.sub_names.index(s) for s, _ in tx["polys"]], dtype=np.int64)[tx["pid"]]
        meta = [model.meta[s][i] for s, i in tx["polys"]]
        names = [m["paint"] for m in meta]
        self.paint_names = sorted(set(names))
        self.paint = np.array([self.paint_names.index(p) for p in names], dtype=np.int64)[tx["pid"]]
        self.part = np.array([m["part"] for m in meta], dtype=np.int64)[tx["pid"]]
        hint = np.array([m["hint"] for m in meta])[tx["pid"]]
        planar = np.array([m["ckey"][0] == "p" for m in meta])[tx["pid"]]
        self.bevel = planar & ((tx["nrm"] * hint).sum(1) < 0.995)
        self.orig = original_triangles(orig_meshes)
        self.tri, self.uv, self.dist = transfer_map(tx, self.subi, self.sub_names, sources, self.orig)
        # where the original has no surface like the new one (far away, or facing elsewhere) the closest point
        # slides along an edge and smears one row of paint: such texels take the flat paint of their part instead
        facing = (tx["nrm"] * self.orig["n"][self.tri]).sum(1)
        self.bad = (self.dist > 0.8) | (facing < 0.3)
        # occlusion of the new model by itself and the ground
        tris = []
        for so in model.ref["sub_objects"]:
            name = so["name"].upper()
            if name in model.legacy:
                continue
            for pts, _, _ in model.polys[name]:
                for k in range(1, len(pts) - 1):
                    tris.append(np.array([pts[0], pts[k], pts[k + 1]]))
        allp = np.concatenate(tris)
        vs = 0.25
        self.lo = allp.min(0) - 2 * vs
        occ = voxelize(tris, self.lo, allp.max(0) + 2 * vs, vs)
        if size > 1024:
            # occlusion is smooth: every second texel in both directions, the rest takes its neighbours' value
            sub = np.nonzero((tx["ix"] % 2 == 0) & (tx["iy"] % 2 == 0))[0]
            part = ambient_occlusion(tx["pos"][sub], tx["nrm"][sub], occ, self.lo, vs)
            g = np.zeros((size, size, 1))
            m = np.zeros((size, size), dtype=bool)
            g[tx["iy"][sub], tx["ix"][sub], 0] = part
            m[tx["iy"][sub], tx["ix"][sub]] = True
            self.ao = dilate(g, m, rounds=3)[tx["iy"], tx["ix"], 0]
        else:
            self.ao = ambient_occlusion(tx["pos"], tx["nrm"], occ, self.lo, vs)

    def grid(self, values, fill=0.0):
        shape = (self.size, self.size) + values.shape[1:]
        g = np.full(shape, fill, dtype=np.float64)
        g[self.tx["iy"], self.tx["ix"]] = values
        return g

    def at(self, grid):
        return grid[self.tx["iy"], self.tx["ix"]]

    def run(self, images, paints, decals=(), damaged=None, aux_div=1, debug="", grilles=()):
        """Author the sheets of one state.
        images: {texture base name: RGBA float} of the INTACT original sheets. Only three things are taken from
        them (see `clean_sheet`): the paint tone per place (outlines and painted highlights removed, blurred), where
        the original draws panel lines (they become real grooves in the height field) and the markings in `decals`
        ([(sheet, (u0, v0, u1, v1))], keyed out of the paint behind them). Everything else is generated here from
        the geometry: one height field (grooves, bolts, turned relief, declared details), from it the normal map
        and the cavity mask, bevel and edge masks, chipped paint, dust, rain streaks, soot, roughness and metal.
        paints: {name: spec}, see the unit descriptions.
        damaged: the sheets of the damaged original; where they are darker than the intact ones the generated
        surface is burnt (soot, burnt paint, bare scorched metal).
        aux_div: the normal and roughness / metal / AO maps are written at size / aux_div.
        -> (albedo, normal, rma, soot level 0..1 of the running gear) float arrays 0..1."""
        tx, size, ppu = self.tx, self.size, self.ppu
        n = len(tx["pos"])
        mask = tx["mask"]
        pos, nrm = tx["pos"], tx["nrm"]
        s = size / 1024.0
        cleaned = {name: clean_sheet(img, [r for sh, r in decals if sh == name], [g[1:] for g in grilles if g[0] == name])
                   for name, img in sorted(images.items())}
        full = {k: v[3] for k, v in cleaned.items()}
        tone_img = {k: v[0] for k, v in cleaned.items()}
        aux_img = {k: np.concatenate([v[1][..., None], v[2][..., None], v[1][..., None] * 0], 2) for k, v in cleaned.items()}
        col = sample_sources(self.orig, self.tri, self.uv, tone_img, ppu)
        aux = sample_sources(self.orig, self.tri, self.uv, aux_img, ppu)
        line, dalpha = aux[:, 0], aux[:, 1]
        raw = sample_sources(self.orig, self.tri, self.uv, full, ppu)
        burn = np.zeros(n)
        if damaged is not None:
            dmg = sample_sources(self.orig, self.tri, self.uv, damaged, ppu)
            ref = sample_sources(self.orig, self.tri, self.uv, images, ppu)
            ratio = np.clip(1.0 - luma(dmg) / np.maximum(luma(ref), 0.08), 0.0, 1.0)
            burn = np.clip(self.at(masked_blur(self.grid(ratio), mask, 1.5 * s)), 0.0, 1.0)
        rough = np.full(n, MATERIALS["paint"][0])
        metal = np.full(n, MATERIALS["paint"][1])
        body = np.zeros(n, dtype=bool)        # painted armour: takes the tone, the lines and the weathering
        clean = np.zeros(n, dtype=bool)       # team colour: no dust, chips or streaks
        gear = np.zeros(n, dtype=bool)
        ao = self.ao.copy()
        t_id = self.paint_names.index("transfer") if "transfer" in self.paint_names else -1
        is_transfer = self.paint == t_id
        # ---- body paint: tone of the original at that place; smeared places take the tone of their part
        smear = is_transfer & self.bad
        good = is_transfer & ~self.bad
        for si in range(len(self.sub_names)):
            ss = smear & (self.subi == si)
            if not ss.any():
                continue
            gs = good & (self.subi == si)
            sub_med = np.median(col[gs], axis=0) if gs.any() else np.median(col[ss], axis=0)
            for part in np.unique(self.part[ss]):
                ps = ss & (self.part == part)
                gp = gs & (self.part == part)
                col[ps] = np.median(col[gp], axis=0) if gp.sum() >= 64 else sub_med
        line = np.where(good, line, 0.0)
        dalpha = np.where(good, dalpha, 0.0)
        body |= is_transfer
        hull_tone = np.median(col[good], axis=0) if good.any() else np.array([0.6, 0.58, 0.5])
        # ---- other paints
        for pi, name in enumerate(self.paint_names):
            if name == "transfer":
                continue
            sel = self.paint == pi
            spec = paints.get(name)
            assert spec, "unknown paint " + name
            mat = spec.get("mat", "paint")
            if "rect" in spec:
                c = rect_colour(tone_img[spec["sheet"]], spec["rect"], spec.get("pct", 50.0))
                col[sel] = c * spec.get("gain", 1.0)
            elif spec.get("tone") == "hull":
                # the common tone of the armour, with a share of the part's own tone (gun barrel)
                own = spec.get("own", 0.0)
                col[sel] = (hull_tone * (1 - own) + col[sel] * own) * spec.get("gain", 1.0)
            else:
                # flatten every part to a percentile of its own tone, keep a little of the broad variation
                for part in np.unique(self.part[sel]):
                    ps = sel & (self.part == part)
                    med = np.percentile(col[ps], spec.get("pct", 50.0), axis=0)
                    keep = spec.get("keep", 0.0)
                    col[ps] = (med * (1 - keep) + col[ps] * keep) * spec.get("gain", 1.0)
            rough[sel], metal[sel] = MATERIALS[mat]
            if "ao" in spec:
                ao[sel] = 1.0 - (1.0 - ao[sel]) * spec["ao"]
            if spec.get("clean"):
                clean |= sel
            if spec.get("gear"):
                gear |= sel
            if spec.get("body"):
                body |= sel
            if not spec.get("lines"):
                line[sel] = 0.0
            dalpha[sel] = 0.0
        # ---- markings: the original pixels where they differ from the paint behind them
        col = col * (1 - dalpha[:, None]) + raw * dalpha[:, None]
        # ---- one height field (world units): grooves where the original draws lines, declared details
        gap = smoothstep(0.2, 0.7, line)       # panel gaps, slats, openings: real recesses, dark inside
        hd = -0.05 * gap
        g_dark = np.zeros(n)
        gain = np.ones(n)
        stain = np.zeros(n)
        for sub, part, kind, data in self.model.details:
            if sub not in self.sub_names:
                continue
            sel = (self.subi == self.sub_names.index(sub)) if part is None else (self.part == part)
            sel = np.nonzero(sel)[0]
            if not len(sel):
                continue
            p = pos[sel]
            if kind == "groove":
                a, b, width, depth = data
                ab = b - a
                t = np.clip(((p - a) @ ab) / max(float(ab @ ab), 1e-9), 0.0, 1.0)
                d = np.linalg.norm(p - (a + t[:, None] * ab), axis=1)
                k = 1.0 - smoothstep(width * 0.35, width, d)
                if depth >= 0:
                    hd[sel] = np.minimum(hd[sel], -0.05 * depth * k)
                    g_dark[sel] = np.maximum(g_dark[sel], k * min(0.45 * depth, 0.85))
                else:           # weld bead
                    hd[sel] = np.maximum(hd[sel], -0.05 * depth * k)
            elif kind == "bolt":
                c, radius, height = data
                d = np.linalg.norm(p - c, axis=1)
                k = 1.0 - smoothstep(radius * 0.6, radius, d)
                hd[sel] = np.where(k > 0, np.maximum(hd[sel], 0.05 * height * k), hd[sel])
                ring = smoothstep(radius * 0.9, radius * 1.2, d) * (1.0 - smoothstep(radius * 1.3, radius * 1.9, d))
                g_dark[sel] = np.maximum(g_dark[sel], ring * 0.3)
            elif kind == "soot":
                c, radius, strength = data
                d = np.linalg.norm(p - c, axis=1)
                stain[sel] = np.maximum(stain[sel], strength * (1.0 - smoothstep(radius * 0.25, radius, d)))
            else:   # "radial": height as a function of the distance from an axis, on the faces across the axis
                c, ax, rs, hs, gs = data
                rel = p - c
                rr = np.linalg.norm(rel - (rel @ ax)[:, None] * ax, axis=1)
                on = np.abs(nrm[sel] @ ax) > 0.6
                h = np.interp(rr, rs, hs)
                hd[sel] = np.where(on, hd[sel] + h, hd[sel])
                gain[sel] = np.where(on, np.interp(rr, rs, gs), gain[sel])
        hgt = dilate(self.grid(hd[:, None]), mask, rounds=3)[..., 0]
        # cavity: lower than its surroundings (dirt collects there); raised: higher (paint rubs off there)
        rel_h = self.at(blur(hgt, 2.5 * s) - hgt)
        cavity = np.clip(np.maximum(rel_h / 0.03, g_dark), 0.0, 1.0)
        raised = np.clip(-rel_h / 0.03, 0.0, 1.0)
        # ---- masks from the geometry
        nz = fbm(pos, 0.5, 3)
        nm = fbm(pos, 1.7, 7)
        nf = fbm(pos, 5.5, 11, 2)
        bev = self.at(masked_blur(self.grid(self.bevel.astype(np.float64)), mask, 1.3 * s))
        edge = np.clip(smoothstep(0.2, 0.6, bev) + raised * 0.7, 0.0, 1.0) * (ao > 0.45)
        up = smoothstep(0.45, 0.95, nrm[:, 2])
        side = 1.0 - smoothstep(0.25, 0.6, np.abs(nrm[:, 2]))
        low = 1.0 - smoothstep(0.4, 3.2, pos[:, 2])
        weather = body & ~clean
        # ---- albedo
        col = col * gain[:, None]
        col = col * (1.0 + 0.07 * (nz - 0.5) * weather)[:, None]             # broad tone variation of the paint
        # a little more separation between decks and upright faces than the original paints: it reads at a distance
        col = col * (1.0 + (0.05 * up - 0.13 * side) * weather)[:, None]
        # rain streaks down the upright faces: thin, darker, a little glossier
        q = np.stack([pos[:, 0] * 2.6, pos[:, 1] * 2.6, pos[:, 2] * 0.16], 1)
        streak = smoothstep(0.52, 0.78, fbm(q, 1.0, 41, 2)) * side * weather * (0.4 + 0.6 * smoothstep(1.5, 6.0, pos[:, 2]))
        col = col * (1.0 - 0.16 * streak[:, None])
        # dirt in the grooves and around details
        col = col * (1.0 - 0.45 * cavity[:, None] * np.where(clean, 0.6, 1.0)[:, None])
        col = col * (1.0 - 0.72 * gap[:, None])
        # occlusion grounds the parts on each other; the running gear keeps some light
        ao_alb = np.where(clean, 0.84 + 0.16 * ao, np.where(gear, 0.6 + 0.4 * ao, 0.44 + 0.56 * ao))
        col = col * ao_alb[:, None]
        # dust: settles on upward faces, in cavities and low on the vehicle
        dust_col = np.clip(luma(hull_tone) * np.array([0.92, 0.82, 0.64]) * 0.95 + 0.03, 0.0, 1.0)
        dust = (up * (0.06 + 0.22 * smoothstep(0.4, 0.8, nm)) + cavity * 0.2 * (1 - gap) + (1.0 - ao) ** 1.5 * 0.35 +
                low * (0.1 + 0.2 * nm))
        dust = np.clip(dust, 0.0, 0.45) * np.where(gear, 0.45, 1.0) * (~clean)
        col = col * (1 - dust[:, None]) + dust_col * dust[:, None] * (0.6 + 0.4 * ao)[:, None]
        # bevels and raised details read lighter (a little paint rubbed thin); chips go down to primer and steel
        col = np.clip(col * (1.0 + 0.3 * edge[:, None] * (~clean)[:, None] + 0.12 * edge[:, None] * clean[:, None]), 0.0, 1.0)
        chip = np.clip(edge * smoothstep(0.58, 0.74, nm * 0.6 + nf * 0.4) +
                       smoothstep(0.9, 0.94, nf * 0.55 + nm * 0.45) * 0.5, 0.0, 1.0) * weather * (ao > 0.4)
        bare = smoothstep(0.45, 0.7, fbm(pos, 9.0, 53, 2))          # inside a chip: primer, or through to the steel
        chip_col = (np.array([0.20, 0.13, 0.10])[None, :] * (1 - bare[:, None]) +
                    np.array([0.50, 0.49, 0.47])[None, :] * bare[:, None])
        col = col * (1 - chip[:, None]) + chip_col * chip[:, None]
        # soot stains (exhausts)
        col = col * (1 - 0.8 * stain[:, None]) + np.array([0.05, 0.045, 0.04]) * 0.8 * stain[:, None]
        # ---- roughness and metal
        # decks are satin and take the sun; upright faces are kept rougher: at this gloss the engine's screen-space
        # reflections put noisy ground reflections on shaded flanks
        rough = rough + np.where(body, (nz - 0.5) * 0.2 + 0.06 * up + 0.24 * (1.0 - up), 0.0)
        rough = rough * (1 - 0.3 * streak) + 0.38 * 0.3 * streak
        rough = rough * (1 - 0.3 * edge) + 0.34 * 0.3 * edge
        dk = np.clip(dust * 1.7, 0.0, 1.0)
        rough = rough * (1 - dk) + 0.93 * dk
        metal = metal * (1 - dk)
        rough = rough * (1 - chip) + (0.75 * (1 - bare) + 0.3 * bare) * chip
        metal = metal * (1 - chip) + 0.9 * bare * chip
        rough = rough * (1 - stain) + 0.95 * stain
        rough = rough * (1 - 0.5 * cavity) + 0.9 * 0.5 * cavity
        # ---- damaged state: soot, burnt paint, bare scorched steel at the rim of the burns
        if damaged is not None:
            b_noise = fbm(pos, 1.3, 71)
            b = np.clip(burn * (0.8 + 0.4 * b_noise), 0.0, 1.0)
            burnt = smoothstep(0.42, 0.72, b)
            scorch = smoothstep(0.25, 0.42, b) * (1 - smoothstep(0.5, 0.75, b)) * smoothstep(0.4, 0.62, fbm(pos, 3.3, 73, 2))
            scorch = scorch * (~gear)
            halo = smoothstep(0.12, 0.4, b)[:, None]                                            # heat-browned paint
            col = col * (1 - halo) + col * np.array([0.62, 0.47, 0.33]) * halo
            char = np.array([0.075, 0.062, 0.052])[None, :] * (0.7 + 0.6 * nf[:, None])        # charred, sooty paint
            col = col * (1 - burnt[:, None]) + char * burnt[:, None]
            steel = np.array([0.34, 0.30, 0.27])[None, :] * (0.8 + 0.5 * nf[:, None])
            col = col * (1 - scorch[:, None]) + steel * scorch[:, None]
            rough = rough * (1 - burnt) + 0.92 * burnt
            metal = metal * (1 - burnt)
            rough = rough * (1 - scorch) + 0.45 * scorch
            metal = metal * (1 - scorch) + 0.85 * scorch
            burn_gear = float(burn[gear].mean()) if gear.any() else 0.0
        else:
            burn_gear = 0.0
        rough = np.clip(rough + (nf - 0.5) * 0.08, 0.05, 1.0)
        # ---- outputs
        albedo = np.clip(dilate(self.grid(np.clip(col, 0.0, 1.0)), mask), 0.0, 1.0)
        nmap = normal_from_height(hgt, ppu) * 0.5 + 0.5
        cav = np.clip(ao ** 0.8 * (1.0 - 0.5 * cavity), 0.0, 1.0)
        rma = np.clip(dilate(self.grid(np.stack([rough, np.clip(metal, 0.0, 1.0), cav], 1)), mask), 0.0, 1.0)
        if "normal" in debug:     # engine check: strong diagonal ripples
            yy, xx = np.mgrid[0:size, 0:size]
            w = np.sin((xx + yy) * (2 * math.pi / (24 * s)))
            v = np.stack([w * 0.6, w * 0.6, np.ones_like(w)], 2)
            nmap = v / np.sqrt((v * v).sum(2, keepdims=True)) * 0.5 + 0.5
        if "rma" in debug:        # engine check: 64 px checker of rough dielectric / smooth metal
            yy, xx = np.mgrid[0:size, 0:size]
            chk = (((xx // int(64 * s)) + (yy // int(64 * s))) % 2).astype(np.float64)
            rma = np.stack([0.9 - 0.75 * chk, chk, np.ones_like(chk)], 2)
        d = aux_div
        while d > 1:
            nmap, rma = halve(nmap), halve(rma)
            v = nmap * 2.0 - 1.0
            nmap = v / np.maximum(np.sqrt((v * v).sum(2, keepdims=True)), 1e-6) * 0.5 + 0.5
            d //= 2
        return albedo, nmap, rma, burn_gear


def _minmax(a, r, fn):
    """Separable running minimum / maximum over a (2r+1) square, edges clamped."""
    for axis in (0, 1):
        pad = [(0, 0)] * a.ndim
        pad[axis] = (r, r)
        p = np.pad(a, pad, mode="edge")
        out = a.copy()
        n = a.shape[axis]
        for i in range(2 * r + 1):
            sl = [slice(None)] * a.ndim
            sl[axis] = slice(i, i + n)
            out = fn(out, p[tuple(sl)])
        a = out
    return a


def clean_sheet(img, decal_rects=(), grilles=()):
    """What is taken from an original sheet. -> (tone, line, decal alpha), at 1024 px or more.
    tone: the paint colour per place: thin dark outlines and thin painted highlights are removed (closing, then
          opening, of every channel with a radius of 0.5 % of the sheet) and the result is smoothed, without
          bleeding the empty black parts of the sheet in. Broad things stay: darker panels, stains, shading.
    line: 0..1 where the original draws a thin, clearly darker line (panel gaps, hatch outlines, bolt rims); the bake
          turns it into a groove of the height field.
    grilles: [(u0, v0, u1, v1, bars, dark share)]: louvres are drawn anew: the rectangle gets the paint of its
          frame and `bars` upright openings in `line` (crisp at any size, real depth in the bake).
    decal alpha: inside `decal_rects` (u0, v0, u1, v1; v down), how much a pixel differs from the paint around the
          rectangle: the marking without its background. Tone and line are flat inside the rectangles."""
    rgb = img[..., :3]
    while rgb.shape[1] < 1024:        # work at a fixed scale: 2 x 2 bilinear enlargement of a small sheet
        h, w = rgb.shape[:2]
        v, u = np.meshgrid((np.arange(2 * h) + 0.5) / (2 * h), (np.arange(2 * w) + 0.5) / (2 * w), indexing="ij")
        rgb = bilinear(rgb, u.ravel(), v.ravel(), wrap=False).reshape(2 * h, 2 * w, 3)
    h, w = rgb.shape[:2]
    r = max(int(round(w * 0.005)), 1)
    closed = _minmax(_minmax(rgb, r, np.maximum), r, np.minimum)
    opened = _minmax(_minmax(closed, r, np.minimum), r, np.maximum)
    used = (luma(_minmax(_minmax(rgb, 3 * r, np.maximum), 3 * r, np.minimum)) > 0.07).astype(np.float64)
    wgt_a, wgt_b = blur(used, w * 0.004), blur(used, w * 0.02)
    fine = blur(opened * used[..., None], w * 0.004) / np.maximum(wgt_a, 1e-3)[..., None]
    broad = blur(opened * used[..., None], w * 0.02) / np.maximum(wgt_b, 1e-3)[..., None]
    tone = np.where(wgt_a[..., None] > 0.05, 0.6 * fine + 0.4 * np.where(wgt_b[..., None] > 0.05, broad, fine), opened)
    line = smoothstep(0.16, 0.42, luma(closed) - luma(rgb)) * used
    yy, xx = np.mgrid[0:h, 0:w]
    for u0, v0, u1, v1, bars, dark in grilles:
        x0, x1, y0, y1 = int(u0 * w), int(u1 * w), int(v0 * h), int(v1 * h)
        reg = rgb[y0:y1, x0:x1].reshape(-1, 3)
        lum = luma(reg)
        tone[y0:y1, x0:x1] = reg[lum >= np.percentile(lum, 70)].mean(0)
        fx = (xx[y0:y1, x0:x1] - x0 + 0.5) / float(x1 - x0)
        fy = (yy[y0:y1, x0:x1] - y0 + 0.5) / float(y1 - y0)
        ph = (fx * bars) % 1.0
        e = 1.2 * bars / float(x1 - x0)                      # one sheet pixel, in bar phase
        bar = smoothstep(0.5 - dark / 2 - e, 0.5 - dark / 2 + e, ph) * (1 - smoothstep(0.5 + dark / 2 - e, 0.5 + dark / 2 + e, ph))
        ey = 1.2 / float(y1 - y0)
        bar = bar * smoothstep(0.06 - ey, 0.06 + ey, fy) * (1 - smoothstep(0.94 - ey, 0.94 + ey, fy))
        line[y0:y1, x0:x1] = bar
    alpha = np.zeros((h, w))
    for u0, v0, u1, v1 in decal_rects:
        x0, x1, y0, y1 = int(u0 * w), int(u1 * w), int(v0 * h), int(v1 * h)
        m = max(int(w * 0.01), 1)
        ring = np.concatenate([opened[y0:y0 + m, x0:x1].reshape(-1, 3), opened[y1 - m:y1, x0:x1].reshape(-1, 3),
                               opened[y0:y1, x0:x0 + m].reshape(-1, 3), opened[y0:y1, x1 - m:x1].reshape(-1, 3)])
        bg = np.median(ring, axis=0)
        diff = np.abs(rgb[y0:y1, x0:x1] - bg).max(2)
        a = smoothstep(0.10, 0.24, blur(diff, w * 0.001))
        # fade out toward the border of the rectangle so that no edge of it can show
        fade = np.minimum(np.minimum(xx[y0:y1, x0:x1] - x0, x1 - 1 - xx[y0:y1, x0:x1]),
                          np.minimum(yy[y0:y1, x0:x1] - y0, y1 - 1 - yy[y0:y1, x0:x1])) / float(m)
        alpha[y0:y1, x0:x1] = a * np.clip(fade, 0.0, 1.0)
        tone[y0:y1, x0:x1] = bg
        line[y0:y1, x0:x1] = 0.0
    return tone, line, alpha, rgb


# ---- tiling track sheet ---------------------------------------------------------------------------------------------

def track_sheet(src, links=4, w=256, h=128, soot=0.0):
    """Own tiling track sheet: `links` links along u (the scroll direction); only the tint of the steel comes from the
    player's original track texture `src` (float RGBA). One height field gives the normal map, the cavities and the
    worn high spots. The outer 6 % of v at both edges is the band the track's side faces use: the link ends.
    -> (albedo, normal, rma). Row 0 = v 1."""
    rgb = src[..., :3].reshape(-1, 3)
    l = luma(rgb)
    tint = rgb[l >= np.percentile(l, 70)].mean(0)
    tint = tint / max(float(luma(tint)), 1e-3)
    steel = np.clip(0.36 * (0.5 + 0.5 * tint), 0.0, 1.0)       # dull track steel, a little of the original's hue
    yy, xx = np.meshgrid((np.arange(h) + 0.5) / h, (np.arange(w) + 0.5) / w, indexing="ij")
    f = (xx * links) % 1.0                 # position inside a link, along the track
    v = yy                                 # across the track
    edge = np.minimum(v, 1.0 - v)

    def box(f0, f1, v0, v1, soft=0.02):
        a = smoothstep(f0 - soft, f0 + soft, f) * (1 - smoothstep(f1 - soft, f1 + soft, f))
        b = smoothstep(v0 - soft, v0 + soft, v) * (1 - smoothstep(v1 - soft, v1 + soft, v))
        return a * b

    side = 1 - smoothstep(0.055, 0.07, edge)                    # band for the side faces
    plate = box(0.10, 0.90, 0.085, 0.915, 0.025)               # link body
    bar = box(0.40, 0.60, 0.10, 0.90, 0.02)                    # grouser bar across the link
    pad = box(0.16, 0.36, 0.16, 0.84, 0.03) + box(0.64, 0.84, 0.16, 0.84, 0.03)   # rubber pads
    conn = (box(0.0, 0.2, 0.085, 0.17) + box(0.8, 1.0, 0.085, 0.17) + box(0.0, 0.2, 0.83, 0.915) +
            box(0.8, 1.0, 0.83, 0.915)).clip(0, 1)              # end connectors bridge the gap
    end = smoothstep(0.14, 0.22, f) * (1 - smoothstep(0.78, 0.86, f))      # link end seen from the side
    height = (plate * 0.10 + bar * 0.09 + pad * 0.04 + conn * 0.10) * (1 - side) + end * 0.10 * side
    p = np.stack([xx.ravel() * 9.1, yy.ravel() * 4.6, np.zeros(w * h)], 1)
    grime = fbm(p, 2.0, 5).reshape(h, w)
    top = np.clip(height / 0.19, 0.0, 1.0)                     # 1 on the highest spots: polished by the road
    col = np.array([0.045, 0.042, 0.04])[None, None, :] * np.ones((h, w, 1))                # gaps
    col = col * (1 - plate[..., None]) + steel * 0.7 * plate[..., None]
    col = col * (1 - pad[..., None]) + np.array([0.11, 0.11, 0.11]) * pad[..., None]
    col = col * (1 - bar[..., None]) + steel * 1.55 * bar[..., None]
    col = col * (1 - conn[..., None]) + steel * 1.2 * conn[..., None]
    side_col = np.array([0.05, 0.047, 0.045])[None, None, :] + (steel * 1.35 - 0.05)[None, None, :] * end[..., None]
    col = col * (1 - side[..., None]) + side_col * side[..., None]
    dirt = np.clip(luma(steel) * np.array([1.5, 1.25, 0.9]), 0, 1)
    k = (0.25 + 0.5 * smoothstep(0.4, 0.7, grime)) * (1 - 0.7 * top)
    col = col * (1 - k[..., None]) + dirt * 0.55 * k[..., None]       # dried mud in the low places
    occl = np.clip(0.4 + 0.6 * top, 0.0, 1.0)
    col = np.clip(col * (0.6 + 0.4 * occl[..., None]), 0, 1)
    rough = 0.9 - 0.5 * top * (1 - pad)
    metal = np.clip(top * (1 - pad) * 0.9, 0, 1) * (1 - k)
    if soot > 0:     # damaged state: sooty, matte
        ks = np.clip(soot * (0.7 + 0.6 * grime), 0.0, 0.92)
        col = col * (1 - ks[..., None]) + np.array([0.035, 0.032, 0.03]) * ks[..., None]
        rough = rough * (1 - ks) + 0.95 * ks
        metal = metal * (1 - ks)
    # the sheet tiles along u: wrap the gradient there
    hp = np.concatenate([height[:, -1:], height, height[:, :1]], 1)
    hp = np.pad(hp, ((1, 1), (0, 0)), mode="edge")
    gx = ((hp[:-2, 2:] + 2 * hp[1:-1, 2:] + hp[2:, 2:]) - (hp[:-2, :-2] + 2 * hp[1:-1, :-2] + hp[2:, :-2])) / 8.0
    gy = ((hp[2:, :-2] + 2 * hp[2:, 1:-1] + hp[2:, 2:]) - (hp[:-2, :-2] + 2 * hp[:-2, 1:-1] + hp[:-2, 2:])) / 8.0
    nx, ny = -gx * (w / 3.8), -gy * (h / 2.85)          # texels per world unit along and across the track
    g = np.sqrt(nx * nx + ny * ny)
    lim = 1.4 * np.tanh(g / 1.4) / np.maximum(g, 1e-6)
    nx, ny = nx * lim, ny * lim
    inv = 1.0 / np.sqrt(nx * nx + ny * ny + 1.0)
    nmap = np.stack([nx * inv, ny * inv, inv], 2) * 0.5 + 0.5
    rma = np.stack([np.clip(rough + (grime - 0.5) * 0.15, 0, 1), metal, occl], 2)
    return col, nmap, rma
