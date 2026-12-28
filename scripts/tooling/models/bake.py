#!/usr/bin/env python3
# GeneralsX @feature dhaap 27/12/2026 On-device bake of the rebuilt unit models with their own texture set.
"""Build the rebuilt unit models with their own UV atlas and bake their textures from the player's game files.

    bake.py --game <game folder> --out <pack folder> [--big <file.big>] [--size 2048] [--no-hd] [--only <unit>]

Runs on the player's machine. For every unit description in units/ that has `BAKE = True`:
  1. reads the ORIGINAL model and its texture sheets from the game's own .big archives (read only) and checks the
     model's SHA-256 against the description,
  2. measures the original (measure.py: skeleton, sub-objects, materials) in memory,
  3. builds the new mesh (kit.py), unwraps it (atlas.py) and bakes albedo / normal / roughness-metal-AO sheets
     (texbake.py) for the intact and the damaged state; the paint comes from the original sheet (or its upscaled
     copy in generalsx_hd_textures.big when present),
  4. writes Art/W3D/*.w3d and Art/Textures/*.dds below --out and packs them into --big.

Nothing this tool writes may be shipped: the outputs contain paint transferred from the player's files.
The run is deterministic: the SHA-256 of every output is printed and is the same on every run with the same input.
"""
import hashlib
import importlib.util
import os
import sys
import time

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", "..", ".."))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(ROOT, "scripts", "tooling"))
import atlas  # noqa: E402
import dds  # noqa: E402
import kit  # noqa: E402
import measure  # noqa: E402
import preview  # noqa: E402
import texbake  # noqa: E402
import build_big  # noqa: E402

ORIGINAL_ARCHIVES = ("W3DZH.big", "TexturesZH.big", "ZH_Generals/W3D.big", "ZH_Generals/Textures.big", "W3D.big",
                     "Textures.big")
HD_ARCHIVES = ("generalsx_hd_textures.big",)


def load_unit(path):
    spec = importlib.util.spec_from_file_location("unit_" + os.path.basename(path)[:-3], path)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def write(path, data, log):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as f:
        f.write(data)
    log("  %-28s %9d bytes  sha256 %s" % (os.path.basename(path), len(data), hashlib.sha256(data).hexdigest()))


def same_layout(a, b):
    """Do two original models share triangles and texture coordinates (a damaged model is the intact one with moved
    vertices)? Then one paint transfer serves both."""
    a = {m["name"].upper(): m for m in a}
    b = {m["name"].upper(): m for m in b}
    if sorted(a) != sorted(b):
        return False
    for name in a:
        ma, mb = a[name], b[name]
        if ma["tris"].shape != mb["tris"].shape or not np.array_equal(ma["tris"], mb["tris"]):
            return False
        if (ma["uv"] is None) != (mb["uv"] is None) or (ma["uv"] is not None and np.abs(ma["uv"] - mb["uv"]).max() > 1e-5):
            return False
    return True


