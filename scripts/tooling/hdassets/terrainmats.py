#!/usr/bin/env python3
# GeneralsX @feature dhaap 08/12/2026 ModernTerrainMaterials offline tool (outputs never committed).
"""
terrainmats.py - PBR material sets for the SM3 terrain (ModernTerrainMaterials).

Input:  CC0 material sets from ambientCG, unzipped by hand into build/terrainmats/dl/<AssetId>/ (one directory
        per download; only the *_Color / *_NormalDX / *_Displacement / *_Roughness images are read, as data).
        The original terrain tiles come from build/hdassets/src (hdassets.py inventory) and Terrain.ini from
        build/hdassets/ini.
Output: build/terrainmats/enc/Art/Textures/gxtm_<slot>.dds  one A8R8G8B8 texture per material slot, full mip chain:
            R = luminance detail ratio (luma / local mean, x0.5: 0.5 = no change) - the colour itself always comes
                from the original tile, so maps keep their palette (runtime mean transfer)
            G/B = tangent normal x/y (*0.5+0.5, x = +u = +world x, y = +v = +world y; DirectX convention)
            A = height (0..1, percentile-normalised, local mean removed)
        build/terrainmats/enc/Art/Textures/gxtm_materials.txt  terrain type -> slot, detail gain (variance transfer:
            relative luma deviation of the original tile / that of the material, clamped)
        build/terrainmats/out/generalsx_hd_terrainmats.big     (pack) and its clone in the runtime dir (install)

Usage:  python3 -I scripts/tooling/hdassets/terrainmats.py build|pack|install|all [--size 1024]
"""

import argparse
import glob
import math
import os
import re
import shutil
import struct
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.abspath(os.path.join(HERE, "..", "..", ".."))
WORK = os.path.join(REPO, "build", "terrainmats")
DL = os.path.join(WORK, "dl")
ENC = os.path.join(WORK, "enc", "Art", "Textures")
OUT = os.path.join(WORK, "out", "generalsx_hd_terrainmats.big")
RUNTIME = os.environ.get("GENERALSX_RUNTIME_DIR", os.path.expanduser("~/GeneralsX/GeneralsZH"))
HD = os.path.join(REPO, "build", "hdassets")

# Material library (global; the game binds the <= 6 sets that cover the most tile area of each map, see
# TerrainShaderSM3::selectMaterials). name, ambientCG id, sand (ripples + sheen), notes.
LIBRARY = [
    ("sand",        "Ground093C",      1),   # smooth wind-blown desert sand (ripples are procedural, along the map breeze)
    ("sandripple",  "Ground097",       1),   # rippled dune sand
    ("dirt",        "Ground102",       0),   # dry compressed dirt
    ("rock",        "Rock055",         0),   # beige cliff rock, cracked slabs
    ("grass",       "Grass004",        0),   # dense green grass
    ("grassdirt",   "Ground037",       0),   # patchy grass on earth (dry / desert grass)
    # GeneralsX @feature dhaap 08/12/2026 ModernTerrainMaterials stage 2: urban / winter sets
    ("asphalt",     "Asphalt031",      0),   # clean fine-aggregate asphalt (roads, parking lots)
    ("asphaltworn", "Asphalt026C",     0),   # worn, cracked asphalt
    ("concrete",    "Concrete042A",    0),   # cast concrete / pavement
    ("snow",        "Snow010A",        0),   # wind-shaped snow (ambient occlusion folded into the detail, see AO_DETAIL)
    ("gravel",      "Gravel040",       0),   # fine grey gravel (gravel roads)
    ("cobble",      "PavingStones070", 0),   # cobblestones
]
SET_INDEX = {s[0]: i for i, s in enumerate(LIBRARY)}
# When a map has more than six sets, a set without a slot uses its fallback (if that one got a slot).
FALLBACK = {"sandripple": "sand", "asphaltworn": "asphalt", "gravel": "dirt"}
# Sets whose colour map is almost flat (snow, smooth concrete): their ambient occlusion is folded into the luminance
# detail with this exponent so the relief still reads where the normals fade out.
AO_DETAIL = {"snow": 0.8, "concrete": 0.4}

