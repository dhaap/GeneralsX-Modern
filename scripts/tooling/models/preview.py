#!/usr/bin/env python3
# GeneralsX @feature dhaap 27/12/2026 Offline preview of W3D models (software rasteriser) for the model rebuild tooling.
"""Render a W3D model (original or rebuilt) from fixed angles without starting the game.

    preview.py <model.w3d> <out.jpg> [--tex <dir with dds/tga/png>] [--team r,g,b] [--uv <uv_out.jpg>] [--hide A,B]

Textures are looked up by base name in --tex (the player's own extracted textures); a missing texture is drawn grey.
`--uv` writes the UV layout of every textured mesh over its texture sheet.
"""
import math
import os
import struct
import sys

import numpy as np
from PIL import Image, ImageDraw

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import w3d  # noqa: E402


def quat_matrix(q):
    x, y, z, w = q
    return np.array([[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
                     [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
                     [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]])


def pivot_world_matrices(pivots):
    mats = []
    for p in pivots:
        m = np.eye(4)
        m[:3, :3] = quat_matrix(p["rotation"])
        m[:3, 3] = p["translation"]
        if p["parent"] != 0xFFFFFFFF:
            m = mats[p["parent"]] @ m
        mats.append(m)
    return mats


def load_model(path):
    """-> list of dict(name, verts(world), normals(world), uv, tris, texture, hidden, bone)."""
    chunks = w3d.read_file(path)
    hier = None
    hlod = None
    for c in chunks:
        if c.id == w3d.HIERARCHY:
            hier = w3d.decode_hierarchy(c)
        elif c.id == w3d.HLOD:
            hlod = w3d.decode_hlod(c)
    mats = pivot_world_matrices(hier["pivots"]) if hier else []
    bone_of = {}
    shown = None
    if hlod:
        for lod in hlod["lods"]:
            for bone, name in lod["sub_objects"]:
                bone_of[name.upper()] = bone
        for bone, name in hlod.get("aggregates", []):
            bone_of[name.upper()] = bone
        if len(hlod["lods"]) > 1:
            # the levels are stored lowest detail first; PREVIEW_LOD picks one (default: the highest)
            pick = int(os.environ.get("PREVIEW_LOD", len(hlod["lods"]) - 1))
            shown = {n.upper() for _, n in hlod["lods"][pick]["sub_objects"]} | \
                    {n.upper() for _, n in hlod.get("aggregates", [])}
    out = []
    for c in chunks:
        if c.id != w3d.MESH:
            continue
        h = w3d.decode_mesh_header(c.find(w3d.MESH_HEADER3).data)
        full = (h["container_name"] + "." + h["mesh_name"]).upper()
        if shown is not None and full not in shown:
            continue
        verts = np.array(w3d.decode_vec3s(c.find(w3d.VERTICES).data), dtype=np.float64)
        norms = np.array(w3d.decode_vec3s(c.find(w3d.VERTEX_NORMALS).data), dtype=np.float64)
        tris = np.array([t[:3] for t in w3d.decode_triangles(c.find(w3d.TRIANGLES).data)], dtype=np.int64)
        uv = None
        tex = None
        mp = c.find(w3d.MATERIAL_PASS)
        if mp is not None and mp.find(w3d.TEXTURE_STAGE) is not None:
            st = mp.find(w3d.TEXTURE_STAGE).find(w3d.STAGE_TEXCOORDS)
            if st is not None:
                uv = np.array(w3d.decode_vec2s(st.data), dtype=np.float64)
        tx = c.find(w3d.TEXTURES)
        if tx is not None and tx.children:
            tex = w3d.cstr(tx.children[0].find(w3d.TEXTURE_NAME).data)
        bone = bone_of.get(full, 0)
        m = mats[bone] if mats else np.eye(4)
        inf = c.find(w3d.VERTEX_INFLUENCES)
        if inf is not None and mats:
            ids = w3d.decode_influences(inf.data)
            wv = np.array([mats[b][:3, :3] @ v + mats[b][:3, 3] for b, v in zip(ids, verts)])
            wn = np.array([mats[b][:3, :3] @ n for b, n in zip(ids, norms)])
        else:
            wv = verts @ m[:3, :3].T + m[:3, 3]
            wn = norms @ m[:3, :3].T
        out.append({"name": h["mesh_name"], "verts": wv, "normals": wn, "uv": uv, "tris": tris, "texture": tex,
                    "hidden": bool(h["attributes"] & w3d.ATTR_HIDDEN), "bone": bone, "local": verts,
                    "two_sided": bool(h["attributes"] & w3d.ATTR_TWO_SIDED)})
    return out


_tex_cache = {}


def load_texture(tex_dirs, name):
    if name is None:
        return None
    base = os.path.splitext(name)[0].lower()
    key = (tuple(tex_dirs), base)
    if key in _tex_cache:
        return _tex_cache[key]
    img = None
    for d in tex_dirs:
        if not os.path.isdir(d):
            continue
        for fn in sorted(os.listdir(d)):
            if os.path.splitext(fn)[0].lower() == base:
                img = np.asarray(Image.open(os.path.join(d, fn)).convert("RGBA"), dtype=np.float64) / 255.0
                break
        if img is not None:
            break
    _tex_cache[key] = img
    return img


def view_matrix(yaw_deg, pitch_deg):
    """Camera looking at the origin; yaw around z (0 = from +x side... looking toward -x), pitch above the horizon."""
    yaw, pitch = math.radians(yaw_deg), math.radians(pitch_deg)
    fwd = -np.array([math.cos(pitch) * math.cos(yaw), math.cos(pitch) * math.sin(yaw), math.sin(pitch)])
    right = np.cross(fwd, [0, 0, 1.0])
    right /= np.linalg.norm(right)
    up = np.cross(right, fwd)
    return np.array([right, up, -fwd])


def render(meshes, size, yaw, pitch, tex_dirs, team=(0.85, 0.1, 0.1), scale=None, center=None, hide=(), bg=(96, 100, 92),
           light=(0.45, -0.35, 0.82)):
    w, h = size
    vm = view_matrix(yaw, pitch)
    allv = np.concatenate([m["verts"] for m in meshes if not m["hidden"] and m["name"].upper() not in hide])
    if center is None:
        center = (allv.min(0) + allv.max(0)) / 2
    if scale is None:
        ext = np.abs((allv - center) @ vm.T[:, :2]).max(0)
        scale = 0.46 * min(w / ext[0], h / ext[1])
    color = np.empty((h, w, 3))
    color[:] = np.array(bg) / 255.0
    zbuf = np.full((h, w), -1e30)
    L = np.array(light, dtype=np.float64)
    L /= np.linalg.norm(L)
    for m in meshes:
        nm = m["name"].upper()
        if m["hidden"] or nm in hide or "FX" in nm:
            continue
        tex = load_texture(tex_dirs, m["texture"])
        house = nm.startswith("HOUSECOLOR")
        cam = (m["verts"] - center) @ vm.T
        sx = cam[:, 0] * scale + w / 2
        sy = h / 2 - cam[:, 1] * scale
        sz = cam[:, 2]
        shade = np.clip(m["normals"] @ L, 0, 1) * 0.75 + 0.35
        for a, b, c in m["tris"]:
            x0, y0, x1, y1, x2, y2 = sx[a], sy[a], sx[b], sy[b], sx[c], sy[c]
            area = (x1 - x0) * (y2 - y0) - (x2 - x0) * (y1 - y0)
            if abs(area) < 1e-9 or (area > 0 and not m["two_sided"]):
                continue  # degenerate or back-facing (screen y is flipped, so front faces have negative area)
            minx, maxx = max(int(math.floor(min(x0, x1, x2))), 0), min(int(math.ceil(max(x0, x1, x2))), w - 1)
            miny, maxy = max(int(math.floor(min(y0, y1, y2))), 0), min(int(math.ceil(max(y0, y1, y2))), h - 1)
            if minx > maxx or miny > maxy:
                continue
            px, py = np.meshgrid(np.arange(minx, maxx + 1) + 0.5, np.arange(miny, maxy + 1) + 0.5)
            w0 = ((x1 - px) * (y2 - py) - (x2 - px) * (y1 - py)) / area
            w1 = ((x2 - px) * (y0 - py) - (x0 - px) * (y2 - py)) / area
            w2 = 1 - w0 - w1
            inside = (w0 >= -1e-6) & (w1 >= -1e-6) & (w2 >= -1e-6)
            if not inside.any():
                continue
            z = w0 * sz[a] + w1 * sz[b] + w2 * sz[c]
            sub_z = zbuf[miny:maxy + 1, minx:maxx + 1]
            vis = inside & (z > sub_z)
            if not vis.any():
                continue
            s = w0 * shade[a] + w1 * shade[b] + w2 * shade[c]
            if tex is not None and m["uv"] is not None:
                u = w0 * m["uv"][a, 0] + w1 * m["uv"][b, 0] + w2 * m["uv"][c, 0]
                v = w0 * m["uv"][a, 1] + w1 * m["uv"][b, 1] + w2 * m["uv"][c, 1]
                th, tw = tex.shape[:2]
                tx = np.floor((u % 1.0) * tw).astype(int) % tw
                ty = np.floor(((1.0 - v) % 1.0) * th).astype(int) % th
                col = tex[ty, tx, :3]
            else:
                col = np.full(px.shape + (3,), 0.6)
            if house:
                col = col * np.array(team)
            col = np.clip(col * s[..., None], 0, 1)
            sub_c = color[miny:maxy + 1, minx:maxx + 1]
            sub_c[vis] = col[vis]
            sub_z[vis] = z[vis]
    return Image.fromarray((color * 255).astype(np.uint8))


VIEWS = ((35, 38), (145, 38), (215, 30), (325, 30), (90, 4), (0, 6), (90, 89), (180, 6))


def contact_sheet(meshes, out, tex_dirs, team=(0.85, 0.1, 0.1), cell=(450, 340), views=VIEWS, hide=(), ss=2):
    cols = 4
    rows = (len(views) + cols - 1) // cols
    sheet = Image.new("RGB", (cell[0] * cols, cell[1] * rows))
    for i, (yaw, pitch) in enumerate(views):
        img = render(meshes, (cell[0] * ss, cell[1] * ss), yaw, pitch, tex_dirs, team, hide=hide)
        img = img.resize(cell, Image.LANCZOS)
        sheet.paste(img, ((i % cols) * cell[0], (i // cols) * cell[1]))
    sheet.save(out, quality=88)


def uv_sheet(meshes, out, tex_dirs, size=768):
    names = []
    for m in meshes:
        if m["texture"] and m["uv"] is not None and m["texture"] not in names:
            names.append(m["texture"])
    sheet = Image.new("RGB", (size * len(names), size), (40, 40, 40))
    pal = [(255, 255, 0), (0, 255, 255), (255, 0, 255), (0, 255, 0), (255, 128, 0), (255, 255, 255), (255, 0, 0),
           (0, 128, 255)]
    for i, nm in enumerate(names):
        tex = load_texture(tex_dirs, nm)
        if tex is not None:
            sheet.paste(Image.fromarray((tex[..., :3] * 255).astype(np.uint8)).resize((size, size), Image.NEAREST),
                        (i * size, 0))
        d = ImageDraw.Draw(sheet)
        k = 0
        for m in meshes:
            if m["texture"] != nm or m["uv"] is None:
                continue
            col = pal[k % len(pal)]
            k += 1
            for a, b, c in m["tris"]:
                pts = [(i * size + (m["uv"][j, 0] % 1.0) * size, ((1 - m["uv"][j, 1]) % 1.0) * size) for j in (a, b, c)]
                d.line(pts + [pts[0]], fill=col, width=1)
            p0 = m["uv"][m["tris"][0][0]]
            d.text((i * size + (p0[0] % 1) * size, ((1 - p0[1]) % 1) * size), m["name"], fill=col)
    sheet.save(out, quality=90)


def main():
    args = sys.argv[1:]
    tex_dirs, team, uv_out, hide = [], (0.85, 0.1, 0.1), None, ()
    pos = []
    i = 0
    while i < len(args):
        if args[i] == "--tex":
            tex_dirs.append(args[i + 1]); i += 2
        elif args[i] == "--team":
            team = tuple(float(x) for x in args[i + 1].split(",")); i += 2
        elif args[i] == "--uv":
            uv_out = args[i + 1]; i += 2
        elif args[i] == "--hide":
            hide = tuple(x.upper() for x in args[i + 1].split(",")); i += 2
        else:
            pos.append(args[i]); i += 1
    meshes = load_model(pos[0])
    contact_sheet(meshes, pos[1], tex_dirs, team, hide=hide)
    if uv_out:
        uv_sheet(meshes, uv_out, tex_dirs)


if __name__ == "__main__":
    main()