def bake_unit(unit, files, hd, out, size, log=print):
    t0 = time.time()
    tmp = os.path.join(out, ".orig.tmp.w3d")
    os.makedirs(out, exist_ok=True)
    originals = []
    try:
        for state in unit.STATES:
            data = files.read("art/w3d/" + state["original"])
            if data is None:
                raise SystemExit("original model %s not found in the game archives" % state["original"])
            digest = hashlib.sha256(data).hexdigest()
            if digest != state["sha256"]:
                raise SystemExit("%s is not the file this description was written for (sha256 %s)" % (
                    state["original"], digest))
            with open(tmp, "wb") as f:
                f.write(data)
            originals.append((measure.measure(tmp), preview.load_model(tmp)))
    finally:
        if os.path.exists(tmp):
            os.remove(tmp)
    ref, meshes = originals[0]
    model = kit.Model(ref, atlas=True)
    unit.build(model)
    atl = atlas.build(model, size)
    log("%s: %d triangles, atlas %d px, %.2f texels per unit, %d charts, %.0f %% used" % (
        unit.NAME, model.tri_count(), size, atl["ppu"], len(atl["charts"]), 100 * atl["used"]))
    far = None
    if getattr(unit, "FAR_SIZE", None):
        far = kit.Model(ref, atlas=True, lod=1)
        unit.build(far)
        atlas.map_like(far, atl)
        log("  far level of detail: %d triangles, shown below %.3f of the screen area" % (far.tri_count(), unit.FAR_SIZE))
    bk = texbake.Bake(model, atl, size, meshes, getattr(unit, "SOURCES", {}), log)
    log("  surface data, paint transfer and occlusion: %.1f s" % (time.time() - t0))
    tex_dir = os.path.join(out, "Art", "Textures")
    w3d_dir = os.path.join(out, "Art", "W3D")
    os.makedirs(w3d_dir, exist_ok=True)
    aux_div = 2 if size > 1024 else 1
    debug = os.environ.get("GX_BAKE_DEBUG", "")      # "normal", "rma": exaggerated maps to check the engine path
    intact_images = None
    for state, (_, st_meshes) in zip(unit.STATES, originals):
        if not same_layout(meshes, st_meshes):
            raise SystemExit("%s: this original has another UV layout than the intact one (not supported)" %
                             state["original"])
        rename = state.get("textures", {})
        images = {}
        for base in sorted(set(bk.orig["tex"]) | {p["sheet"] for p in unit.PAINTS.values() if "sheet" in p}):
            src = rename.get(base, base)
            data = (hd.texture(src) if hd is not None else None) or files.texture(src)
            if data is None:
                raise SystemExit("texture %s not found in the game archives" % src)
            images[base] = dds.decode_image(data)
        damaged = bool(state.get("damaged"))
        if not damaged:
            intact_images = images
        albedo, nmap, rma, gear_soot = bk.run(intact_images, unit.PAINTS, getattr(unit, "DECALS", ()),
                                              images if damaged else None, aux_div, debug,
                                              getattr(unit, "GRILLES", ()))
        name = state["sheet"]
        write(os.path.join(tex_dir, name + ".dds"), dds.encode_dxt1(albedo), log)
        write(os.path.join(tex_dir, name + "_nrm.dds"), dds.encode_dxt1(nmap, normalize=True), log)
        write(os.path.join(tex_dir, name + "_rma.dds"), dds.encode_dxt1(rma), log)
        texmap = {unit.SHEET + ".tga": name + ".tga"}
        if getattr(unit, "TRACK_SHEET", None):
            tname = state.get("track_sheet", unit.TRACK_SHEET)
            src = dds.decode_image(files.texture(unit.TRACK_SOURCE))
            a, n, r = texbake.track_sheet(src, soot=gear_soot if damaged else 0.0)
            write(os.path.join(tex_dir, tname + ".dds"), dds.encode_dxt1(a), log)
            write(os.path.join(tex_dir, tname + "_nrm.dds"), dds.encode_dxt1(n, normalize=True), log)
            write(os.path.join(tex_dir, tname + "_rma.dds"), dds.encode_dxt1(r), log)
            texmap[unit.TRACK_SHEET + ".tga"] = tname + ".tga"
        deform = None
        if state.get("dent"):
            amp, zmin = state["dent"]

            def deform(sub, pts, amp=amp, zmin=zmin):
                # smooth, repeatable dents: a low-frequency noise vector, fading out toward the running gear
                if sub.startswith("TREADS"):
                    return pts
                d = np.stack([texbake.fbm(pts, 0.33, 101 + 7 * k, 2) - 0.5 for k in range(3)], 1) * 2.0 * amp
                return pts + d * texbake.smoothstep(zmin, zmin + 1.5, pts[:, 2])[:, None]
        path = os.path.join(w3d_dir, state["output"])
        model.export(path, state["container"], texmap, deform, far,
                     float(os.environ.get("GX_BAKE_FAR_SIZE", getattr(unit, "FAR_SIZE", None) or 0.0)))
        with open(path, "rb") as f:
            data = f.read()
        log("  %-28s %9d bytes  sha256 %s" % (state["output"], len(data), hashlib.sha256(data).hexdigest()))
    log("  %s done in %.1f s" % (unit.NAME, time.time() - t0))
    return model, atl, bk


def main():
    args = sys.argv[1:]
    game, out, big, size, use_hd, only = None, None, None, 2048, True, None
    i = 0
    while i < len(args):
        if args[i] == "--game":
            game = os.path.expanduser(args[i + 1]); i += 2
        elif args[i] == "--out":
            out = os.path.abspath(args[i + 1]); i += 2
        elif args[i] == "--big":
            big = os.path.abspath(args[i + 1]); i += 2
        elif args[i] == "--size":
            size = int(args[i + 1]); i += 2
        elif args[i] == "--no-hd":
            use_hd = False; i += 1
        elif args[i] == "--only":
            only = args[i + 1].lower(); i += 2
        else:
            raise SystemExit("unknown argument " + args[i])
    if not game or not out:
        raise SystemExit(__doc__)
    t0 = time.time()
    files = dds.GameFiles(game, ORIGINAL_ARCHIVES)
    hd = dds.GameFiles(game, HD_ARCHIVES) if use_hd else None
    if hd is not None and not hd.index:
        hd = None
    print("paint source: %s" % ("upscaled sheets (generalsx_hd_textures.big)" if hd else "original sheets"))
    units_dir = os.path.join(HERE, "units")
    for fn in sorted(os.listdir(units_dir)):
        if not fn.endswith(".py") or (only and fn[:-3].lower() != only):
            continue
        unit = load_unit(os.path.join(units_dir, fn))
        if getattr(unit, "BAKE", False):
            bake_unit(unit, files, hd, out, size)
    if big:
        os.makedirs(os.path.dirname(big), exist_ok=True)
        build_big.pack_big(out, big)
        with open(big, "rb") as f:
            print("%-30s sha256 %s" % (os.path.basename(big), hashlib.sha256(f.read()).hexdigest()))
    print("total %.1f s" % (time.time() - t0))


if __name__ == "__main__":
    main()
