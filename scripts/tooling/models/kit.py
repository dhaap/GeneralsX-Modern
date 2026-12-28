#!/usr/bin/env python3
# GeneralsX @feature dhaap 27/12/2026 Parametric modelling kit + W3D exporter for the rebuilt unit models.
"""Build unit models from parametric descriptions and export them as drop-in W3D files.

A unit description (units/<name>.py) calls the primitives of `Model` in model space (x forward, z up):

    solid(points, bevel)        chamfered convex hull of a point set (hull plates, turret shells, boxes, wedges)
    box(lo, hi, bevel)          chamfered box
    lathe(p0, p1, profile, n)   body of revolution (wheels, barrels, hatches, exhausts)
    belt(...)                   track run around the running gear with raised links, tiling tread UVs

Every face is UV-mapped with the "projectors" measured from the original model (measure.py), so it samples the same
region of the player's original texture sheet as the original surface at that place. The exporter writes the same
hierarchy, sub-object names, textures, shaders and vertex materials as the original, moves each part into the space
of its bone and marks every mesh with the user text GXMODEL (the loader then skips ModernMeshSmoothing).

Everything is deterministic: no random numbers, no time stamps, fixed iteration order, coordinates rounded before
they are written.
"""
import json
import math
import os
import struct
import sys

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import w3d  # noqa: E402

MARKER = "GXMODEL 1"
EPS = 1e-6


def _unit(v):
    v = np.asarray(v, dtype=np.float64)
    n = np.linalg.norm(v)
    return v / n if n > 1e-12 else v


