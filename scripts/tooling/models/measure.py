#!/usr/bin/env python3
# GeneralsX @feature dhaap 27/12/2026 Measure an original W3D model: skeleton, sub-objects and UV layout (no geometry).
"""Measure the interface of an original model so a rebuilt model can drop in for it.

    measure.py <original.w3d> <out.ref.json> [--print]

Run on the player's own game file. The output holds what the engine, the INI data and the texture sheet expect and
nothing that could redraw the original mesh:
  * the hierarchy (pivot names, parents, transforms),
  * each sub-object: name, bone, flags, texture name, shader / vertex material settings, world bounding box,
  * the UV layout as "projectors": for each flat surface patch of the original its plane, its extent in the plane and
    the affine map from model space to texture space. New faces pick the projector they lie on, so paint, markings and
    team-colour areas land where they were.
"""
import json
import os
import struct
import sys

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import w3d  # noqa: E402
import preview  # noqa: E402


def r(x, n=4):
    return [round(float(v), n) + 0.0 for v in x]


def plane_basis(n):
    a = np.array([0.0, 0.0, 1.0]) if abs(n[2]) < 0.9 else np.array([1.0, 0.0, 0.0])
    e1 = np.cross(a, n)
    e1 /= np.linalg.norm(e1)
    e2 = np.cross(n, e1)
    return e1, e2


def projectors(mesh):
    verts, uv, tris = mesh["verts"], mesh["uv"], mesh["tris"]
    if uv is None:
        return []
    groups = {}
    for ti, (a, b, c) in enumerate(tris):
        n = np.cross(verts[b] - verts[a], verts[c] - verts[a])
        ln = np.linalg.norm(n)
        if ln < 1e-9:
            continue
        n /= ln
        d = float(n @ verts[a])
        key = (round(n[0], 2), round(n[1], 2), round(n[2], 2), round(d, 1))
        groups.setdefault(key, []).append(ti)
    out = []
    for key in sorted(groups):
        # split into components connected through shared vertices (vertices are split at UV seams)
        tl = groups[key]
        parent = {}

        def find(x):
            while parent.setdefault(x, x) != x:
                parent[x] = parent[parent[x]]
                x = parent[x]
            return x

        for ti in tl:
            a, b, c = (int(v) for v in tris[ti])
            parent[find(a)] = find(b)
            parent[find(b)] = find(c)
        comps = {}
        for ti in tl:
            comps.setdefault(find(int(tris[ti][0])), []).append(ti)
        for root in sorted(comps):
            n = np.array(key[:3], dtype=np.float64)
            n /= np.linalg.norm(n)
            e1, e2 = plane_basis(n)

            def fit(tri_ids):
                ids = sorted({int(v) for ti in tri_ids for v in tris[ti]})
                p = verts[ids]
                origin = p.mean(0)
                st = np.stack([(p - origin) @ e1, (p - origin) @ e2, np.ones(len(p))], 1)
                sol, _, _, _ = np.linalg.lstsq(st, uv[ids], rcond=None)
                return ids, origin, st, sol, float(np.abs(st @ sol - uv[ids]).max())

            # a patch whose triangles do not share one affine map (mirrored halves, skewed quads) is split
            parts = [comps[root]]
            if fit(comps[root])[4] > 0.015:
                parts = []
                for ti in comps[root]:
                    for part in parts:
                        if fit(part + [ti])[4] <= 0.015:
                            part.append(ti)
                            break
                    else:
                        parts.append([ti])
            for part in parts:
                ids, origin, st, sol, res = fit(part)
                area = sum(0.5 * np.linalg.norm(np.cross(verts[tris[ti][1]] - verts[tris[ti][0]],
                                                         verts[tris[ti][2]] - verts[tris[ti][0]])) for ti in part)
                # uv = U . (x - origin) + uv0 with the gradient kept inside the plane
                U = np.outer(sol[0], e1) + np.outer(sol[1], e2)
                out.append({"n": r(n), "o": r(origin), "e1": r(e1), "e2": r(e2),
                            "smin": r(st[:, :2].min(0)), "smax": r(st[:, :2].max(0)),
                            "U": [r(U[0], 6), r(U[1], 6)], "uv0": r(sol[2], 5),
                            "uvmin": r(uv[ids].min(0), 5), "uvmax": r(uv[ids].max(0), 5),
                            "area": round(float(area), 3), "res": round(res, 4)})
    return out


def measure(path):
    chunks = w3d.read_file(path)
    hier = next(w3d.decode_hierarchy(c) for c in chunks if c.id == w3d.HIERARCHY)
    hlod = next(w3d.decode_hlod(c) for c in chunks if c.id == w3d.HLOD)
    meshes = {m["name"].upper(): m for m in preview.load_model(path)}
    ref = {"name": hlod["name"], "hierarchy": hier["name"],
           "pivots": [{"name": p["name"], "parent": -1 if p["parent"] == 0xFFFFFFFF else p["parent"],
                       "translation": r(p["translation"], 6), "rotation": r(p["rotation"], 6),
                       "euler": r(p["euler"], 6)} for p in hier["pivots"]],
           "sub_objects": []}
    raw = {}
    for c in chunks:
        if c.id == w3d.MESH:
            h = w3d.decode_mesh_header(c.find(w3d.MESH_HEADER3).data)
            raw[h["mesh_name"].upper()] = (h, c)
    for bone, full in hlod["lods"][0]["sub_objects"]:
        nm = full.split(".")[-1].upper()
        h, c = raw[nm]
        m = meshes[nm]
        vm = c.find(w3d.VERTEX_MATERIALS)
        vmat = vm.children[0] if vm is not None and vm.children else None
        args = vmat.find(w3d.VERTEX_MAPPER_ARGS0) if vmat is not None else None
        so = {"name": h["mesh_name"], "bone": hier["pivots"][bone]["name"], "attributes": h["attributes"],
              "sort_level": h["sort_level"], "texture": m["texture"],
              "shader": c.find(w3d.SHADERS).data[:16].hex() if c.find(w3d.SHADERS) is not None else None,
              "vertex_material": vmat.find(w3d.VERTEX_MATERIAL_INFO).data.hex() if vmat is not None else None,
              "vertex_material_name": w3d.cstr(vmat.find(w3d.VERTEX_MATERIAL_NAME).data) if vmat is not None else None,
              "mapper_args": w3d.cstr(args.data) if args is not None else None,
              "tris": int(len(m["tris"])),
              "bbox": [r(m["verts"].min(0), 3), r(m["verts"].max(0), 3)],
              "projectors": projectors(m)}
        ref["sub_objects"].append(so)
    return ref


def main():
    ref = measure(sys.argv[1])
    with open(sys.argv[2], "w") as f:
        json.dump(ref, f, indent=None, separators=(",", ":"), sort_keys=True)
        f.write("\n")
    if "--print" in sys.argv:
        for so in ref["sub_objects"]:
            print("%s bone=%s tex=%s tris=%d bbox=%s..%s proj=%d" % (so["name"], so["bone"], so["texture"], so["tris"],
                                                                 so["bbox"][0], so["bbox"][1], len(so["projectors"])))
            for p in so["projectors"]:
                print("   n=(%5.2f %5.2f %5.2f) o=(%6.1f %6.1f %6.1f) ext=%4.1fx%4.1f uv=(%.2f %.2f)-(%.2f %.2f) a=%.1f res=%.3f" % (
                    *p["n"], *p["o"], p["smax"][0] - p["smin"][0], p["smax"][1] - p["smin"][1], *p["uvmin"],
                    *p["uvmax"], p["area"], p["res"]))


if __name__ == "__main__":
    main()