# Small explicit mapping table (lower-case terrain type name -> set or None), checked before the heuristics.
MAPPING = {
    "sandtype3wavy": "sandripple",
    "sandlargetype4": "sandripple",
    "sandlargetype4grassy": "sand",
    "sandmediumtype5c": "dirt",      # texture TMDirt07e
    "asphalttype3": "asphaltworn",   # darker, patched
    "cobble04": "dirt",              # TLCobble04: mostly packed dirt
    "cobble03": "gravel",            # TLCobble03: loose rounded stones
    "snowtype7": "grassdirt",        # TMSnow03a: dry grass with a little snow
    "rocksmediumtype1snow2": "rock",
}
# Albedo replacement per set (0 = detail on the original tile only, 1 = the set's structure replaces the tile's painted
# texture, colour-matched to the tile's mean; strong painted features such as parking lines stay, see the shader).
REPLACE = {"asphalt": 1.0, "asphaltworn": 1.0, "concrete": 0.9, "snow": 1.0, "cobble": 1.0}

NONE_WORDS = ("wood", "water", "roof", "crater", "farm", "crop", "brick", "tile")
CLASS_WORDS = [
    ("asphalt", ("asph", "parkinglot", "street", "parking")),
    ("concrete", ("concrete", "conc", "pave", "sidewalk", "plaza", "urban")),
    ("cobble", ("cobble",)),
    ("sandripple", ("wavy", "dune", "ripple")),
    ("rock", ("cliff", "rock", "mountain", "rugged", "stone", "boulder")),
    ("snow", ("snow", "ice")),
    ("sand", ("sand", "beach", "desert")),
    ("gravel", ("gravel",)),
    ("dirt", ("dirt", "mud", "ground", "soil", "trail", "path")),
    ("grass", ("grass", "gras", "field", "forest", "lawn", "meadow", "moss")),
]

# Road types (Roads.ini texture, lower case without extension, prefix match) -> set. Roads are meshes drawn by
# W3DRoadBuffer; the material is applied in their sun-shadow modulate pass. Markings / decals stay unmapped.
ROAD_RULES = [
    ("trtwolane", "asphalt"), ("trfourlane", "asphalt"), ("trtasflt", "asphalt"),
    ("trsidewalk", "concrete"), ("trcobbroad", "cobble"), ("trcobblestones", "cobble"),
    ("trgravelroad", "gravel"), ("trdirtroad", "dirt"), ("trdirtpath", "dirt"), ("trsandroad", "sand"),
]
# Road textures keep their painted mid-scale structure (cracks, patches, kerbs: the sets' detail is too fine to replace
# it at RTS zoom), so roads use detail mode: the set's luminance detail, normals and specular on top.
ROAD_REPLACE = {}


def log(m):
    print(m, flush=True)


def find_set_file(asset, kind):
    hits = sorted(glob.glob(os.path.join(DL, asset, f"{asset}_*_{kind}.jpg")) +
                  glob.glob(os.path.join(DL, asset, f"{asset}_*_{kind}.png")))
    return hits[0] if hits else None


# ----------------------------------------------------------------------------- image helpers (numpy)
def np_img(path, size, mode="RGB"):
    import numpy as np
    from PIL import Image
    im = Image.open(path)
    im.load()
    im = im.convert(mode)
    if im.size != (size, size):
        im = im.resize((size, size), Image.LANCZOS)
    return np.asarray(im).astype(np.float32) / 255.0


def wrap_blur(a, sigma):
    """Gaussian blur with wrap-around (tileable), via FFT."""
    import numpy as np
    h, w = a.shape
    fy = np.fft.fftfreq(h)[:, None]
    fx = np.fft.fftfreq(w)[None, :]
    g = np.exp(-2.0 * (math.pi ** 2) * (sigma ** 2) * (fx * fx + fy * fy))
    return np.real(np.fft.ifft2(np.fft.fft2(a) * g)).astype(np.float32)


def luma(rgb):
    return rgb[..., 0] * 0.299 + rgb[..., 1] * 0.587 + rgb[..., 2] * 0.114