def quat_matrix(q):
    x, y, z, w = q
    return np.array([[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
                     [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
                     [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]])


# ---- convex solids --------------------------------------------------------------------------------------------------

def hull_planes(points):
    """Outward planes (n, d) with n.x <= d of the convex hull of a small point set (brute force, deterministic)."""
    pts = np.asarray(points, dtype=np.float64)
    n = len(pts)
    planes = []
    seen = set()
    for i in range(n):
        for j in range(i + 1, n):
            for k in range(j + 1, n):
                nrm = np.cross(pts[j] - pts[i], pts[k] - pts[i])
                ln = np.linalg.norm(nrm)
                if ln < 1e-9:
                    continue
                nrm /= ln
                dist = (pts - pts[i]) @ nrm
                if dist.max() > 1e-6 and dist.min() < -1e-6:
                    continue
                if dist.max() > 1e-6:
                    nrm = -nrm
                d = float(nrm @ pts[i])
                key = tuple(np.round(np.append(nrm, d), 4) + 0.0)
                if key not in seen:
                    seen.add(key)
                    planes.append((nrm, d))
    return planes


def _clip(poly, n, d):
    """Keep the part of a convex polygon with n.x <= d."""
    out = []
    m = len(poly)
    for i in range(m):
        a, b = poly[i], poly[(i + 1) % m]
        da, db = a @ n - d, b @ n - d
        if da <= EPS:
            out.append(a)
        if (da > EPS and db < -EPS) or (da < -EPS and db > EPS):
            t = da / (da - db)
            out.append(a + (b - a) * t)
    return out


def planes_to_faces(planes, extent=1e3):
    """Face polygon of every plane of a convex polyhedron (None when the plane does not touch it)."""
    faces = []
    for i, (n, d) in enumerate(planes):
        a = np.array([0.0, 0.0, 1.0]) if abs(n[2]) < 0.9 else np.array([1.0, 0.0, 0.0])
        e1 = _unit(np.cross(a, n))
        e2 = np.cross(n, e1)
        o = n * d
        poly = [o + (-e1 - e2) * extent, o + (e1 - e2) * extent, o + (e1 + e2) * extent, o + (-e1 + e2) * extent]
        for j, (n2, d2) in enumerate(planes):
            if j == i:
                continue
            poly = _clip(poly, n2, d2)
            if len(poly) < 3:
                break
        # drop duplicate points
        clean = []
        for p in poly:
            if not clean or np.linalg.norm(p - clean[-1]) > 1e-5:
                clean.append(p)
        if len(clean) > 1 and np.linalg.norm(clean[0] - clean[-1]) <= 1e-5:
            clean.pop()
        faces.append(np.array(clean) if len(clean) >= 3 else None)
    return faces


def _poly_area(p):
    return 0.5 * np.linalg.norm(sum(np.cross(p[i] - p[0], p[i + 1] - p[0]) for i in range(1, len(p) - 1)))


def chamfered(points, bevel):
    """-> list of (polygon points, vertex normals, uv hint normal) for the chamfered convex hull of `points`."""
    planes = hull_planes(points)
    faces = planes_to_faces(planes)
    keep = [i for i, f in enumerate(faces) if f is not None]
    planes = [planes[i] for i in keep]
    faces = [faces[i] for i in keep]
    if bevel <= 0:
        return [(f, np.tile(planes[i][0], (len(f), 1)), planes[i][0]) for i, f in enumerate(faces)]
    areas = [_poly_area(f) for f in faces]
    cham = []
    for i in range(len(faces)):
        for j in range(i + 1, len(faces)):
            ni, nj = planes[i][0], planes[j][0]
            c = float(ni @ nj)
            if c > 0.985 or c < -0.999:
                continue
            shared = [p for p in faces[i] if abs(p @ nj - planes[j][1]) < 1e-4]
            if len(shared) < 2:
                continue
            n = _unit(ni + nj)
            h = math.sqrt((1 + c) / 2)
            d = float(n @ shared[0]) - bevel * h * math.sqrt((1 - c) / (1 + c))
            cham.append((n, d, i, j))
    allp = planes + [(n, d) for n, d, _, _ in cham]
    allf = planes_to_faces(allp)
    out = []
    for i in range(len(planes)):
        if allf[i] is not None:
            out.append((allf[i], np.tile(planes[i][0], (len(allf[i]), 1)), planes[i][0]))
    for k, (n, d, i, j) in enumerate(cham):
        f = allf[len(planes) + k]
        if f is None:
            continue
        ni, nj = planes[i][0], planes[j][0]
        nr = []
        for p in f:
            on_i = abs(p @ ni - planes[i][1]) < 1e-4
            on_j = abs(p @ nj - planes[j][1]) < 1e-4
            nr.append(ni if on_i and not on_j else nj if on_j and not on_i else n)
        hint = ni if areas[i] >= areas[j] else nj
        out.append((f, np.array(nr), hint, nj if areas[i] >= areas[j] else ni))
    return out


def _merge_projectors(projs):
    """Join patches that lie in one plane and share one affine UV map (the original split them only by topology),
    so a new face that spans several of them is not clamped to the first one."""
    out = []
    for q in projs:
        qo, qn = np.array(q["o"]), np.array(q["n"])
        for p in out:
            po, pn = np.array(p["o"]), np.array(p["n"])
            if pn @ qn < 0.999 or abs(pn @ (qo - po)) > 0.05:
                continue
            if np.abs(np.array(p["U"]) - np.array(q["U"])).max() > 2e-3:
                continue
            if np.abs(np.array(p["U"]) @ (qo - po) + np.array(p["uv0"]) - np.array(q["uv0"])).max() > 0.006:
                continue
            e1, e2 = np.array(p["e1"]), np.array(p["e2"])
            q1, q2 = np.array(q["e1"]), np.array(q["e2"])
            for s_, t_ in ((q["smin"][0], q["smin"][1]), (q["smin"][0], q["smax"][1]), (q["smax"][0], q["smin"][1]),
                           (q["smax"][0], q["smax"][1])):
                c = qo + q1 * s_ + q2 * t_ - po
                st = (float(c @ e1), float(c @ e2))
                p["smin"] = [min(p["smin"][0], st[0]), min(p["smin"][1], st[1])]
                p["smax"] = [max(p["smax"][0], st[0]), max(p["smax"][1], st[1])]
            p["uvmin"] = [min(p["uvmin"][0], q["uvmin"][0]), min(p["uvmin"][1], q["uvmin"][1])]
            p["uvmax"] = [max(p["uvmax"][0], q["uvmax"][0]), max(p["uvmax"][1], q["uvmax"][1])]
            p["area"] = p["area"] + q["area"]
            break
        else:
            out.append(dict(q))
    return out


# ---- model ----------------------------------------------------------------------------------------------------------

class Model:
    def __init__(self, ref, atlas=False, lod=0):
        """`ref`: measured reference (dict from measure.measure, or the path of a .ref.json).
        `atlas`: faces get their own UV atlas (atlas.py) instead of the projectors of the original sheet; sub-objects
        opened with `sub(name, legacy=True)` keep the original mapping and texture (muzzle flash cards)."""
        if isinstance(ref, dict):
            self.ref = json.loads(json.dumps(ref))
        else:
            with open(ref) as f:
                self.ref = json.load(f)
        self.atlas = atlas
        self.lod = lod             # 0 = full model; 1 = far level: no bevels, fewer segments, no `detail` parts
        self.legacy = set()
        self.tex_override = {}     # sub -> texture name written instead of the original one
        self.mapper_override = {}  # sub -> mapper args
        self.part_id = -1
        self.paint = "transfer"
        self.weight = 1.0
        self.share = None
        self.details = []          # (sub, kind, data): painted-on detail for the bake (grooves, bolts)
        self.subs = {s["name"].upper(): s for s in self.ref["sub_objects"]}
        self.pivot_index = {p["name"].upper(): i for i, p in enumerate(self.ref["pivots"])}
        self.world = []
        for p in self.ref["pivots"]:
            m = np.eye(4)
            m[:3, :3] = quat_matrix(p["rotation"])
            m[:3, 3] = p["translation"]
            if p["parent"] >= 0:
                m = self.world[p["parent"]] @ m
            self.world.append(m)
        for so in self.ref["sub_objects"]:
            so["projectors"] = _merge_projectors(so["projectors"])
        self.polys = {name: [] for name in self.subs}  # sub -> list of [pts, normals, uvs]
        self.meta = {name: [] for name in self.subs}   # sub -> list of dict(part, paint, ckey, cn, c2d, weight, share)
        self.cur = None
        self.uv_sub = None
        self.xf = None

    # -- context --
    def sub(self, name, uv_from=None, legacy=False):
        """Following parts go into this sub-object; UVs come from its projectors (or from those of `uv_from`)."""
        name = name.upper()
        assert name in self.subs, name
        self.cur = name
        if legacy:
            self.legacy.add(name)
        self.uv_sub = (uv_from or name).upper()
        return self

    def local(self, bone=None):
        """Following coordinates are in the space of this bone (None = model space again)."""
        self.xf = None if bone is None else self.world[self.pivot_index[bone.upper()]]
        return self

    def pivot(self, name):
        """World position of a pivot."""
        return self.world[self.pivot_index[name.upper()]][:3, 3].copy()

    def bbox(self, name):
        b = self.subs[name.upper()]["bbox"]
        return np.array(b[0]), np.array(b[1])

    # -- UV --
    def _pick(self, c, n, sub=None):
        best, best_score = None, 1e30
        projs = self.subs[sub or self.uv_sub]["projectors"]
        for strict in (True, False):
            for p in projs:
                dot = float(np.dot(n, p["n"]))
                if strict and dot < 0.35:
                    continue
                rel = c - np.array(p["o"])
                s, t = float(rel @ np.array(p["e1"])), float(rel @ np.array(p["e2"]))
                ds = max(p["smin"][0] - s, 0.0, s - p["smax"][0])
                dt = max(p["smin"][1] - t, 0.0, t - p["smax"][1])
                dn = float(rel @ np.array(p["n"]))
                score = math.sqrt(ds * ds + dt * dt + dn * dn) + 5.0 * (1.0 - dot) - 0.002 * min(p["area"], 200.0)
                if score < best_score - 1e-9:
                    best, best_score = p, score
            if best is not None:
                break
        return best

    def _project(self, p, pts, clamp=True, margin=0.011):
        uv = (pts - np.array(p["o"])) @ np.array(p["U"]).T + np.array(p["uv0"])
        if clamp:
            lo, hi = np.array(p["uvmin"]), np.array(p["uvmax"])
            m = np.minimum(margin, (hi - lo) / 2)
            uv = np.clip(uv, lo + m, hi - m)
        return uv

    def unproject(self, at, normal, uv, sub=None):
        """World point on the original surface near `at` (facing `normal`) that shows texture coordinate `uv`."""
        p = self._pick(np.array(at, dtype=np.float64), _unit(normal), (sub or self.uv_sub).upper())
        U = np.array(p["U"])
        e = np.stack([np.array(p["e1"]), np.array(p["e2"])], 1)   # 3x2
        st = np.linalg.solve(U @ e, np.array(uv) - np.array(p["uv0"]))
        return np.array(p["o"]) + e @ st

    def _uv_for(self, pts, hint_n, uv):
        """uv: None (auto by face), ("at", point, normal), ("rect", u0, v0, u1, v1), ("fn", callable)."""
        c = pts.mean(0)
        if uv is None and not self.subs[self.uv_sub]["projectors"]:
            return np.zeros((len(pts), 2))  # untextured sub-object
        if uv is None:
            return self._project(self._pick(c, hint_n), pts)
        kind = uv[0]
        if kind == "at":
            sub = uv[3].upper() if len(uv) > 3 else None
            return self._project(self._pick(np.array(uv[1], dtype=np.float64), _unit(uv[2]), sub), pts)
        if kind == "planar":
            # one projector for the whole part, clamped to a region of the sheet (a painted top view of a dome)
            p = dict(self._pick(np.array(uv[1], dtype=np.float64), _unit(uv[2])))
            p["uvmin"], p["uvmax"] = [uv[3][0], uv[3][1]], [uv[3][2], uv[3][3]]
            return self._project(p, pts)
        if kind == "rect":
            # planar map of the face into a small flat region of the sheet (new detail without a painted match)
            u0, v0, u1, v1 = uv[1:5]
            a = np.array([0.0, 0.0, 1.0]) if abs(hint_n[2]) < 0.9 else np.array([1.0, 0.0, 0.0])
            e1 = _unit(np.cross(a, hint_n))
            e2 = np.cross(hint_n, e1)
            scale = uv[5] if len(uv) > 5 else 0.01
            s, t = (pts - c) @ e1 * scale, (pts - c) @ e2 * scale
            return np.stack([np.clip((u0 + u1) / 2 + s, u0, u1), np.clip((v0 + v1) / 2 + t, v0, v1)], 1)
        if kind == "fn":
            return np.array([uv[1](p) for p in pts])
        raise ValueError(kind)

    # -- adding geometry --
    def new_part(self):
        self.part_id += 1
        return self.part_id

    def use_atlas(self):
        return self.atlas and self.cur not in self.legacy

    def add_poly(self, pts, normals, hint_n=None, uv=None, uvs=None, paint=None, ckey=None, cn=None, c2d=None,
                 tile=None):
        """`paint`: how the bake colours the face (see texbake.py); `ckey` / `cn` / `c2d`: atlas chart of the face
        (key inside the part, chart plane normal, or explicit chart coordinates in world units); `tile`: explicit
        tiling UVs that the atlas must keep (tracks)."""
        pts = np.asarray(pts, dtype=np.float64)
        normals = np.asarray(normals, dtype=np.float64)
        if self.xf is not None:
            pts = pts @ self.xf[:3, :3].T + self.xf[:3, 3]
            normals = normals @ self.xf[:3, :3].T
            if hint_n is not None:
                hint_n = self.xf[:3, :3] @ np.asarray(hint_n, dtype=np.float64)
        if hint_n is None:
            hint_n = _unit(np.cross(pts[1] - pts[0], pts[2] - pts[0]))
        hint_n = _unit(hint_n)
        if self.use_atlas():
            uvs = np.zeros((len(pts), 2)) if tile is None else tile
            if cn is None and c2d is None:
                cn = hint_n
            if ckey is None:
                ckey = ("p",) + tuple(np.round(cn, 3) + 0.0)
        elif uvs is None:
            uvs = self._uv_for(pts, hint_n, uv)
        self.polys[self.cur].append([pts, normals, np.asarray(uvs, dtype=np.float64)])
        self.meta[self.cur].append({"part": self.part_id, "paint": paint if paint is not None else self.paint,
                                    "ckey": ckey, "cn": cn, "c2d": c2d, "weight": self.weight, "share": self.share,
                                    "hint": hint_n, "tile": tile is not None})

    def solid(self, points, bevel=0.1, uv=None, splits=(("y", 0.0),), drop=(), paint=None, face_paint=None,
              sides=None, detail=False):
        """Chamfered convex hull. Flat faces are cut at `splits` (axis, value): UV seams of the original sheet, by
        default the centre line, where the left and right halves usually mirror one painted panel.
        `drop`: directions ("-z", "+x", ...) whose flat faces are left out (hidden against another part).
        `face_paint`: {direction: paint} for single faces; `sides`: paint of the four upright faces (a box that
        stands on painted ground: its top takes the paint, its sides must not smear it)."""
        if sides is not None:
            face_paint = dict({d: sides for d in ("+x", "-x", "+y", "-y")}, **(face_paint or {}))
        if self.lod:
            if detail:
                self.new_part()     # keeps the part numbering of the full model
                return
            bevel = 0.0
        self.new_part()
        dirs = {"+x": (1, 0, 0), "-x": (-1, 0, 0), "+y": (0, 1, 0), "-y": (0, -1, 0), "+z": (0, 0, 1), "-z": (0, 0, -1)}
        def dropped(n):
            return any(float(np.dot(n, dirs[d])) > 0.95 for d in drop)

        for item in chamfered(points, bevel):
            pts, nrm, hint = item[:3]
            flat = len(item) == 3
            if flat and dropped(nrm[0]):
                continue
            if not flat and dropped(hint):
                # a bevel beside a left-out face goes with its other face
                if dropped(item[3]):
                    continue
                hint = item[3]
            fp = paint
            for d, pv in (face_paint or {}).items():
                if float(np.dot(hint, dirs[d])) > (0.95 if sides is None else 0.6):
                    fp = pv
            if self.use_atlas():
                self.add_poly(pts, nrm, hint, paint=fp)
                continue
            parts = [pts]
            if uv is None and self.xf is None and flat:
                for axis, value in splits:
                    n = np.zeros(3)
                    n["xyz".index(axis)] = 1.0
                    nxt = []
                    for poly in parts:
                        side = poly @ n - value
                        if side.max() > 0.05 and side.min() < -0.05:
                            for sgn in (1.0, -1.0):
                                piece = _clip(list(poly), n * sgn, value * sgn)
                                if len(piece) >= 3:
                                    nxt.append(np.array(piece))
                        else:
                            nxt.append(poly)
                    parts = nxt
            for poly in parts:
                self.add_poly(poly, np.tile(nrm[0], (len(poly), 1)) if len(parts) > 1 else nrm, hint, uv)

    def box(self, lo, hi, bevel=0.1, uv=None, splits=(("y", 0.0),), **kw):
        (x0, y0, z0), (x1, y1, z1) = lo, hi
        self.solid([(x, y, z) for x in (x0, x1) for y in (y0, y1) for z in (z0, z1)], bevel, uv, splits, **kw)

    def prism(self, outline, axis, lo, hi, bevel=0.1, uv=None, **kw):
        """Convex outline (2D points) extruded along `axis` ('x', 'y' or 'z') from lo to hi."""
        pts = []
        for a, b in outline:
            for h in (lo, hi):
                pts.append({"x": (h, a, b), "y": (a, h, b), "z": (a, b, h)}[axis])
        self.solid(pts, bevel, uv, **kw)

    def loft(self, rings, uv=None, cap=True):
        """Smooth-shaded skin over rings of equal point count (bottom to top, counter-clockwise seen from above):
        cast turrets and domes. The last ring is closed with a flat cap."""
        self.new_part()
        rings = [np.asarray(r, dtype=np.float64) for r in rings]
        n = len(rings[0])
        acc = [np.zeros((n, 3)) for _ in rings]
        quads = []
        for i in range(len(rings) - 1):
            for k in range(n):
                k2 = (k + 1) % n
                q = [rings[i][k], rings[i][k2], rings[i + 1][k2], rings[i + 1][k]]
                fn = np.cross(q[1] - q[0], q[3] - q[0]) + np.cross(q[2] - q[1], q[3] - q[1])
                quads.append((i, k, k2, q, _unit(fn)))
                for (ri, ki) in ((i, k), (i, k2), (i + 1, k2), (i + 1, k)):
                    acc[ri][ki] += fn
        if cap:
            acc[-1] += np.array([0.0, 0.0, 1.0]) * 2.0 * np.linalg.norm(acc[-1], axis=1, keepdims=True)
        nrm = [np.array([_unit(v) for v in a]) for a in acc]
        for i, k, k2, q, fn in quads:
            self.add_poly(q, [nrm[i][k], nrm[i][k2], nrm[i + 1][k2], nrm[i + 1][k]], fn, uv)
        if cap:
            self.add_poly(rings[-1], nrm[-1], np.array([0.0, 0.0, 1.0]), uv)

    def lathe(self, p0, p1, profile, segs=16, uv=None, cap0=True, cap1=True, smooth_deg=50.0, phase=0.5, paint=None,
              detail=False, far=None, far_drop=0, charts=None, far_profile=None, far_paint=None, far_charts=None):
        """Revolve profile [(t, radius), ...] (t = distance from p0 toward p1) around the axis p0 -> p1.
        `paint`: one paint (str or tuple) for the part or a list with one entry per profile segment.
        `charts`: one ("d" | "c", id) per profile segment instead of the automatic split: "d" = projected along the
        axis, "c" = unrolled; segments with one id share a chart (a stepped wheel face as one disc).
        Far level of detail: `detail` parts are left out, `far` = segment count there, `far_drop` = number of
        profile segments left off the end (hidden walls), or a whole simpler `far_profile` with `far_paint` and
        `far_charts` (the ids must exist in `charts`, so that both levels share the texels)."""
        self.new_part()
        if self.lod:
            if detail:
                return
            segs = far or max(segs // 2, 5)
            if far_profile is not None:
                profile, paint, charts = far_profile, far_paint, far_charts
            if far_drop:
                profile = list(profile)[:len(profile) - far_drop]
                if isinstance(paint, list):
                    paint = paint[:len(paint) - far_drop]
        p0, p1 = np.array(p0, dtype=np.float64), np.array(p1, dtype=np.float64)
        ax = _unit(p1 - p0)
        a = np.array([0.0, 0.0, 1.0]) if abs(ax[2]) < 0.9 else np.array([1.0, 0.0, 0.0])
        e1 = _unit(np.cross(a, ax))
        e2 = np.cross(ax, e1)
        ang = [(k + phase) * 2 * math.pi / segs for k in range(segs)]
        dirs = [e1 * math.cos(t) + e2 * math.sin(t) for t in ang]
        prof = [(float(t), float(r)) for t, r in profile]
        # segment normals in (axis, radial) space
        seg_n = []
        for i in range(len(prof) - 1):
            dt, dr = prof[i + 1][0] - prof[i][0], prof[i + 1][1] - prof[i][1]
            ln = math.hypot(dt, dr)
            seg_n.append((-dr / ln, dt / ln) if ln > 1e-9 else (0.0, 1.0))
        cos_lim = math.cos(math.radians(smooth_deg))

        def vnorm(i, side):  # normal at profile point i as seen by segment `side`
            n = seg_n[side]
            other = side - 1 if i == side else side + 1
            if 0 <= other < len(seg_n):
                o = seg_n[other]
                if n[0] * o[0] + n[1] * o[1] > cos_lim:
                    s = (n[0] + o[0], n[1] + o[1])
                    ln = math.hypot(*s)
                    n = (s[0] / ln, s[1] / ln)
            return n

        def seg_paint(i):
            assert not isinstance(paint, list) or len(paint) == len(prof) - 1
            return paint[i] if isinstance(paint, list) else paint

        # atlas charts: runs of profile segments of one kind and one paint. "disc" (faces along the axis) is projected
        # along the axis, "cyl" is unrolled (angle x largest radius of the run, length along the profile)
        kinds = ["disc" if abs(n[0]) > 0.75 else "cyl" for n in seg_n]
        run_of, runs = [], []
        if charts is not None:
            assert len(charts) == len(seg_n)
            kinds = ["disc" if c[0] == "d" else "cyl" for c in charts]
            ids = sorted({c[1] for c in charts})
            runs = [[i for i, c in enumerate(charts) if c[1] == cid] for cid in range(max(ids) + 1)]
            run_of = [c[1] for c in charts]
        for i in range(len(seg_n)):
            if charts is not None:
                break
            if i and kinds[i] == kinds[i - 1] and seg_paint(i) == seg_paint(i - 1) and \
                    (kinds[i] == "cyl" or (seg_n[i][0] > 0) == (seg_n[i - 1][0] > 0)):
                runs[-1].append(i)
            else:
                runs.append([i])
            run_of.append(len(runs) - 1)
        # a disc chart faces the way of its first segment
        disc_sign = {r: (1.0 if seg_n[run[0]][0] > 0 else -1.0) for r, run in enumerate(runs) if run}
        arc = [0.0]
        for i in range(len(prof) - 1):
            arc.append(arc[-1] + math.hypot(prof[i + 1][0] - prof[i][0], prof[i + 1][1] - prof[i][1]))
        step = 2 * math.pi / segs

        for i in range(len(prof) - 1):
            (t0, r0), (t1, r1) = prof[i], prof[i + 1]
            if abs(t0 - t1) < 1e-9 and abs(r0 - r1) < 1e-9:
                continue
            n0, n1 = vnorm(i, i), vnorm(i + 1, i)
            run = runs[run_of[i]]
            rref = max(max(prof[j][1], prof[j + 1][1]) for j in run)
            for k in range(segs):
                d0, d1 = dirs[k], dirs[(k + 1) % segs]
                quad = [p0 + ax * t0 + d0 * r0, p0 + ax * t0 + d1 * r0, p0 + ax * t1 + d1 * r1, p0 + ax * t1 + d0 * r1]
                nr = [ax * n0[0] + d0 * n0[1], ax * n0[0] + d1 * n0[1], ax * n1[0] + d1 * n1[1], ax * n1[0] + d0 * n1[1]]
                c2 = [(k * step * rref, arc[i]), ((k + 1) * step * rref, arc[i]), ((k + 1) * step * rref, arc[i + 1]),
                      (k * step * rref, arc[i + 1])]
                if r0 < 1e-9:
                    quad, nr, c2 = quad[1:], nr[1:], c2[1:]
                elif r1 < 1e-9:
                    quad, nr, c2 = quad[:3], nr[:3], c2[:3]
                dm = _unit(d0 + d1)
                fn = _unit(ax * seg_n[i][0] + dm * seg_n[i][1])
                if kinds[i] == "cyl":
                    self.add_poly(quad, nr, fn, uv, paint=seg_paint(i), ckey=("c", run_of[i]), c2d=np.array(c2))
                else:
                    self.add_poly(quad, nr, fn, uv, paint=seg_paint(i), ckey=("d", run_of[i]),
                                  cn=ax * disc_sign[run_of[i]])
        cap_paint = None if isinstance(paint, list) else paint
        if cap0 and prof[0][1] > 1e-9:
            ring = [p0 + ax * prof[0][0] + d * prof[0][1] for d in reversed(dirs)]
            self.add_poly(ring, np.tile(-ax, (segs, 1)), -ax, uv, paint=cap_paint or seg_paint(0), ckey=("cap", 0))
        if cap1 and prof[-1][1] > 1e-9:
            ring = [p0 + ax * prof[-1][0] + d * prof[-1][1] for d in dirs]
            self.add_poly(ring, np.tile(ax, (segs, 1)), ax, uv, paint=cap_paint or seg_paint(len(prof) - 2),
                          ckey=("cap", 1))

    def belt(self, path, y0, y1, pitch=1.0, lug=0.12, gap=0.3, u_per_unit=0.5, v_range=(0.02, 0.93), thick=0.35,
             u_offset=0.0, strip=None, edges=True):
        """Track run. `path` = closed outline [(x, z), ...] of the outer track surface, counter-clockwise seen from
        +y... the outward side is on the right of the direction of travel. Links of length `pitch` stand `lug`
        above the gaps between them. u runs along the track (tiling), v across it.
        `strip` = (u0, u1, v0, v1): every link shows this one painted link of a sheet instead (static tracks that
        are part of the hull texture)."""
        self.new_part()
        pts = [np.array(p, dtype=np.float64) for p in path]
        n = len(pts)
        seglen = [np.linalg.norm(pts[(i + 1) % n] - pts[i]) for i in range(n)]
        total = sum(seglen)
        links = max(int(round(total / pitch)), 1)
        pitch = total / links

        def at(s):
            s %= total
            for i in range(n):
                if s <= seglen[i] + 1e-9:
                    a, b = pts[i], pts[(i + 1) % n]
                    d = (b - a) / seglen[i]
                    return a + d * s, d
                s -= seglen[i]
            return pts[0], _unit(pts[1] - pts[0])

        def out_n(d):
            return np.array([d[1], -d[0]])

        def corner_n(s):
            # smooth outward normal: average over a short stretch so the belt bends round the wheels
            _, d0 = at(s - 0.3)
            _, d1 = at(s + 0.3)
            return _unit(out_n(d0) + out_n(d1))

        def p3(xz, y):
            return np.array([xz[0], y, xz[1]])

        def n3(n2):
            return np.array([n2[0], 0.0, n2[1]])

        ya, yb = (y0, y1) if y0 < y1 else (y1, y0)
        v0, v1 = v_range if strip is None else strip[2:4]
        g = gap * pitch / 2
        for k in range(links):
            s0 = k * pitch
            stations = [s0, s0 + g, s0 + g, s0 + pitch - g, s0 + pitch - g, s0 + pitch]
            heights = [0.0, 0.0, lug, lug, 0.0, 0.0]
            ring = []
            for s, hgt in zip(stations, heights):
                c, _ = at(s)
                nn = corner_n(s)
                ring.append((c + nn * (hgt - lug), nn, s))
            # outer surface strips (gap, riser, link top, riser, gap)
            for i in range(5):
                (a, na, sa), (b, nb, sb) = ring[i], ring[i + 1]
                if np.linalg.norm(b - a) < 1e-7:
                    continue
                if i in (1, 3):  # risers: face along the track
                    _, d = at(sa)
                    fn = n3(d if i == 3 else -d)
                    fn = _unit(fn + n3(na) * 0.6)
                    nrm = [fn] * 4
                else:
                    nrm = [n3(na), n3(na), n3(nb), n3(nb)]
                quad = [p3(a, ya), p3(a, yb), p3(b, yb), p3(b, ya)]
                # the outward side must be the front side
                fn0 = np.cross(quad[1] - quad[0], quad[2] - quad[0])
                want = n3(na) if i not in (1, 3) else nrm[0]
                ua, ub = sa * u_per_unit + u_offset, sb * u_per_unit + u_offset
                if strip is not None:
                    ua = strip[0] + (strip[1] - strip[0]) * (sa - s0) / pitch
                    ub = strip[0] + (strip[1] - strip[0]) * (sb - s0) / pitch
                uvs = [(ua, v0), (ua, v1), (ub, v1), (ub, v0)]
                if fn0 @ want < 0:
                    quad, nrm, uvs = quad[::-1], nrm[::-1], uvs[::-1]
                self.add_poly(quad, nrm, uvs=uvs)
            # edge of the track (thickness toward the inside of the loop), one strip per station pair
            for i in range(5):
                (a, na, sa), (b, nb, sb) = ring[i], ring[i + 1]
                if not edges or i in (1, 3) or np.linalg.norm(b - a) < 1e-7:
                    continue
                ai, bi = a - na * thick, b - nb * thick
                for y, sgn in ((ya, -1.0), (yb, 1.0)):
                    quad = [p3(a, y), p3(b, y), p3(bi, y), p3(ai, y)]
                    nrm = [np.array([0.0, sgn, 0.0])] * 4
                    ua, ub = sa * u_per_unit + u_offset, sb * u_per_unit + u_offset
                    if strip is not None:
                        ua = strip[0] + (strip[1] - strip[0]) * (sa - s0) / pitch
                        ub = strip[0] + (strip[1] - strip[0]) * (sb - s0) / pitch
                    if strip is None:  # the dark gap between two cleats
                        ua = ub = u_offset - 0.13
                    uvs = [(ua, v0), (ub, v0), (ub, v0 + 0.12 * (v1 - v0)), (ua, v0 + 0.12 * (v1 - v0))]
                    if np.cross(quad[1] - quad[0], quad[2] - quad[0]) @ nrm[0] < 0:
                        quad, uvs = quad[::-1], uvs[::-1]
                    self.add_poly(quad, nrm, uvs=uvs)

    def track(self, path, y0, y1, u_per_unit, v_range=(0.0, 1.0), thick=0.3, smooth_deg=40.0, side_v=(0.0, 0.06),
              sides=(True, True)):
        """Flat track band along the closed outline `path` [(x, z), ...] (counter-clockwise seen from +y) between y0
        and y1. u runs along the track and tiles (the engine scrolls it), v across. The links are in the texture and
        its normal map, so they move when the track scrolls. `sides`: side band at the low-y / high-y edge."""
        self.new_part()
        pts = [np.array(p, dtype=np.float64) for p in path]
        n = len(pts)
        d = [_unit(pts[(i + 1) % n] - pts[i]) for i in range(n)]
        outn = [np.array([v[1], 0.0, -v[0]]) for v in d]
        cos_lim = math.cos(math.radians(smooth_deg))
        ya, yb = (y0, y1) if y0 < y1 else (y1, y0)
        s = 0.0
        for i in range(n):
            a, b = pts[i], pts[(i + 1) % n]
            ln = float(np.linalg.norm(b - a))
            prev, nxt = outn[(i - 1) % n], outn[(i + 1) % n]
            na = _unit(outn[i] + prev) if outn[i] @ prev > cos_lim else outn[i]
            nb = _unit(outn[i] + nxt) if outn[i] @ nxt > cos_lim else outn[i]
            ua, ub = s * u_per_unit, (s + ln) * u_per_unit
            quad = [(a[0], ya, a[1]), (a[0], yb, a[1]), (b[0], yb, b[1]), (b[0], ya, b[1])]
            uvs = [(ua, v_range[0]), (ua, v_range[1]), (ub, v_range[1]), (ub, v_range[0])]
            nrm = [na, na, nb, nb]
            if np.cross(np.subtract(quad[1], quad[0]), np.subtract(quad[2], quad[0])) @ outn[i] < 0:
                quad, uvs, nrm = quad[::-1], uvs[::-1], nrm[::-1]
            self.add_poly(quad, nrm, outn[i], uvs=uvs, tile=np.array(uvs))
            ai, bi = a - np.array([na[0], na[2]]) * thick, b - np.array([nb[0], nb[2]]) * thick
            for y, sgn, wanted in ((ya, -1.0, sides[0]), (yb, 1.0, sides[1])):
                if not wanted:
                    continue
                quad = [(a[0], y, a[1]), (b[0], y, b[1]), (bi[0], y, bi[1]), (ai[0], y, ai[1])]
                uvs = [(ua, side_v[0]), (ub, side_v[0]), (ub, side_v[1]), (ua, side_v[1])]
                fn = np.array([0.0, sgn, 0.0])
                if np.cross(np.subtract(quad[1], quad[0]), np.subtract(quad[2], quad[0])) @ fn < 0:
                    quad, uvs = quad[::-1], uvs[::-1]
                self.add_poly(quad, [fn] * 4, fn, uvs=uvs, tile=np.array(uvs))
            s += ln

    # -- painted detail for the bake (no geometry) --
    def groove(self, points, width=0.07, depth=1.0, local=False):
        """Panel line / weld seam along a 3D polyline lying on the surface of the current sub-object.
        `local`: only on the part made by the last primitive (cheaper to bake, and it cannot leak onto neighbours)."""
        pts = [np.array(p, dtype=np.float64) for p in points]
        part = self.part_id if local else None
        for a, b in zip(pts[:-1], pts[1:]):
            self.details.append((self.cur, part, "groove", (a, b, float(width), float(depth))))

    def bolts(self, points, radius=0.09, height=1.0, local=False):
        """Bolt heads / rivets at 3D points on the surface of the current sub-object."""
        part = self.part_id if local else None
        for p in points:
            self.details.append((self.cur, part, "bolt", (np.array(p, dtype=np.float64), float(radius), float(height))))

    def radial(self, centre, axis, profile):
        """Turned relief on the last primitive: height (world units) as a function of the distance from the axis,
        profile = [(radius, height[, brightness]), ...] with rising radius. Wheel dishes, hub caps, hatch rims."""
        rs = [float(p[0]) for p in profile]
        hs = [float(p[1]) for p in profile]
        gs = [float(p[2]) if len(p) > 2 else 1.0 for p in profile]     # optional brightness of the paint there
        self.details.append((self.cur, self.part_id, "radial",
                             (np.array(centre, dtype=np.float64), _unit(axis), rs, hs, gs)))

    def soot(self, centre, radius, strength=1.0):
        """Soot stain around a point of the current sub-object (exhausts, muzzles)."""
        self.details.append((self.cur, None, "soot", (np.array(centre, dtype=np.float64), float(radius), float(strength))))

    def quads_from_reference(self, name):
        """Flat card sub-objects (muzzle flash cards, placeholders): one rectangle per measured surface patch."""
        self.sub(name, legacy=True)
        self.new_part()
        for p in self.subs[name.upper()]["projectors"]:
            o, e1, e2, n = (np.array(p[k]) for k in ("o", "e1", "e2", "n"))
            (s0, t0), (s1, t1) = p["smin"], p["smax"]
            quad = [o + e1 * s0 + e2 * t0, o + e1 * s1 + e2 * t0, o + e1 * s1 + e2 * t1, o + e1 * s0 + e2 * t1]
            uvs = self._project(p, np.array(quad), clamp=False)
            self.add_poly(quad, np.tile(n, (4, 1)), n, uvs=uvs)

    def tri_count(self, name=None):
        names = [name.upper()] if name else list(self.polys)
        return sum(len(p[0]) - 2 for nm in names for p in self.polys[nm])

    # -- export --
    def _mesh_arrays(self, name, deform=None):
        bone = self.pivot_index[self.subs[name]["bone"].upper()]
        inv = np.linalg.inv(self.world[bone])
        verts, norms, uvs, tris = [], [], [], []
        index = {}
        for pts, nrm, uv in self.polys[name]:
            if deform is not None and name not in self.legacy:
                pts = deform(name, pts)
            ids = []
            for p, n, t in zip(pts, nrm, uv):
                lp = inv[:3, :3] @ p + inv[:3, 3]
                ln = _unit(inv[:3, :3] @ n)
                key = (tuple(np.round(lp, 4) + 0.0), tuple(np.round(ln, 3) + 0.0), tuple(np.round(t, 5) + 0.0))
                if key not in index:
                    index[key] = len(verts)
                    verts.append(key[0])
                    norms.append(tuple(_unit(np.array(key[1]))))
                    uvs.append(key[2])
                ids.append(index[key])
            for i in range(1, len(ids) - 1):
                a, b, c = ids[0], ids[i], ids[i + 1]
                if a != b and b != c and a != c:
                    tris.append((a, b, c))
        return (np.array(verts, dtype=np.float32).reshape(-1, 3), np.array(norms, dtype=np.float32).reshape(-1, 3),
                np.array(uvs, dtype=np.float32).reshape(-1, 2), tris)

    def _mesh_chunk(self, so, mesh_name, container, texture_map, deform):
        name = so["name"].upper()
        verts, norms, uvs, tris = self._mesh_arrays(name, deform)
        assert len(tris) > 0, "sub-object %s has no geometry" % name
        assert len(verts) < 65000, name
        tri_data = b""
        for a, b, c in tris:
            n = np.cross(verts[b].astype(np.float64) - verts[a], verts[c].astype(np.float64) - verts[a])
            n = _unit(n)
            tri_data += struct.pack("<4I4f", a, b, c, 13, *np.float32(n), np.float32(n @ verts[a]))
        mn, mx = verts.min(0), verts.max(0)
        center = (mn + mx) / 2
        radius = float(np.linalg.norm(verts - center, axis=1).max())
        header = {"version": 0x00040002, "attributes": so["attributes"], "mesh_name": mesh_name,
                  "container_name": container, "num_tris": len(tris), "num_vertices": len(verts),
                  "num_materials": 1, "num_damage_stages": 0, "sort_level": so["sort_level"], "prelit_version": 0,
                  "future_count": 0, "vertex_channels": 3, "face_channels": 1, "min": [float(v) for v in mn],
                  "max": [float(v) for v in mx], "sph_center": [float(v) for v in center], "sph_radius": radius}
        children = [w3d.Chunk(w3d.MESH_HEADER3, w3d.encode_mesh_header(header)),
                    w3d.Chunk(w3d.MESH_USER_TEXT, MARKER.encode() + b"\0"),
                    w3d.Chunk(w3d.VERTICES, verts.astype("<f4").tobytes()),
                    w3d.Chunk(w3d.VERTEX_NORMALS, norms.astype("<f4").tobytes()),
                    w3d.Chunk(w3d.TRIANGLES, tri_data),
                    w3d.Chunk(w3d.VERTEX_SHADE_INDICES, np.arange(len(verts), dtype="<u4").tobytes())]
        has_tex = so["texture"] is not None
        children.append(w3d.Chunk(w3d.MATERIAL_INFO, struct.pack("<4I", 1, 1, 1, 1 if has_tex else 0)))
        vm = [w3d.Chunk(w3d.VERTEX_MATERIAL_NAME, so["vertex_material_name"].encode("latin1") + b"\0"),
              w3d.Chunk(w3d.VERTEX_MATERIAL_INFO, bytes.fromhex(so["vertex_material"]))]
        mapper = self.mapper_override.get(name, so["mapper_args"])
        if mapper is not None:
            vm.append(w3d.Chunk(w3d.VERTEX_MAPPER_ARGS0, mapper.encode("latin1") + b"\0"))
        children.append(w3d.Chunk(w3d.VERTEX_MATERIALS, children=[w3d.Chunk(w3d.VERTEX_MATERIAL, children=vm)]))
        children.append(w3d.Chunk(w3d.SHADERS, bytes.fromhex(so["shader"])))
        passes = [w3d.Chunk(w3d.VERTEX_MATERIAL_IDS, struct.pack("<I", 0)),
                  w3d.Chunk(w3d.SHADER_IDS, struct.pack("<I", 0))]
        if has_tex:
            tex = self.tex_override.get(name, so["texture"])
            tex = texture_map.get(tex.lower(), tex)
            children.append(w3d.Chunk(w3d.TEXTURES, children=[w3d.Chunk(w3d.TEXTURE, children=[
                w3d.Chunk(w3d.TEXTURE_NAME, tex.encode("latin1") + b"\0")])]))
            passes.append(w3d.Chunk(w3d.TEXTURE_STAGE, children=[
                w3d.Chunk(w3d.TEXTURE_IDS, struct.pack("<I", 0)),
                w3d.Chunk(w3d.STAGE_TEXCOORDS, uvs.astype("<f4").tobytes())]))
        children.append(w3d.Chunk(w3d.MATERIAL_PASS, children=passes))
        return w3d.Chunk(w3d.MESH, children=children)

    def export(self, path, container=None, texture_map=None, deform=None, far=None, far_size=0.02):
        """Write the W3D. `container` renames the model (damaged variants), `texture_map` swaps texture names,
        `deform(sub, points) -> points` moves the vertices in model space (dents of a damaged variant).
        `far`: the same description built with lod=1 and mapped into the same atlas: written as a second, lower
        level of detail (mesh names + "_L") that the engine shows while the model covers less than `far_size` of
        the screen area (bounding sphere, HLodClass::Select_LOD_By_Screen_Size). Legacy sub-objects (muzzle flash
        cards) then go into the aggregate list, which is drawn at every level."""
        ref = self.ref
        container = (container or ref["name"]).upper()
        texture_map = {k.lower(): v for k, v in (texture_map or {}).items()}
        chunks = []
        # hierarchy
        piv = b""
        for p in ref["pivots"]:
            parent = 0xFFFFFFFF if p["parent"] < 0 else p["parent"]
            piv += struct.pack("<16sI3f3f4f", w3d.fixed(p["name"], 16), parent, *p["translation"], *p["euler"],
                               *p["rotation"])
        fix = struct.pack("<12f", 1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0) * len(ref["pivots"])
        chunks.append(w3d.Chunk(w3d.HIERARCHY, children=[
            w3d.Chunk(w3d.HIERARCHY_HEADER, struct.pack("<I16sI3f", 0x00040001, w3d.fixed(container, 16),
                                                        len(ref["pivots"]), 0.0, 0.0, 0.0)),
            w3d.Chunk(w3d.PIVOTS, piv), w3d.Chunk(w3d.PIVOT_FIXUPS, fix)]))
        levels = [(self, "")] if far is None else [(far, "_L"), (self, "")]
        lod_arrays, aggregates = [], []
        for model, suffix in levels:
            hlod_subs = []
            for so in ref["sub_objects"]:
                name = so["name"].upper()
                if far is not None and name in self.legacy:
                    if model is not self:
                        continue
                    target = aggregates
                else:
                    target = hlod_subs
                mesh_name = so["name"] + (suffix if target is hlod_subs else "")
                chunks.append(model._mesh_chunk(so, mesh_name, container, texture_map, deform))
                target.append((self.pivot_index[so["bone"].upper()], container + "." + mesh_name))
            size = far_size if model is not self else 3.4028234663852886e+38
            lod = [w3d.Chunk(w3d.HLOD_SUB_OBJECT_ARRAY_HEADER, struct.pack("<If", len(hlod_subs), size))]
            for bone, full in hlod_subs:
                lod.append(w3d.Chunk(w3d.HLOD_SUB_OBJECT, struct.pack("<I32s", bone, w3d.fixed(full, 32))))
            lod_arrays.append(w3d.Chunk(w3d.HLOD_LOD_ARRAY, children=lod))
        if aggregates:
            agg = [w3d.Chunk(w3d.HLOD_SUB_OBJECT_ARRAY_HEADER, struct.pack("<If", len(aggregates), 0.0))]
            for bone, full in aggregates:
                agg.append(w3d.Chunk(w3d.HLOD_SUB_OBJECT, struct.pack("<I32s", bone, w3d.fixed(full, 32))))
            lod_arrays.append(w3d.Chunk(w3d.HLOD_AGGREGATE_ARRAY, children=agg))
        chunks.append(w3d.Chunk(w3d.HLOD, children=[
            w3d.Chunk(w3d.HLOD_HEADER, struct.pack("<II16s16s", 0x00010000, len(levels), w3d.fixed(container, 16),
                                                   w3d.fixed(container, 16)))] + lod_arrays))
        w3d.write_file(path, chunks)