def write_dds_argb(path, levels):
    """levels: list of HxWx4 uint8 arrays (R,G,B,A), mip 0 first. Writes an uncompressed A8R8G8B8 DDS."""
    h, w = levels[0].shape[:2]
    DDSD_CAPS, DDSD_HEIGHT, DDSD_WIDTH, DDSD_PITCH, DDSD_PIXELFORMAT, DDSD_MIPMAPCOUNT = 1, 2, 4, 8, 0x1000, 0x20000
    flags = DDSD_CAPS | DDSD_HEIGHT | DDSD_WIDTH | DDSD_PITCH | DDSD_PIXELFORMAT | DDSD_MIPMAPCOUNT
    pf = struct.pack("<II4sIIIII", 32, 0x41, b"\0\0\0\0", 32, 0x00FF0000, 0x0000FF00, 0x000000FF, 0xFF000000)
    caps = 0x1000 | 0x400000 | 0x8   # TEXTURE | MIPMAP | COMPLEX
    hdr = struct.pack("<IIIIIII", 124, flags, h, w, w * 4, 0, len(levels)) + b"\0" * 44 + pf + struct.pack("<IIIII", caps, 0, 0, 0, 0)
    with open(path + ".tmp", "wb") as f:
        f.write(b"DDS ")
        f.write(hdr)
        for lv in levels:
            bgra = lv[..., [2, 1, 0, 3]]
            f.write(bgra.astype("uint8").tobytes())
    os.replace(path + ".tmp", path)


def mip_chain(rgba):
    """rgba float HxWx4 (R detail, G/B normal xy encoded, A height). Box mips; normals renormalised (xy only)."""
    import numpy as np
    levels = []
    cur = rgba
    while True:
        levels.append(np.clip(cur * 255.0 + 0.5, 0, 255).astype("uint8"))
        h, w = cur.shape[:2]
        if h == 1 and w == 1:
            break
        cur = cur.reshape(h // 2, 2, w // 2, 2, 4).mean(axis=(1, 3))
    return levels


# ----------------------------------------------------------------------------- build
def build_slot(name, asset, size):
    import numpy as np
    col = find_set_file(asset, "Color")
    nrm = find_set_file(asset, "NormalDX")
    disp = find_set_file(asset, "Displacement")
    if not (col and nrm and disp):
        raise SystemExit(f"[build] {asset}: Color/NormalDX/Displacement not found in {DL}/{asset}")
    rgb = np_img(col, size)
    L = luma(rgb) + 1e-3
    # Luminance detail relative to a wide tileable local mean (removes baked large-scale shading that would tile).
    ratio = L / np.maximum(wrap_blur(L, size / 16.0), 1e-3)
    ao = find_set_file(asset, "AmbientOcclusion")
    if name in AO_DETAIL and ao:
        A = np_img(ao, size, "L") + 1e-3
        ratio = ratio * (A / np.maximum(wrap_blur(A, size / 16.0), 1e-3)) ** AO_DETAIL[name]
    # Keep the detail in a sane range; R = ratio * 0.5
    ratio = np.clip(ratio, 0.25, 1.95)
    n = np_img(nrm, size) * 2.0 - 1.0
    nxy = n[..., :2]
    # remove any average tilt (keeps flat ground flat on average)
    nxy = nxy - nxy.reshape(-1, 2).mean(axis=0)
    h = np_img(disp, size, "L")
    h = h - wrap_blur(h, size / 12.0)
    lo, hi = np.percentile(h, 1.0), np.percentile(h, 99.0)
    h = np.clip((h - lo) / max(hi - lo, 1e-4), 0.0, 1.0)
    rgba = np.stack([ratio * 0.5, nxy[..., 0] * 0.5 + 0.5, nxy[..., 1] * 0.5 + 0.5, h], axis=-1)
    os.makedirs(ENC, exist_ok=True)
    write_dds_argb(os.path.join(ENC, f"gxtm_{name}.dds"), mip_chain(rgba))
    rel = float(np.std(ratio))
    rough = find_set_file(asset, "Roughness")
    r_mean = float(np.mean(np_img(rough, 256, "L"))) if rough else 0.8
    log(f"[build] gxtm_{name}.dds <- {asset} ({size}px) detail std {rel:.3f} roughness {r_mean:.2f}")
    return rel, r_mean


def tile_sources():
    idx = {}
    for tag in ("base_Terrain", "TerrainZH"):   # ZH wins
        for p in glob.glob(os.path.join(HD, "src", tag, "Art", "Terrain", "*.*")):
            idx[os.path.splitext(os.path.basename(p))[0].lower()] = p
    return idx


def tile_stats(path):
    """(relative luma std after removing the tile's large-scale shading, mean rgb) of an original terrain tile."""
    import numpy as np
    from PIL import Image
    im = Image.open(path)
    im.load()
    a = np.asarray(im.convert("RGB").resize((128, 128), Image.BILINEAR)).astype(np.float32) / 255.0
    L = luma(a) + 1e-3
    r = L / np.maximum(wrap_blur(L, 8.0), 1e-3)
    return float(np.std(r)), a.reshape(-1, 3).mean(axis=0)


def _sat(rgb):
    return (max(rgb) - min(rgb)) / max(max(rgb), 1e-3)


def classify(name, texture, mean_rgb):
    """-> (set name or None, albedo replacement 0..1)"""
    n = name.lower()
    c = MAPPING.get(n, "")
    if c == "":
        t = os.path.splitext(texture.lower())[0]
        if any(w in n for w in NONE_WORDS):
            return None, 0.0
        hits = [c for c, words in CLASS_WORDS if any(w in n for w in words)]
        if not hits:   # texture naming convention: TX/TM/TL/TT + Sand/Dirt/Gras/Cliff/Rock...
            if any(w in t for w in NONE_WORDS):
                return None, 0.0
            hits = [c for c, words in CLASS_WORDS if any(w in t for w in words)]
        if not hits:
            return None, 0.0
        if "transition" in n and len(hits) > 1 and mean_rgb is not None:
            r, g, b = mean_rgb
            hits = ["grass"] if g > r * 1.02 and g > b * 1.1 else [h for h in hits if h != "grass"] or hits
        # snow named types that are clearly coloured (yellow sand, green grass with a little snow) use their ground set
        if hits[0] == "snow" and mean_rgb is not None and _sat(mean_rgb) > 0.2 and len(hits) > 1:
            hits = hits[1:]
        c = hits[0]
    if c is None:
        return None, 0.0
    if c == "grass" and mean_rgb is not None:
        r, g, b = mean_rgb
        if g < r * 1.05 or _sat(mean_rgb) < 0.25:   # dry / yellow desert grass
            c = "grassdirt"
    rep = REPLACE.get(c, 0.0)
    if c == "snow" and mean_rgb is not None:   # only bright snow is replaced; snow-dusted ground keeps its tile
        lum = float(luma(mean_rgb)) * 255.0
        rep *= min(max((lum - 175.0) / 35.0, 0.0), 1.0)
    return c, rep


def road_sources():
    idx = {}
    for tag in ("base_Textures", "TexturesZH"):   # ZH wins
        for p in glob.glob(os.path.join(HD, "src", tag, "Art", "Textures", "*.*")):
            idx[os.path.splitext(os.path.basename(p))[0].lower()] = p
    return idx


def road_mean(path):
    """Median rgb over the opaque texels of a road texture (alpha > 0.5; the median ignores lane markings), and the
    relative luma std there."""
    import numpy as np
    from PIL import Image
    im = Image.open(path)
    im.load()
    a = np.asarray(im.convert("RGBA").resize((128, 128), Image.BILINEAR)).astype(np.float32) / 255.0
    m = a[..., 3] > 0.5
    if m.sum() < 16:
        return None, None
    rgb = a[..., :3][m]
    L = luma(a[..., :3]) + 1e-3
    r = (L / np.maximum(wrap_blur(L, 8.0), 1e-3))[m]
    return float(np.std(r)), np.median(rgb, axis=0)


def cmd_build(args):
    sys.path.insert(0, HERE)
    import hdassets as H  # noqa: E402
    mat_std = {}
    rough = {}
    for name, asset, _sand in LIBRARY:
        mat_std[name], rough[name] = build_slot(name, asset, args.size)
    terrains = H.ini_blocks(H.ini_files("Terrain.ini"), "Terrain")
    if not terrains:
        raise SystemExit("[build] no Terrain.ini under build/hdassets/ini (run hdassets.py inventory first)")
    src = tile_sources()
    lines = ["# GeneralsX ModernTerrainMaterials library. Generated by terrainmats.py.",
             "# set <name> <mean roughness> <sand 0/1> <fallback set or ->   (texture Art/Textures/gxtm_<name>.dds)"]
    for name, asset, sand in LIBRARY:
        lines.append(f"# set {name} {rough[name]:.2f} {sand} {FALLBACK.get(name, '-')}")
    lines.append("# <terrain type> <set> <detail gain> <albedo replace 0..1> <mean r g b of the original tile, 0..255>")
    counts = {}
    for tname in sorted(terrains):
        m = re.search(r"Texture\s*=\s*(\S+)", terrains[tname], re.I)
        tex = m.group(1) if m else ""
        tpath = src.get(os.path.splitext(tex.lower())[0])
        std, mean = (tile_stats(tpath) if tpath else (None, None))
        slot, rep = classify(tname, tex, mean)
        counts[slot] = counts.get(slot, 0) + 1
        if slot is None:
            continue
        lo = 0.8 if rep > 0 else 0.6
        gain = 1.0 if std is None else min(max(std / max(mat_std[slot], 1e-3), lo), 1.3)
        if mean is None:
            rep, mean = 0.0, (0.5, 0.5, 0.5)
        rgb = " ".join(str(int(round(v * 255))) for v in mean)
        lines.append(f"{tname} {slot} {gain:.2f} {rep:.2f} {rgb}")
    # Road textures (W3DRoadBuffer meshes)
    roads = H.ini_blocks(H.ini_files("Roads.ini"), "Road")
    rsrc = road_sources()
    lines.append("# road <road texture, lower case, no extension> <set> <detail gain> <albedo replace> <mean r g b>")
    nroads = 0
    for rname in sorted(roads):
        m = re.search(r"Texture\s*=\s*(\S+)", roads[rname], re.I)
        if not m:
            continue
        tex = os.path.splitext(m.group(1).lower())[0]
        st = next((s for pre, s in ROAD_RULES if tex.startswith(pre)), None)
        p = rsrc.get(tex)
        if st is None or p is None:
            continue
        std, mean = road_mean(p)
        if mean is None:
            continue
        rep = ROAD_REPLACE.get(st, 0.0)
        gain = min(max(std / max(mat_std[st], 1e-3), 0.8 if rep > 0 else 0.6), 1.3)
        rgb = " ".join(str(int(round(v * 255))) for v in mean)
        lines.append(f"road {tex} {st} {gain:.2f} {rep:.2f} {rgb}")
        nroads += 1
    with open(os.path.join(ENC, "gxtm_materials.txt"), "w") as f:
        f.write("\n".join(lines) + "\n")
    log(f"[build] mapping: {len(terrains)} terrain types, per set {counts}; {nroads} road textures")


def cmd_pack(args):
    sys.path.insert(0, os.path.join(REPO, "scripts", "tooling"))
    import build_big  # noqa: E402
    os.makedirs(os.path.dirname(OUT), exist_ok=True)
    build_big.pack_big(os.path.join(WORK, "enc"), OUT)
    log(f"[pack] {OUT} {os.path.getsize(OUT)/1e6:.1f} MB")


def cmd_install(args):
    dst = os.path.join(RUNTIME, os.path.basename(OUT))
    if os.path.exists(dst):
        os.remove(dst)
    if subprocess.run(["cp", "-c", OUT, dst], stderr=subprocess.DEVNULL).returncode != 0:
        shutil.copy2(OUT, dst)
    log(f"[install] {dst}")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("cmd", choices=["build", "pack", "install", "all"])
    ap.add_argument("--size", type=int, default=1024)
    a = ap.parse_args()
    if a.cmd in ("build", "all"):
        cmd_build(a)
    if a.cmd in ("pack", "all"):
        cmd_pack(a)
    if a.cmd in ("install", "all"):
        cmd_install(a)


if __name__ == "__main__":
    main()
