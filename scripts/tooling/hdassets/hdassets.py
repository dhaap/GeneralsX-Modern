#!/usr/bin/env python3
# GeneralsX @feature Claude 29/11/2026 Phase 4 HD texture pipeline (personal use only, outputs never committed).
"""
hdassets.py - reproducible, resumable AI-upscale pipeline for C&C Generals Zero Hour textures.

Subcommands (run in order; each one is resumable):
  inventory   extract every .tga/.dds from the texture-bearing .big archives -> build/hdassets/src, inventory.csv
  classify    categorise textures (model/terrain/fx/water/ui/tiny/zhc/normal/code) -> classify.csv
  mapuse      list the textures a map uses (terrain classes + object models) -> lists/<map>.txt
  upscale     Real-ESRGAN (RGB) + Lanczos (alpha) -> build/hdassets/up/<relpath>.png
  encode      DDS (DXT1/DXT5, full mip chain) or 4x terrain TGA -> build/hdassets/enc/<group>/<relpath>
  run         upscale + encode --prune in batches (the full job; resumable)
  normals     <base>_nrm.dds tangent-space normal map sidecars from the albedo (multi-cue height->normal, no AI)
              -> build/hdassets/enc/normals/Art/Textures/ (read by the ModernNormalMaps MeshLit path)
  rma         <base>_rma.dds roughness / metal / AO sidecars from the albedo -> build/hdassets/enc/rma/Art/Textures/
              (read by the ModernPBRMaps MeshLit material path); then: pack --groups rma, install --groups rma
  pack        build/hdassets/out/generalsx_hd_<group>.big (one archive per group, A/B by moving files)
  install / uninstall   clone/remove generalsx_hd_*.big in the runtime dir
  status      counts per category / stage

All outputs derive from EA assets: personal use only. Everything is written under build/hdassets/ (gitignored).
Original .big files are only ever opened read-only.
"""

import argparse
import csv
import glob
import math
import os
import re
import shutil
import struct
import subprocess
import sys
import time

REPO = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", ".."))
WORK = os.path.join(REPO, "build", "hdassets")
ESRGAN = os.path.join(REPO, "build", "tools", "realesrgan", "realesrgan-ncnn-vulkan")
DEFAULT_GAME_DIR = os.environ.get("GENERALSX_GAME_DIR", os.path.expanduser("~/GeneralsX/GeneralsZH"))
DEFAULT_RUNTIME_DIR = os.environ.get("GENERALSX_RUNTIME_DIR", os.path.expanduser("~/GeneralsX/GeneralsZH"))

# Highest priority first. ZH archives override the base Generals ones (ZH_Generals/).
TEXTURE_ARCHIVES = [
    "TexturesZH.big", "TerrainZH.big", "W3DZH.big", "WindowZH.big", "EnglishZH.big",
    "ZH_Generals/Textures.big", "ZH_Generals/Terrain.big", "ZH_Generals/W3D.big",
    "ZH_Generals/Window.big", "ZH_Generals/English.big",
]
INI_ARCHIVES = ["INIZH.big", "ZH_Generals/INI.big"]
MODEL_ARCHIVES = ["W3DZH.big", "ZH_Generals/W3D.big"]
MAP_ARCHIVES = ["MapsZH.big", "ZH_Generals/maps.big"]

TEX_EXT = (".tga", ".dds")

# Category -> (default action, Real-ESRGAN model, max output dim, output group/.big)
CATEGORIES = {
    "model":   ("process", "realesrgan-x4plus", 2048, "textures"),
    "terrain": ("process", "realesrgan-x4plus", 0,    "terrain"),   # exactly 4x, no cap
    "road":    ("process", "realesrgan-x4plus", 2048, "textures"),
    "water":   ("process", "realesrgan-x4plus", 2048, "water"),
    "fx":      ("process", "realesrgan-x4plus", 1024, "fx"),
    "ui":      ("skip", None, 0, None),
    "tiny":    ("skip", None, 0, None),
    "zhc":     ("skip", None, 0, None),
    "normal":  ("skip", None, 0, None),
    "code":    ("skip", None, 0, None),
    "tree":    ("skip", None, 0, None),
    "large":   ("skip", None, 0, None),
}


def log(msg):
    print(msg, flush=True)


# ----------------------------------------------------------------------------- BIG reading
def big_entries(path):
    """Return [(name_with_forward_slashes, offset, size)] of a BIGF/BIG4 archive."""
    with open(path, "rb") as f:
        hdr = f.read(16)
        if hdr[:4] not in (b"BIGF", b"BIG4"):
            raise ValueError(f"not a BIG archive: {path}")
        count = struct.unpack(">I", hdr[8:12])[0]
        first = struct.unpack(">I", hdr[12:16])[0]
        table = f.read(first - 16)
    out, pos = [], 0
    for _ in range(count):
        off, size = struct.unpack(">II", table[pos:pos + 8])
        end = table.index(b"\0", pos + 8)
        name = table[pos + 8:end].decode("latin1").replace("\\", "/")
        pos = end + 1
        out.append((name, off, size))
    return out


def big_read(path, off, size):
    with open(path, "rb") as f:
        f.seek(off)
        return f.read(size)


def archive_tag(arch):
    return arch.replace("ZH_Generals/", "base_").replace(".big", "")


# ----------------------------------------------------------------------------- texture headers
def parse_dds(data):
    if data[:4] != b"DDS " or len(data) < 128:
        return None
    h, w = struct.unpack("<II", data[12:20])
    mips = struct.unpack("<I", data[28:32])[0] or 1
    pf_flags = struct.unpack("<I", data[80:84])[0]
    fourcc = data[84:88]
    bits = struct.unpack("<I", data[88:92])[0]
    amask = struct.unpack("<I", data[104:108])[0]
    if pf_flags & 0x4:
        fmt = fourcc.decode("latin1", "replace")
    else:
        fmt = {32: "A8R8G8B8" if amask else "X8R8G8B8", 24: "R8G8B8", 16: "RGB16"}.get(bits, f"RGB{bits}")
    return w, h, fmt, mips


def parse_tga(data):
    if len(data) < 18:
        return None
    img_type = data[2]
    w, h = struct.unpack("<HH", data[12:16])
    bpp = data[16]
    abits = data[17] & 0x0F
    fmt = f"TGA{bpp}" + ("RLE" if img_type & 0x08 else "") + (f"a{abits}" if abits else "")
    return w, h, fmt, 1


def alpha_kind(img):
    """none / binary / smooth, from a Pillow image."""
    import numpy as np
    if img.mode not in ("RGBA", "LA"):
        return "none"
    a = np.asarray(img.getchannel("A"))
    if a.min() >= 250:
        return "none"
    mid = ((a > 8) & (a < 247)).mean()
    return "binary" if mid < 0.002 else "smooth"


def open_texture(path):
    from PIL import Image
    img = Image.open(path)
    img.load()
    if img.mode not in ("RGB", "RGBA"):
        img = img.convert("RGBA" if ("A" in img.mode or "transparency" in img.info) else "RGB")
    return img


# ----------------------------------------------------------------------------- CSV helpers
def read_csv(path):
    with open(path, newline="") as f:
        return list(csv.DictReader(f))


def write_csv(path, rows, fields):
    tmp = path + ".tmp"
    with open(tmp, "w", newline="") as f:
        w = csv.DictWriter(f, fieldnames=fields)
        w.writeheader()
        for r in rows:
            w.writerow({k: r.get(k, "") for k in fields})
    os.replace(tmp, path)


def texkey(relpath):
    d, b = os.path.split(relpath.lower())
    return d + "/" + os.path.splitext(b)[0]


# ----------------------------------------------------------------------------- inventory
def cmd_inventory(args):
    srcroot = os.path.join(WORK, "src")
    os.makedirs(srcroot, exist_ok=True)
    rows = []
    for prio, arch in enumerate(TEXTURE_ARCHIVES):
        path = os.path.join(args.game_dir, arch)
        if not os.path.isfile(path):
            log(f"[inventory] missing archive {path} (skipped)")
            continue
        tag = archive_tag(arch)
        n = 0
        for name, off, size in big_entries(path):
            if not name.lower().endswith(TEX_EXT):
                continue
            local = os.path.join(srcroot, tag, name)
            if not (os.path.isfile(local) and os.path.getsize(local) == size):
                os.makedirs(os.path.dirname(local), exist_ok=True)
                with open(local, "wb") as f:
                    f.write(big_read(path, off, size))
            with open(local, "rb") as f:
                head = f.read(128)
            info = parse_dds(head) if name.lower().endswith(".dds") else parse_tga(head)
            w, h, fmt, mips = info if info else (0, 0, "?", 0)
            rows.append(dict(key=texkey(name), relpath=name, archive=arch, prio=prio,
                             src=os.path.relpath(local, WORK), ext=os.path.splitext(name)[1].lower(),
                             width=w, height=h, format=fmt, mips=mips, bytes=size))
            n += 1
        log(f"[inventory] {arch}: {n} textures")

    # Effective file per key, as the engine resolves it: DDS beats TGA for the same base name
    # (DDSFileClass is tried first), then archive priority (ZH over base), except that
    # W3DFileSystem::reprioritizeTexturesBySize (PRIORITIZE_TEXTURES_BY_SIZE) lets a larger
    # ZH_Generals/Textures.big file win over the same Art/Textures file in TexturesZH.big.
    best = {}
    for r in rows:
        rank = (0 if r["ext"] == ".dds" else 1, r["prio"])
        if r["key"] not in best or rank < best[r["key"]][0]:
            best[r["key"]] = (rank, r)
    for r in rows:
        cur = best[r["key"]][1]
        if (r is not cur and r["ext"] == cur["ext"] and cur["archive"] == "TexturesZH.big"
                and r["archive"] == "ZH_Generals/Textures.big" and r["relpath"].lower().startswith("art/textures/")
                and r["bytes"] > cur["bytes"]):
            best[r["key"]] = (best[r["key"]][0], r)
    for r in rows:
        r["effective"] = 1 if best[r["key"]][1] is r else 0

    # Alpha analysis only for effective files.
    t0 = time.time()
    for r in rows:
        r["alpha"] = ""
        if r["effective"]:
            try:
                r["alpha"] = alpha_kind(open_texture(os.path.join(WORK, r["src"])))
            except Exception as e:  # noqa: BLE001
                r["alpha"] = "error"
                log(f"[inventory] decode failed {r['relpath']}: {e}")
    fields = ["key", "relpath", "archive", "src", "ext", "width", "height", "format", "mips", "alpha", "effective", "bytes"]
    write_csv(os.path.join(WORK, "inventory.csv"), rows, fields)
    eff = [r for r in rows if r["effective"]]
    log(f"[inventory] {len(rows)} texture files, {len(eff)} effective, alpha analysed in {time.time()-t0:.0f}s")
    _extract_inis(args.game_dir)


def _extract_inis(game_dir):
    """Extract Data/INI from INI archives (ZH first, base fills gaps) -> build/hdassets/ini/."""
    out = os.path.join(WORK, "ini")
    seen = set()
    for arch in INI_ARCHIVES:
        path = os.path.join(game_dir, arch)
        if not os.path.isfile(path):
            continue
        for name, off, size in big_entries(path):
            if not name.lower().endswith(".ini") or name.lower() in seen:
                continue
            seen.add(name.lower())
            local = os.path.join(out, archive_tag(arch), name)
            if not os.path.isfile(local):
                os.makedirs(os.path.dirname(local), exist_ok=True)
                with open(local, "wb") as f:
                    f.write(big_read(path, off, size))
    log(f"[inventory] {len(seen)} INI files extracted")


def ini_files(subpattern):
    """Effective INI files (ZH beats base by path) matching a glob relative to Data/INI."""
    import fnmatch
    res = {}
    for tag in ("base_INI", "INIZH"):  # later wins
        root = os.path.join(WORK, "ini", tag, "Data", "INI")
        for d, _, files in os.walk(root):
            for fn in files:
                p = os.path.join(d, fn)
                rel = os.path.relpath(p, root).lower()
                # case-insensitive glob ('**/' also matches zero directories)
                if fnmatch.fnmatch(rel, subpattern.lower()) or fnmatch.fnmatch(rel, subpattern.lower().replace("**/", "")):
                    res[rel] = p
    return list(res.values())


def ini_texture_refs(files, key_regex=r"\w*texture\w*|particlename|\w*image\w*"):
    refs = set()
    pat = re.compile(r"^\s*(" + key_regex + r")\s*=\s*([\w\-\.]+\.(?:tga|dds))", re.I | re.M)
    for p in files:
        txt = open(p, "rb").read().decode("latin1")
        for m in pat.finditer(txt):
            refs.add(os.path.splitext(m.group(2).lower())[0])
    return refs


def code_texture_refs():
    refs = set()
    pat = re.compile(rb'"([A-Za-z0-9_\-]+)\.(?:tga|dds)"', re.I)
    for top in ("Core", "GeneralsMD/Code"):
        for root, _, files in os.walk(os.path.join(REPO, top)):
            for fn in files:
                if fn.endswith((".cpp", ".h", ".inl")):
                    try:
                        data = open(os.path.join(root, fn), "rb").read()
                    except OSError:
                        continue
                    for m in pat.finditer(data):
                        refs.add(m.group(1).decode().lower())
    return refs


# ----------------------------------------------------------------------------- classify
# NB: Generals uses _N = night, _S = snow, _D = damaged variants (not normal maps). The fixed-function
# renderer has no normal maps, so only obvious bump/normal names are skipped.
NORMAL_RE = re.compile(r"(_nrm|_norm|normal|bump\d*)$", re.I)
WATER_RE = re.compile(r"(water|wave|caust|^tssky|^tscloud)", re.I)
# Cameos/command-bar art not caught by MappedImages (SC*/SN*/SU*/SA* followed by UI words).
UI_PREFIX_RE = re.compile(r"^(sn(?!ow)|sc[cu]|sa(cb|cmd|control|user|faction)|loadpage|loadscreen|mainmenu|mapselect|scoresc|cursor|font|logo)", re.I)


def classify_row(r, sets, args):
    base = os.path.basename(r["key"])
    d = r["relpath"].lower()
    w, h = int(r["width"] or 0), int(r["height"] or 0)
    m = max(w, h)
    if base.startswith("zhc"):
        return "zhc", "house-colour palette texture (exact palette row, recolored at load)"
    if base in sets["ui"]:
        return "ui", "MappedImages atlas (exact pixel coordinates)"
    if r["archive"].startswith(("WindowZH", "EnglishZH", "ZH_Generals/Window", "ZH_Generals/English")) or "/english/" in d:
        return "ui", "UI/localised archive"
    if d.startswith("art/terrain/"):
        if base not in sets["terrain"]:
            # W3DTreeBuffer reads Art/Terrain/<tree>.tga through WorldHeightMap::countTiles with
            # expectedTileCount=0, which treats an ambiguous (e.g. 256px) sheet as a legacy 64px grid.
            return "tree", "Art/Terrain non-terrain sheet (W3DTreeBuffer: HD size would be misread as 4x4 legacy tiles)"
        if m <= 32:
            return "tiny", "32px half tile"
        return "terrain", "terrain tile sheet (64px cells -> 256px)"
    if m <= 32:
        return "tiny", f"{w}x{h}"
    if NORMAL_RE.search(base):
        return "normal", "normal/bump map"
    if base in sets["code"]:
        return "code", "texture name hard-coded in engine source (size assumptions possible)"
    if UI_PREFIX_RE.match(base):
        return "ui", "UI name prefix"
    if base in sets["road"]:
        return "road", "Roads.ini"
    if base in sets["water"] or WATER_RE.search(base):
        return "water", "water/sky"
    if base in sets["fx"] or base.startswith(("ex", "fx", "pt_")):
        return "fx", "particle/FX"
    if m >= args.max_dim:
        return "large", "already >= max output dim"
    return "model", "model texture (unit/building/prop)"


def cmd_classify(args):
    inv = read_csv(os.path.join(WORK, "inventory.csv"))
    sets = {
        "ui": ini_texture_refs(ini_files("MappedImages/**/*.ini"), r"texture"),
        "fx": ini_texture_refs(ini_files("ParticleSystem.ini")) | ini_texture_refs(ini_files("Default/ParticleSystem.ini")),
        "road": ini_texture_refs(ini_files("Roads.ini")),
        "water": ini_texture_refs(ini_files("Water.ini")) | ini_texture_refs(ini_files("Weather.ini")),
        "code": code_texture_refs(),
        "terrain": ini_texture_refs(ini_files("Terrain.ini"), r"texture"),
    }
    log("[classify] reference sets: " + ", ".join(f"{k}={len(v)}" for k, v in sets.items()))
    rows = []
    for r in inv:
        if not int(r["effective"]):
            continue
        cat, why = classify_row(r, sets, args)
        action, model, cap, group = CATEGORIES[cat]
        w, h = int(r["width"]), int(r["height"])
        out_w = out_h = 0
        out_rel = out_fmt = ""
        if action == "process":
            if cat == "terrain":
                scale = 4.0
            else:
                cap = cap or args.max_dim
                scale = min(4.0, cap / max(w, h))
                if scale < 1.5:
                    action, why = "skip", f"would gain < 1.5x under cap {cap}"
            out_w, out_h = int(round(w * scale)), int(round(h * scale))
            if cat != "terrain":
                out_w, out_h = max(4, out_w // 4 * 4), max(4, out_h // 4 * 4)
                out_rel = os.path.splitext(r["relpath"])[0] + ".dds"
                out_fmt = "DXT1" if r["alpha"] in ("none", "") else "DXT5"
            else:
                out_rel = r["relpath"]
                out_fmt = "TGA32" if r["alpha"] in ("binary", "smooth") or "a8" in r["format"] else "TGA24"
        rows.append(dict(r, category=cat, action=action, reason=why, model=model or "", group=group or "",
                         out_w=out_w, out_h=out_h, out_relpath=out_rel, out_format=out_fmt))
    fields = list(inv[0].keys()) + ["category", "action", "reason", "model", "group", "out_w", "out_h", "out_relpath", "out_format"]
    _invalidate_changed(rows)
    write_csv(os.path.join(WORK, "classify.csv"), rows, fields)
    _print_summary(rows)


def _invalidate_changed(new_rows):
    """Resumability guard: delete upscaled/encoded outputs whose plan changed since the previous
    classify (different source file, output size/format/path, or no longer processed); otherwise
    upscale/encode would keep stale outputs because they skip existing files."""
    old_path = os.path.join(WORK, "classify.csv")
    if not os.path.isfile(old_path):
        return
    plan = ("src", "action", "group", "out_w", "out_h", "out_relpath", "out_format")
    new = {r["key"]: tuple(str(r.get(k, "")) for k in plan) for r in new_rows}
    removed = 0
    for o in read_csv(old_path):
        if o["action"] != "process" or new.get(o["key"]) == tuple(o.get(k, "") for k in plan):
            continue
        for p in (up_path(o), enc_path(o)):
            if os.path.isfile(p):
                os.remove(p)
                removed += 1
    if removed:
        log(f"[classify] removed {removed} stale upscaled/encoded outputs (plan changed)")


def _print_summary(rows):
    from collections import Counter
    c = Counter((r["category"], r["action"]) for r in rows)
    px = Counter()
    for r in rows:
        if r["action"] == "process":
            px[r["category"]] += int(r["width"]) * int(r["height"])
    for (cat, act), n in sorted(c.items()):
        extra = f"  src Mpx={px[cat]/1e6:.1f}" if act == "process" else ""
        log(f"  {cat:8s} {act:7s} {n:5d}{extra}")


# ----------------------------------------------------------------------------- selection
def load_selection(args):
    rows = read_csv(os.path.join(WORK, "classify.csv"))
    rows = [r for r in rows if r["action"] == "process"]
    if args.category:
        cats = set(args.category.split(","))
        rows = [r for r in rows if r["category"] in cats]
    if args.list:
        wanted = set()
        for line in open(args.list):
            line = line.strip().lower()
            if line and not line.startswith("#"):
                wanted.add(os.path.splitext(os.path.basename(line))[0])
        rows = [r for r in rows if os.path.basename(r["key"]) in wanted]
    if getattr(args, "list_keys", None) is not None:
        rows = [r for r in rows if r["key"] in args.list_keys]
    if args.limit:
        rows = rows[: args.limit]
    return rows


def up_path(r):
    return os.path.join(WORK, "up", os.path.splitext(r["relpath"])[0] + ".png")


def enc_path(r):
    return os.path.join(WORK, "enc", r["group"], r["out_relpath"])


# ----------------------------------------------------------------------------- upscale
def blend_detail(orig_rgb, esr_rgb, mode, gain):
    """Real-ESRGAN x4plus 'denoises': it lowers contrast ~30-50% and can shift hue (grass gets
    darker/greyer), so textures look flat in game. 'detail' keeps the original's low frequencies
    (colour/brightness, Gaussian sigma = 1 source pixel) and adds Real-ESRGAN's high frequencies
    with a gain, then back-projects (see below):
        out = gauss(lanczos(orig), s) + gain * (esr - gauss(esr, s)),  s = scale
    (A plain Lanczos base without the blur re-introduces the original's per-pixel noise as blobs.)
    'esrgan' returns the raw model output."""
    if mode == "esrgan":
        return esr_rgb
    import numpy as np
    from PIL import Image, ImageFilter
    scale = esr_rgb.size[0] / orig_rgb.size[0]
    blur = ImageFilter.GaussianBlur(radius=scale)
    base = np.asarray(orig_rgb.resize(esr_rgb.size, Image.LANCZOS).filter(blur), dtype=np.float32)
    esr = np.asarray(esr_rgb, dtype=np.float32)
    low = np.asarray(esr_rgb.filter(blur), dtype=np.float32)
    out = base + gain * (esr - low)
    # Back-projection: make box_down(out) == orig, so the mip levels the game samples at normal RTS
    # zoom (~1 screen px per original texel) keep the original's per-texel contrast. Without this the
    # HD textures look *softer* than the originals in game, because ESRGAN's fine detail averages out.
    o = np.asarray(orig_rgb, dtype=np.float32)
    for _ in range(BACKPROJECT_ITERS):
        down = Image.fromarray(np.clip(out + 0.5, 0, 255).astype(np.uint8)).resize(orig_rgb.size, Image.BOX)
        d = o - np.asarray(down, dtype=np.float32)
        out = out + np.stack([np.asarray(Image.fromarray(np.ascontiguousarray(d[..., c])).resize(esr_rgb.size, Image.BICUBIC))
                              for c in range(3)], -1)
    return Image.fromarray(np.clip(out + 0.5, 0, 255).astype(np.uint8))


BACKPROJECT_ITERS = 3


def wrap_pad(img, pad):
    """Tile-wrap padding so tiling textures (terrain sheets, roads) stay seamless after upscaling."""
    import numpy as np
    from PIL import Image
    a = np.asarray(img)
    widths = ((pad, pad), (pad, pad)) + (((0, 0),) if a.ndim == 3 else ())
    return Image.fromarray(np.pad(a, widths, mode="wrap"))


def bleed_rgb(img, iters=16):
    """Edge-pad colour into transparent texels (alpha < 8) of an RGBA image, keeping alpha.
    The RGB under transparent texels is often black or a key colour; Real-ESRGAN, Lanczos and the
    mip filter would smear it across the (re-thresholded) alpha edge as dark halos on foliage,
    fences and decals. Each pass fills unknown texels with the mean of their known 8-neighbours."""
    import numpy as np
    from PIL import Image
    if img.mode != "RGBA":
        return img
    a = np.asarray(img, dtype=np.float32)
    rgb, known = a[..., :3].copy(), a[..., 3] >= 8
    if known.all() or not known.any():
        return img
    for _ in range(iters):
        if known.all():
            break
        acc = np.zeros_like(rgb)
        cnt = np.zeros(known.shape, np.float32)
        k = known.astype(np.float32)
        for dy in (-1, 0, 1):
            for dx in (-1, 0, 1):
                if dy or dx:
                    acc += np.roll(rgb * k[..., None], (dy, dx), (0, 1))
                    cnt += np.roll(k, (dy, dx), (0, 1))
        new = (~known) & (cnt > 0)
        rgb[new] = acc[new] / cnt[new][:, None]
        known = known | new
    rgb[~known] = rgb[known].mean(axis=0)
    out = np.concatenate([rgb, a[..., 3:]], -1)
    return Image.fromarray(np.clip(out + 0.5, 0, 255).astype(np.uint8))


WRAP_CATEGORIES = ("terrain", "road")
WRAP_PAD = 8  # source pixels


def cmd_upscale(args):
    import numpy as np
    from PIL import Image
    rows = [r for r in load_selection(args)
            if args.force or (not os.path.isfile(up_path(r)) and not os.path.isfile(enc_path(r)))]
    log(f"[upscale] {len(rows)} textures pending")
    tmp = os.path.join(WORK, "tmp_esrgan")
    tlog = open(os.path.join(WORK, "upscale_timing.log"), "a")
    by_model = {}
    for r in rows:
        by_model.setdefault(r["model"], []).append(r)
    for model, items in by_model.items():
        for i in range(0, len(items), args.chunk):
            chunk = items[i:i + args.chunk]
            shutil.rmtree(tmp, ignore_errors=True)
            os.makedirs(os.path.join(tmp, "in"))
            os.makedirs(os.path.join(tmp, "out"))
            meta = {}
            for j, r in enumerate(chunk):
                img = open_texture(os.path.join(WORK, r["src"]))
                if r["alpha"] in ("binary", "smooth"):
                    img = bleed_rgb(img)
                if r["category"] in WRAP_CATEGORIES:
                    img = wrap_pad(img, WRAP_PAD)
                ident = f"{j:05d}"
                img.convert("RGB").save(os.path.join(tmp, "in", ident + ".png"))
                meta[ident] = (r, img)
            t0 = time.time()
            cmd = [ESRGAN, "-i", os.path.join(tmp, "in"), "-o", os.path.join(tmp, "out"), "-n", model, "-s", "4",
                   "-m", os.path.join(os.path.dirname(ESRGAN), "models"), "-f", "png"]
            if args.tile:
                cmd += ["-t", str(args.tile)]
            res = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
            dt = time.time() - t0
            if res.returncode != 0:
                log(res.stdout.decode(errors="replace")[-2000:])
                raise SystemExit(f"[upscale] Real-ESRGAN failed (rc={res.returncode})")
            src_px = 0
            for ident, (r, orig) in meta.items():
                outp = os.path.join(tmp, "out", ident + ".png")
                if not os.path.isfile(outp):
                    log(f"[upscale] no output for {r['relpath']}")
                    continue
                ow, oh = int(r["out_w"]), int(r["out_h"])
                rgb = Image.open(outp).convert("RGB")
                rgb = blend_detail(orig.convert("RGB"), rgb, args.blend, args.detail)
                alpha = orig.getchannel("A") if orig.mode == "RGBA" else None
                if r["category"] in WRAP_CATEGORIES:
                    k = rgb.size[0] // orig.size[0]
                    rgb = rgb.crop((WRAP_PAD * k, WRAP_PAD * k, rgb.size[0] - WRAP_PAD * k, rgb.size[1] - WRAP_PAD * k))
                    if alpha is not None:
                        alpha = alpha.crop((WRAP_PAD, WRAP_PAD, alpha.size[0] - WRAP_PAD, alpha.size[1] - WRAP_PAD))
                if rgb.size != (ow, oh):
                    rgb = rgb.resize((ow, oh), Image.LANCZOS)
                if alpha is not None and r["alpha"] in ("binary", "smooth"):
                    a = alpha.resize((ow, oh), Image.LANCZOS)
                    if r["alpha"] == "binary":
                        a = a.point(lambda v: 255 if v >= 128 else 0)
                    rgb.putalpha(a)
                dst = up_path(r)
                os.makedirs(os.path.dirname(dst), exist_ok=True)
                rgb.save(dst + ".tmp.png")
                os.replace(dst + ".tmp.png", dst)
                src_px += int(r["width"]) * int(r["height"])
            line = f"{time.strftime('%H:%M:%S')} model={model} n={len(chunk)} src_Mpx={src_px/1e6:.2f} esrgan_s={dt:.1f} s_per_Mpx={dt/max(src_px/1e6,1e-6):.1f}"
            log("[upscale] " + line)
            tlog.write(line + "\n")
            tlog.flush()
    tlog.close()
    shutil.rmtree(tmp, ignore_errors=True)


# ----------------------------------------------------------------------------- encode
def dds_header_ok(path, w, h, fourcc):
    with open(path, "rb") as f:
        d = f.read(128)
    info = parse_dds(d)
    if not info:
        return False, "bad magic"
    size = struct.unpack("<I", d[4:8])[0]
    full = int(math.log2(max(w, h))) + 1
    ok = size == 124 and info[0] == w and info[1] == h and info[2] == fourcc and info[3] == full
    return ok, f"hdr={size} {info[0]}x{info[1]} {info[2]} mips={info[3]} (want {full})"


def encode_one(r, force=False, prune=False):
    """Encode one upscaled PNG. Returns 'ok', 'skip' or an error string."""
    from PIL import Image
    src, dst = up_path(r), enc_path(r)
    if os.path.isfile(dst) and not force:
        return "skip"
    if not os.path.isfile(src):
        return "skip"
    os.makedirs(os.path.dirname(dst), exist_ok=True)
    if r["category"] == "terrain":
        img = Image.open(src)
        img = img.convert("RGBA" if r["out_format"] == "TGA32" else "RGB")
        # keep the original's row order flag; uncompressed (WorldHeightMap reads raw or RLE TGA)
        with open(os.path.join(WORK, r["src"]), "rb") as f:
            desc = f.read(18)[17]
        orient = 1 if desc & 0x20 else -1
        img.save(dst + ".tmp.tga", format="TGA", compression=None, orientation=orient)
        os.replace(dst + ".tmp.tga", dst)
    else:
        w, h = int(r["out_w"]), int(r["out_h"])
        fourcc = r["out_format"]
        mips = int(math.log2(max(w, h)))  # ImageMagick counts the levels below the top one
        cmd = ["magick", src]
        if fourcc == "DXT1":
            cmd += ["-alpha", "off"]
        cmd += ["-define", f"dds:compression={fourcc.lower()}", "-define", f"dds:mipmaps={mips}",
                "-define", "dds:cluster-fit=true", f"DDS:{dst}.tmp"]
        res = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        if res.returncode != 0:
            return "magick failed: " + res.stdout.decode(errors="replace")[-300:]
        ok, msg = dds_header_ok(dst + ".tmp", w, h, fourcc)
        if not ok:
            os.remove(dst + ".tmp")
            return "header check failed: " + msg
        os.replace(dst + ".tmp", dst)
    if prune:
        os.remove(src)
    return "ok"


def cmd_encode(args):
    from concurrent.futures import ThreadPoolExecutor
    rows = load_selection(args)
    t0 = time.time()
    stats = {"ok": 0, "skip": 0, "fail": 0}
    with ThreadPoolExecutor(max_workers=args.jobs) as ex:
        for r, res in zip(rows, ex.map(lambda r: encode_one(r, args.force, args.prune), rows)):
            if res in ("ok", "skip"):
                stats[res] += 1
            else:
                stats["fail"] += 1
                log(f"[encode] {r['out_relpath']}: {res}")
    log(f"[encode] encoded {stats['ok']}, already done/no input {stats['skip']}, failed {stats['fail']} in {time.time()-t0:.0f}s")


# ----------------------------------------------------------------------------- normal map sidecars
# GeneralsX @feature dhaap 29/11/2026 Phase 5: "<base>_nrm.dds" sidecars for model textures, used by the
# ModernNormalMaps MeshLit path (dx8renderer.cpp MeshLit_Find_Sidecar, MeshLitPS NORMAL_MAPS) instead of the
# in-shader procedural bump. Format (must match MeshLitPS): tangent-space, RGB = xyz * 0.5 + 0.5,
# R = +u (image right), G = +v (image DOWN, D3D/DirectX convention), B = out of the surface; DXT1, full mips,
# same resolution as the original albedo. Height = albedo luminance (two blur scales: fine panel lines/rivets +
# broad plates), wrapped Sobel gradients (textures tile).
NORMAL_SUFFIX = "_nrm"
NORMAL_GROUP = "normals"
NORMAL_PREFIX_RE = re.compile(r"^(cb|pm|cv|ct|pe|px)", re.I)   # civilian buildings, props, civilian vehicles


def _blur(h, sigma):
    import numpy as np
    if sigma <= 0:
        return h
    r = max(1, int(math.ceil(sigma * 3)))
    x = np.arange(-r, r + 1, dtype=np.float32)
    k = np.exp(-(x * x) / (2 * sigma * sigma)); k /= k.sum()
    out = np.zeros_like(h)
    for i, w in enumerate(k):
        out += w * np.roll(h, i - r, axis=1)
    h, out = out, np.zeros_like(h)
    for i, w in enumerate(k):
        out += w * np.roll(h, i - r, axis=0)
    return out


def _sobel(h):
    import numpy as np
    def sh(dy, dx):
        return np.roll(np.roll(h, -dy, axis=0), -dx, axis=1)  # value at (y+dy, x+dx), wrapped
    gx = (sh(-1, 1) + 2 * sh(0, 1) + sh(1, 1)) - (sh(-1, -1) + 2 * sh(0, -1) + sh(1, -1))
    gy = (sh(1, -1) + 2 * sh(1, 0) + sh(1, 1)) - (sh(-1, -1) + 2 * sh(-1, 0) + sh(-1, 1))
    return gx / 8.0, gy / 8.0   # = dh/dx, dh/dy per texel for a linear ramp


def normal_from_albedo(img, strength):
    import numpy as np
    from PIL import Image
    a = np.asarray(img.convert("RGB"), dtype=np.float32) / 255.0
    lum = a[..., 0] * 0.299 + a[..., 1] * 0.587 + a[..., 2] * 0.114
    fine = _blur(lum, 0.6)
    broad = _blur(lum, 2.0)
    gxf, gyf = _sobel(fine)
    gxb, gyb = _sobel(broad)
    gx = gxf + 1.5 * gxb
    gy = gyf + 1.5 * gyb
    nx, ny, nz = -gx * strength, -gy * strength, np.ones_like(gx)
    inv = 1.0 / np.sqrt(nx * nx + ny * ny + nz * nz)
    n = np.stack([nx * inv, ny * inv, nz * inv], axis=-1)
    rgb = np.clip(np.round((n * 0.5 + 0.5) * 255.0), 0, 255).astype(np.uint8)
    return Image.fromarray(rgb, "RGB")


# GeneralsX @feature dhaap 30/11/2026 v2 height model for all faction/unit/building/prop textures: the v1 Sobel of
# raw luminance mostly embossed colour boundaries (paint, decals, dark/light areas) and gave very different relief per
# texture. v2 builds the height from several cues, each normalised per texture:
#   - band-pass detail (difference of Gaussians, fine + medium + broad) instead of raw luminance, so large flat colour
#     areas do not tilt and big dark/light regions do not become slopes;
#   - flat-area suppression: fine detail is weighted by the local contrast (DXT block noise and flat paint stay flat);
#   - panel lines: thin dark lines (black top-hat) become grooves, thin bright lines (painted bevel highlights) ridges;
#   - rounded plates: distance to the nearest panel line / strong edge (saturating) so the plates between seams bulge
#     softly (the "shapely" look), faded out on busy textures where edges are everywhere (wood, rubble, foliage);
#   - alpha-tested / transparent texels are filled from their surroundings before filtering (no rim at the hole edge)
#     and written as a flat normal;
#   - night variants (<name>_..n) reuse the day texture as height source (lit windows are not bumps);
#   - slope strength is normalised per texture (90th percentile tilt -> target), soft-limited.
# Sidecars are capped at 1024 px (resolution may differ from the albedo: the shader samples by uv).
NORMAL_EXCLUDE_RE = re.compile(
    r"^(ts|cine_|muzzflsh|lightbeam|spotlight|searchlight|shadow[dis]?$|xb_glow|flame|zz|locater|defeated|frame|"
    r"arcbackground|skirmish|sc(attckhnt|movehint|veter)|tmp_|dm_ring|foam|snow$|snowtmplt|lakedusk|leaflets|wire|"
    r"untitled|test|txtest|reviseduvtezt|binggordon|officerclubflag|nuclearsymbol|parachute|fake_supply)|spec$", re.I)
NORMAL_CODE_MODEL_RE = re.compile(r"^(cb|cv|pm|pa|pe|pt(?!s)|uv|av|nv|ub|ab|nb|zb|ut|at|nt)", re.I)
NORMAL_MAX_DIM = 1024
NORMAL_VERSION = "v2"


def _smoothstep(e0, e1, x):
    import numpy as np
    t = np.clip((x - e0) / (e1 - e0), 0.0, 1.0)
    return t * t * (3.0 - 2.0 * t)


def _fill_holes(v, m):
    """Replace texels with low coverage m by a normalised-convolution average of the covered ones (multi-scale)."""
    import numpy as np
    from scipy import ndimage as ndi
    est = np.zeros_like(v)
    have = np.zeros(v.shape, bool)
    for sig in (2.0, 6.0, 18.0, 54.0):
        num = ndi.gaussian_filter(v * m, sig, mode="wrap")
        den = ndi.gaussian_filter(m, sig, mode="wrap")
        ok = (~have) & (den > 0.02)
        est[ok] = num[ok] / den[ok]
        have |= ok
    if not have.all():
        est[~have] = float((v * m).sum() / max(float(m.sum()), 1e-4))
    return m * v + (1.0 - m) * est


def _norm_band(b, mask, pct, floor):
    import numpy as np
    sel = np.abs(b[mask]) if mask.any() else np.abs(b).ravel()
    scale = max(float(np.percentile(sel, pct)) if sel.size else 0.0, floor)
    return b / scale


def height_from_albedo_v2(rgb, alpha):
    """rgb HxWx3, alpha HxW (both float 0..1). Returns (height, coverage)."""
    import numpy as np
    from scipy import ndimage as ndi
    H, W = alpha.shape
    ss = math.sqrt(max(H, W) / 256.0)                       # feature scale grows with resolution (sqrt)
    cov = _smoothstep(0.25, 0.6, alpha).astype(np.float32)   # 1 = visible texel
    if cov.mean() < 0.1:
        # alpha (nearly) all zero: the material does not use it (opaque DXT5 with an empty alpha channel)
        cov = np.ones_like(cov)
    inside = cov > 0.5
    L = (rgb[..., 0] * 0.299 + rgb[..., 1] * 0.587 + rgb[..., 2] * 0.114).astype(np.float32)
    if not inside.all():
        L = _fill_holes(L, cov)
    G = lambda x, s: ndi.gaussian_filter(x, s * ss, mode="wrap")
    L0 = G(L, 0.5)

    # band-pass detail, each normalised per texture (floors keep genuinely flat textures flat)
    fine = _norm_band(L0 - G(L, 2.0), inside, 95, 0.02)
    med = _norm_band(G(L, 1.5) - G(L, 6.0), inside, 95, 0.025)
    broad = _norm_band(G(L, 4.0) - G(L, 16.0), inside, 95, 0.03)
    # flat colour suppression: local contrast of the luminance
    mean3 = G(L, 3.0)
    sd = np.sqrt(np.maximum(G(L * L, 3.0) - mean3 * mean3, 0.0))
    wflat = _smoothstep(0.006, 0.03, sd)
    fine *= wflat
    med *= 0.4 + 0.6 * wflat
    soft = lambda x: np.tanh(x / 2.0) * 2.0

    # panel lines (thin dark lines = grooves) and painted highlights (thin bright lines = ridges)
    size = 3 if ss <= 1.0 else 5
    dark = ndi.grey_closing(L0, size=(size, size), mode="wrap") - L0
    bright = L0 - ndi.grey_opening(L0, size=(size, size), mode="wrap")
    dark_n = np.clip(_norm_band(dark, inside, 98, 0.05), 0, 1.5)
    bright_n = np.clip(_norm_band(bright, inside, 98, 0.05), 0, 1.5)
    lines = ndi.gaussian_filter(-dark_n + 0.5 * bright_n, 0.6, mode="wrap")

    # rounded plates between seams / strong edges
    gm = np.hypot(ndi.sobel(G(L, 1.0), 1, mode="wrap"), ndi.sobel(G(L, 1.0), 0, mode="wrap")) / 8.0
    gm_n = gm / max(float(np.percentile(gm[inside], 97)) if inside.any() else 0.0, 0.02)
    edges = ((dark_n > 0.45) | (gm_n > 0.6) | (cov < 0.5))
    density = float(edges[inside].mean()) if inside.any() else 1.0
    wbev = float(np.clip(1.0 - (density - 0.10) / 0.18, 0.0, 1.0))
    bevel = np.zeros_like(L)
    if wbev > 0.0 and (~edges).any():
        pad = int(24 * ss)
        e = np.pad(~edges, pad, mode="wrap")
        d = ndi.distance_transform_edt(e)[pad:-pad, pad:-pad].astype(np.float32)
        r = 3.0 * ss
        bevel = 1.0 - np.exp(-d / r)
        bevel = G(bevel, 0.7)
        bevel = (bevel - float(bevel[inside].mean() if inside.any() else 0.0)) * wbev

    h = 0.30 * soft(fine) + 0.55 * soft(med) + 0.45 * soft(broad) + 0.55 * lines + 0.9 * bevel
    if not inside.all():
        h = _fill_holes(h, cov)
    return h.astype(np.float32), cov


def normal_from_height(h, cov, target=0.5, gmax=1.4):
    """Tangent-space normal (R=+u, G=+v image down, B=out) from a height field; per-texture strength normalisation."""
    import numpy as np
    from scipy import ndimage as ndi
    gx = ndi.sobel(h, 1, mode="wrap") / 8.0      # dh/dx (image right = +u)
    gy = ndi.sobel(h, 0, mode="wrap") / 8.0      # dh/dy (image down = +v)
    g = np.hypot(gx, gy)
    inside = cov > 0.5
    p = float(np.percentile(g[inside], 90)) if inside.any() else 0.0
    s = target / max(p, 0.04)                    # floor: nearly featureless textures stay subtle
    gs = g * s
    lim = gmax * np.tanh(gs / gmax) / np.maximum(gs, 1e-6)   # soft-limit the tilt (~54 deg max)
    nx, ny = -gx * s * lim, -gy * s * lim
    # flat in holes, eased in over the alpha edge
    k = _smoothstep(0.2, 0.8, cov)
    nx, ny = nx * k, ny * k
    nz = np.ones_like(nx)
    inv = 1.0 / np.sqrt(nx * nx + ny * ny + nz * nz)
    return np.stack([nx * inv, ny * inv, nz * inv], axis=-1)


def _night_day_source(r, by_base):
    """For a night variant (<name>_<flags with n>) return the day texture row of the same size, else None."""
    base = os.path.basename(r["key"])
    m = re.match(r"^(.*)_([a-z]+)$", base)
    if not m or "n" not in m.group(2):
        return None
    flags = m.group(2).replace("n", "", 1)
    day = by_base.get(m.group(1) + ("_" + flags if flags else ""))
    if day is None or (day["width"], day["height"]) != (r["width"], r["height"]):
        return None
    return day


def normal_path(r):
    rel = os.path.splitext(r["relpath"])[0] + NORMAL_SUFFIX + ".dds"
    return os.path.join(WORK, "enc", NORMAL_GROUP, rel)


def _load_rgba(path):
    import numpy as np
    img = open_texture(path)
    a = np.asarray(img.convert("RGBA"), dtype=np.float32) / 255.0
    return a[..., :3], a[..., 3]


def normal_map_v2(r, day):
    """Returns an HxWx3 uint8 normal map for row r (day: optional day-variant row used as the height source)."""
    import numpy as np
    from PIL import Image
    rgb, alpha = _load_rgba(os.path.join(WORK, r["src"]))
    if day is not None:
        drgb, _ = _load_rgba(os.path.join(WORK, day["src"]))
        lum = lambda x: float((x[..., 0] * 0.299 + x[..., 1] * 0.587 + x[..., 2] * 0.114).mean())
        if lum(rgb) < 0.85 * lum(drgb):          # really darker: night variant, use the day albedo
            rgb = drgb
    H, W = alpha.shape
    if max(H, W) > NORMAL_MAX_DIM:
        f = NORMAL_MAX_DIM / max(H, W)
        nw, nh = max(4, int(W * f)), max(4, int(H * f))
        rgb = np.asarray(Image.fromarray((rgb * 255 + 0.5).astype(np.uint8)).resize((nw, nh), Image.LANCZOS),
                         dtype=np.float32) / 255.0
        alpha = np.asarray(Image.fromarray((alpha * 255 + 0.5).astype(np.uint8)).resize((nw, nh), Image.LANCZOS),
                           dtype=np.float32) / 255.0
    h, cov = height_from_albedo_v2(rgb, alpha)
    n = normal_from_height(h, cov)
    return np.clip(np.round((n * 0.5 + 0.5) * 255.0), 0, 255).astype(np.uint8)


def normal_one(r, strength, force=False, algo=NORMAL_VERSION, day=None):
    import numpy as np
    from PIL import Image
    dst = normal_path(r)
    if os.path.isfile(dst) and not force:
        return "skip"
    w, h = int(r["width"]), int(r["height"])
    if w < 8 or h < 8 or (w & (w - 1)) or (h & (h - 1)):
        return "skip"
    os.makedirs(os.path.dirname(dst), exist_ok=True)
    png = dst + ".tmp.png"
    try:
        if algo == "v1":
            img = normal_from_albedo(open_texture(os.path.join(WORK, r["src"])), strength)
        else:
            img = Image.fromarray(normal_map_v2(r, day), "RGB")
    except Exception as e:  # noqa: BLE001 - report and continue with the other textures
        return f"generate failed: {e!r}"
    w, h = img.size
    img.save(png)
    mips = int(math.log2(max(w, h)))
    cmd = ["magick", png, "-alpha", "off", "-define", "dds:compression=dxt1", "-define", f"dds:mipmaps={mips}",
           "-define", "dds:cluster-fit=true", f"DDS:{dst}.tmp"]
    res = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    os.remove(png)
    if res.returncode != 0:
        return "magick failed: " + res.stdout.decode(errors="replace")[-300:]
    ok, msg = dds_header_ok(dst + ".tmp", w, h, "DXT1")
    if not ok:
        os.remove(dst + ".tmp")
        return "header check failed: " + msg
    os.replace(dst + ".tmp", dst)
    return "ok"


def _normal_job(job):
    r, strength, force, algo, day = job
    try:
        return normal_one(r, strength, force, algo, day)
    except Exception as e:  # noqa: BLE001
        return f"failed: {e!r}"


def normal_selection(args):
    rows = read_csv(os.path.join(WORK, "classify.csv"))
    by_base = {os.path.basename(r["key"]): r for r in rows if r["category"] in ("model", "code")}
    sel = []
    for r in rows:
        base = os.path.basename(r["key"])
        if base.endswith(NORMAL_SUFFIX) or NORMAL_EXCLUDE_RE.search(base):
            continue
        if r["category"] == "model" or (r["category"] == "code" and NORMAL_CODE_MODEL_RE.match(base)):
            sel.append(r)
    if args.list:
        wanted = set()
        for line in open(args.list):
            line = line.strip().lower()
            if line and not line.startswith("#"):
                wanted.add(os.path.splitext(os.path.basename(line))[0])
        sel = [r for r in sel if os.path.basename(r["key"]) in wanted]
    if args.civilian_only:
        sel = [r for r in sel if NORMAL_PREFIX_RE.match(os.path.basename(r["key"]))]
    if args.limit:
        sel = sel[: args.limit]
    return sel, by_base


def cmd_normals(args):
    from concurrent.futures import ProcessPoolExecutor
    rows, by_base = normal_selection(args)
    log(f"[normals] {len(rows)} model textures selected (algo {args.algo})")
    t0 = time.time()
    stats = {"ok": 0, "skip": 0, "fail": 0}
    jobs = [(r, args.strength, args.force, args.algo, _night_day_source(r, by_base)) for r in rows]
    with ProcessPoolExecutor(max_workers=args.jobs) as ex:
        for i, ((r, *_), res) in enumerate(zip(jobs, ex.map(_normal_job, jobs, chunksize=8))):
            if res in ("ok", "skip"):
                stats[res] += 1
            else:
                stats["fail"] += 1
                log(f"[normals] {r['relpath']}: {res}")
            if (i + 1) % 500 == 0:
                log(f"[normals] {i+1}/{len(jobs)} in {time.time()-t0:.0f}s")
    size = sum(os.path.getsize(normal_path(r)) for r in rows if os.path.isfile(normal_path(r)))
    log(f"[normals] written {stats['ok']}, existing/skipped {stats['skip']}, failed {stats['fail']} "
        f"in {time.time()-t0:.0f}s, {size/1e6:.0f} MB")


# ----------------------------------------------------------------------------- roughness / metal / AO sidecars
# GeneralsX @feature dhaap 08/12/2026 ModernPBRMaps: "<base>_rma.dds" sidecars for the same model textures as the normal
# maps, read by the ModernMaterials MeshLit path (dx8renderer.cpp MeshLit_Find_Sidecar(.., rma), MeshLitMatCommon.hlsli
# c54/s2) instead of its per-pixel albedo guess. R = roughness, G = metalness, B = ambient / specular occlusion (cavity),
# all linear 0..1; DXT1, full mips, capped at RMA_MAX_DIM (the shader samples by uv). Derived per texel from the albedo:
#   - local statistics with a wider support than the shader has (multi-texel noise / grain, smoothed class masks), so the
#     estimate is stable instead of flipping per texel; hue (cool vs warm greys), saturation, value;
#   - texture-name class (art naming convention, same as MeshLit_Is_Static_Texture / MeshLit_Is_Unit_Texture): vehicle
#     greys are mostly metal, building greys mostly concrete / plaster (cool, smooth greys still read as metal roofs,
#     pipes, tanks), infantry mostly cloth;
#   - classes: bare metal (smooth mid greys, cool-biased; worn = rougher), paint (saturated, units ~0.5 roughness, a
#     little rougher on buildings), rubber / tracks (dark neutral on units), glass (dark smooth cool texels on
#     buildings), everything else matte (earthy hues, grain, noise: 0.8-0.95);
#   - cavity: thin dark grooves (black top-hat: panel lines, seams) and medium-scale darker-than-surroundings regions;
#     cavities are also a little rougher (dirt). Night variants use the day texture (lit windows are not material).
RMA_SUFFIX = "_rma"
RMA_GROUP = "rma"
RMA_MAX_DIM = 512


def rma_path(r):
    rel = os.path.splitext(r["relpath"])[0] + RMA_SUFFIX + ".dds"
    return os.path.join(WORK, "enc", RMA_GROUP, rel)


def rma_texture_class(base):
    """'vehicle', 'infantry', 'static' or 'other' from the art naming convention (see dx8renderer.cpp)."""
    b = base.lower()
    if b.startswith("zhca_"):
        b = b[5:]
    if len(b) < 2:
        return "other"
    if b[:2] in ("cb", "cm", "ca", "ab", "nb", "ub", "zb", "at", "nt", "ut", "ct", "zt", "pm", "pa"):
        return "static"
    if b[0] in "anuc" and b[1] == "v":
        return "vehicle"
    if b[0] in "anuc" and b[1] == "i":
        return "infantry"
    return "other"


# metal scale, paint roughness per class
RMA_CLASS = {"vehicle": (0.9, 0.50), "infantry": (0.35, 0.62), "static": (0.4, 0.62), "other": (0.6, 0.56)}


def rma_from_albedo(rgb, alpha, cls):
    """rgb HxWx3, alpha HxW (gamma-space 0..1). Returns HxWx3 float (roughness, metal, ao)."""
    import numpy as np
    from scipy import ndimage as ndi
    H, W = alpha.shape
    ss = math.sqrt(max(H, W) / 256.0)
    cov = _smoothstep(0.25, 0.6, alpha).astype(np.float32)
    if cov.mean() < 0.1:
        cov = np.ones_like(cov)
    inside = cov > 0.5
    rgb = rgb.astype(np.float32)
    if not inside.all():
        rgb = np.stack([_fill_holes(rgb[..., c], cov) for c in range(3)], axis=-1)
    G = lambda x, s: ndi.gaussian_filter(x, s * ss, mode="wrap")
    r, g, b = rgb[..., 0], rgb[..., 1], rgb[..., 2]
    L = r * 0.299 + g * 0.587 + b * 0.114
    mx = rgb.max(axis=-1)
    mn = rgb.min(axis=-1)
    sat = (mx - mn) / np.maximum(mx, 1e-3)
    # grain / noise: local standard deviation of the luminance (absolute, so genuinely flat textures stay smooth)
    m1 = G(L, 1.5)
    sd = np.sqrt(np.maximum(G(L * L, 1.5) - m1 * m1, 0.0))
    noise = _smoothstep(0.012, 0.07, sd)
    # smoothed colour statistics: class masks must not flip per texel
    Ls, sats = G(L, 1.0), G(sat, 1.0)
    cool = G(b - r, 1.5)
    rs, gs, bs = G(r, 1.0), G(g, 1.0), G(b, 1.0)
    earthy = (np.clip((rs - gs + 0.03) * 10.0, 0, 1) * np.clip(((gs - bs) - 0.2 * (rs - bs)) * 8.0, 0, 1) *
              (1.0 - _smoothstep(0.55, 0.8, sats)))
    metal_scale, paint_rough = RMA_CLASS[cls]
    static = cls == "static"

    # bare metal: smooth, desaturated mid greys; cool greys more, warm (concrete, sand dust) less
    metal = ((1.0 - _smoothstep(0.10, 0.28, sats)) * _smoothstep(0.14, 0.32, Ls) * (1.0 - _smoothstep(0.86, 0.98, Ls)) *
             (1.0 - 0.65 * noise) * np.clip(0.75 + cool * 6.0, 0.35, 1.25) * (1.0 - earthy))
    metal = np.clip(G(metal, 1.0) * metal_scale, 0.0, 1.0)
    # vehicles: tan / olive / sand camouflage is paint on steel, not matte earth
    earthy_paint = earthy * (0.3 if cls == "vehicle" else 1.0)
    paint = _smoothstep(0.14, 0.4, sats) * (1.0 - earthy_paint) * (1.0 - metal)
    rubber = ((1.0 - _smoothstep(0.07, 0.18, Ls)) * (1.0 - _smoothstep(0.15, 0.35, sats)) *
              (0.0 if static else 1.0))
    glass = ((1.0 - _smoothstep(0.06, 0.18, Ls)) * (1.0 - noise) * np.clip(0.5 + cool * 10.0, 0.0, 1.0) *
             (1.0 if static else 0.0))
    # lighter window panes on buildings: clearly blue, smooth, not bright
    glass = np.maximum(glass, _smoothstep(0.05, 0.14, cool) * (1.0 - noise) * (1.0 - _smoothstep(0.55, 0.75, Ls)) *
                       (0.7 if static else 0.0))

    # cavity: thin dark grooves + medium-scale darker-than-surroundings
    L0 = G(L, 0.5)
    size = 3 if ss <= 1.0 else 5
    groove = ndi.grey_closing(L0, size=(size, size), mode="wrap") - L0
    groove_n = np.clip(_norm_band(groove, inside, 98, 0.06), 0.0, 1.2)
    hollow = np.maximum(G(L, 5.0) - G(L, 1.2), 0.0)
    hollow_n = np.clip(_norm_band(hollow, inside, 97, 0.05), 0.0, 1.2)
    cavity = np.clip(0.6 * groove_n + 0.5 * hollow_n, 0.0, 1.0)
    ao = 1.0 - 0.45 * G(cavity, 0.6)

    r_matte = 0.82 + 0.12 * noise
    r_paint = paint_rough + 0.18 * noise
    r_metal = 0.30 + 0.28 * noise
    rough = metal * r_metal + (1.0 - metal) * (paint * r_paint + (1.0 - paint) * r_matte)
    rough = rough + (0.92 - rough) * rubber
    rough = rough + (0.14 - rough) * glass
    rough = rough + 0.10 * cavity
    rough = np.clip(G(rough, 0.7), 0.06, 0.97)
    metal = metal * (1.0 - rubber) * (1.0 - glass)
    out = np.stack([rough, metal, ao], axis=-1)
    # holes (alpha-tested away): neutral matte
    k = _smoothstep(0.2, 0.8, cov)[..., None]
    return out * k + np.array([0.85, 0.0, 1.0], np.float32) * (1.0 - k)


def rma_map(r, day):
    import numpy as np
    from PIL import Image
    rgb, alpha = _load_rgba(os.path.join(WORK, r["src"]))
    if day is not None:
        drgb, _ = _load_rgba(os.path.join(WORK, day["src"]))
        lum = lambda x: float((x[..., 0] * 0.299 + x[..., 1] * 0.587 + x[..., 2] * 0.114).mean())
        if lum(rgb) < 0.85 * lum(drgb):
            rgb = drgb
    H, W = alpha.shape
    if max(H, W) > RMA_MAX_DIM:
        f = RMA_MAX_DIM / max(H, W)
        nw, nh = max(4, int(W * f)), max(4, int(H * f))
        rgb = np.asarray(Image.fromarray((rgb * 255 + 0.5).astype(np.uint8)).resize((nw, nh), Image.LANCZOS),
                         dtype=np.float32) / 255.0
        alpha = np.asarray(Image.fromarray((alpha * 255 + 0.5).astype(np.uint8)).resize((nw, nh), Image.LANCZOS),
                           dtype=np.float32) / 255.0
    out = rma_from_albedo(rgb, alpha, rma_texture_class(os.path.basename(r["key"])))
    return np.clip(np.round(out * 255.0), 0, 255).astype(np.uint8)


def rma_one(r, force=False, day=None):
    from PIL import Image
    dst = rma_path(r)
    if os.path.isfile(dst) and not force:
        return "skip"
    w, h = int(r["width"]), int(r["height"])
    if w < 8 or h < 8 or (w & (w - 1)) or (h & (h - 1)):
        return "skip"
    os.makedirs(os.path.dirname(dst), exist_ok=True)
    png = dst + ".tmp.png"
    try:
        img = Image.fromarray(rma_map(r, day), "RGB")
    except Exception as e:  # noqa: BLE001
        return f"generate failed: {e!r}"
    w, h = img.size
    img.save(png)
    mips = int(math.log2(max(w, h)))
    cmd = ["magick", png, "-alpha", "off", "-define", "dds:compression=dxt1", "-define", f"dds:mipmaps={mips}",
           "-define", "dds:cluster-fit=true", f"DDS:{dst}.tmp"]
    res = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    os.remove(png)
    if res.returncode != 0:
        return "magick failed: " + res.stdout.decode(errors="replace")[-300:]
    ok, msg = dds_header_ok(dst + ".tmp", w, h, "DXT1")
    if not ok:
        os.remove(dst + ".tmp")
        return "header check failed: " + msg
    os.replace(dst + ".tmp", dst)
    return "ok"


def _rma_job(job):
    r, force, day = job
    try:
        return rma_one(r, force, day)
    except Exception as e:  # noqa: BLE001
        return f"failed: {e!r}"


def cmd_rma(args):
    from concurrent.futures import ProcessPoolExecutor
    args.civilian_only = False
    rows, by_base = normal_selection(args)
    log(f"[rma] {len(rows)} model textures selected")
    t0 = time.time()
    stats = {"ok": 0, "skip": 0, "fail": 0}
    jobs = [(r, args.force, _night_day_source(r, by_base)) for r in rows]
    with ProcessPoolExecutor(max_workers=args.jobs) as ex:
        for i, ((r, *_), res) in enumerate(zip(jobs, ex.map(_rma_job, jobs, chunksize=8))):
            if res in ("ok", "skip"):
                stats[res] += 1
            else:
                stats["fail"] += 1
                log(f"[rma] {r['relpath']}: {res}")
            if (i + 1) % 500 == 0:
                log(f"[rma] {i+1}/{len(jobs)} in {time.time()-t0:.0f}s")
    size = sum(os.path.getsize(rma_path(r)) for r in rows if os.path.isfile(rma_path(r)))
    log(f"[rma] written {stats['ok']}, existing/skipped {stats['skip']}, failed {stats['fail']} "
        f"in {time.time()-t0:.0f}s, {size/1e6:.0f} MB")


# ----------------------------------------------------------------------------- pack / install
def cmd_pack(args):
    sys.path.insert(0, os.path.join(REPO, "scripts", "tooling"))
    import build_big  # noqa: E402
    out = os.path.join(WORK, "out")
    os.makedirs(out, exist_ok=True)
    groups = sorted(d for d in os.listdir(os.path.join(WORK, "enc")) if os.path.isdir(os.path.join(WORK, "enc", d)))
    if args.groups:  # GeneralsX @feature dhaap 29/11/2026 pack only some groups (e.g. normals)
        groups = [g for g in groups if g in set(args.groups.split(","))]
    if args.single:
        # merge all groups into one archive via a symlink-free staging list
        stage = os.path.join(WORK, "stage_all")
        shutil.rmtree(stage, ignore_errors=True)
        for g in groups:
            for root, _, files in os.walk(os.path.join(WORK, "enc", g)):
                for fn in files:
                    s = os.path.join(root, fn)
                    d = os.path.join(stage, os.path.relpath(s, os.path.join(WORK, "enc", g)))
                    os.makedirs(os.path.dirname(d), exist_ok=True)
                    os.link(s, d)
        build_big.pack_big(stage, os.path.join(out, "generalsx_hd_textures.big"))
        shutil.rmtree(stage, ignore_errors=True)
        return
    for g in groups:
        target = os.path.join(out, f"generalsx_hd_{g}.big")
        build_big.pack_big(os.path.join(WORK, "enc", g), target)
        log(f"[pack] {target} {os.path.getsize(target)/1e6:.1f} MB")


def cmd_run(args):
    """upscale + encode --prune in batches, so the large intermediate PNGs never pile up on disk."""
    rows = [r for r in load_selection(args) if not os.path.isfile(enc_path(r))]
    log(f"[run] {len(rows)} textures left to process (batch {args.batch})")
    t0 = time.time()
    keys = [r["key"] for r in rows]
    for i in range(0, len(keys), args.batch):
        batch = set(keys[i:i + args.batch])
        args.list_keys = batch
        cmd_upscale(args)
        cmd_encode(args)
        done = i + len(batch)
        el = time.time() - t0
        log(f"[run] {done}/{len(keys)} done, elapsed {el/60:.1f} min, ETA {el/done*(len(keys)-done)/60:.1f} min")


def cmd_install(args):
    files = sorted(glob.glob(os.path.join(WORK, "out", "generalsx_hd_*.big")))
    if args.groups:
        wanted = {f"generalsx_hd_{g}.big" for g in args.groups.split(",")}
        files = [f for f in files if os.path.basename(f) in wanted]
    if not files:
        raise SystemExit("[install] nothing packed")
    for f in files:
        dst = os.path.join(args.runtime_dir, os.path.basename(f))
        if os.path.exists(dst):
            os.remove(dst)
        # APFS clone (copy-on-write, no extra disk space); falls back to a real copy.
        if subprocess.run(["cp", "-c", f, dst], stderr=subprocess.DEVNULL).returncode != 0:
            shutil.copy2(f, dst)
        log(f"[install] {dst}")


def cmd_uninstall(args):
    for f in glob.glob(os.path.join(args.runtime_dir, "generalsx_hd_*.big")):
        os.remove(f)
        log(f"[uninstall] removed {f}")


def cmd_status(args):
    rows = read_csv(os.path.join(WORK, "classify.csv"))
    _print_summary(rows)
    sel = [r for r in rows if r["action"] == "process"]
    up = sum(os.path.isfile(up_path(r)) for r in sel)
    enc = [r for r in sel if os.path.isfile(enc_path(r))]
    size = sum(os.path.getsize(enc_path(r)) for r in enc)
    log(f"[status] process={len(sel)} upscaled(png pending encode)={up} encoded={len(enc)} ({size/1e9:.2f} GB)")


# ----------------------------------------------------------------------------- map usage
def refpack_decode(data):
    """EA RefPack (0x10FB) decompressor."""
    pos = 2
    flags = data[0]
    if flags & 0x80:
        size = int.from_bytes(data[pos:pos + 4], "big"); pos += 4
    else:
        size = int.from_bytes(data[pos:pos + 3], "big"); pos += 3
    if flags & 0x01:
        pos += 4 if flags & 0x80 else 3
    out = bytearray()
    while pos < len(data):
        b0 = data[pos]
        if b0 < 0x80:
            b1 = data[pos + 1]; pos += 2
            lit = b0 & 3; n = ((b0 & 0x1C) >> 2) + 3; off = ((b0 & 0x60) << 3) + b1 + 1
        elif b0 < 0xC0:
            b1, b2 = data[pos + 1], data[pos + 2]; pos += 3
            lit = b1 >> 6; n = (b0 & 0x3F) + 4; off = ((b1 & 0x3F) << 8) + b2 + 1
        elif b0 < 0xE0:
            b1, b2, b3 = data[pos + 1], data[pos + 2], data[pos + 3]; pos += 4
            lit = b0 & 3; n = ((b0 & 0x0C) << 6) + b3 + 5; off = ((b0 & 0x10) << 12) + (b1 << 8) + b2 + 1
        elif b0 < 0xFC:
            lit = ((b0 & 0x1F) << 2) + 4; n = 0; off = 0; pos += 1
        else:
            lit = b0 & 3; n = 0; off = 0; pos += 1
        out += data[pos:pos + lit]; pos += lit
        for _ in range(n):
            out.append(out[-off])
        if b0 >= 0xFC:
            break
    return bytes(out[:size])


def ini_blocks(files, kind):
    """{name_lower: block_text} for top-level 'Object NAME' / 'Terrain NAME' blocks."""
    res = {}
    pat = re.compile(r"^" + kind + r"\s+(\S+)(.*?)^End\b", re.I | re.M | re.S)
    for p in files:
        txt = open(p, "rb").read().decode("latin1")
        for m in pat.finditer(txt):
            res[m.group(1).lower()] = m.group(2)
    return res


def cmd_mapuse(args):
    data = None
    for arch in MAP_ARCHIVES:
        path = os.path.join(args.game_dir, arch)
        if not os.path.isfile(path):
            continue
        for name, off, size in big_entries(path):
            if name.lower().endswith(".map") and args.map.lower() in name.lower():
                data = big_read(path, off, size)
                break
        if data:
            break
    if not data:
        raise SystemExit(f"map {args.map} not found")
    if data[:4] == b"EAR\0":
        data = refpack_decode(data[8:])
    strings = {s.decode("latin1").lower() for s in re.findall(rb"[A-Za-z0-9_\-\.]{4,}", data)}
    terrains = ini_blocks(ini_files("Terrain.ini"), "Terrain")
    objects = ini_blocks(ini_files("Object/**/*.ini") + ini_files("*.ini"), "(?:Object|ObjectReskin|Road|Bridge)")
    tex = set()
    t_used = [t for t in terrains if t in strings]
    for t in t_used:
        m = re.search(r"Texture\s*=\s*(\S+)", terrains[t], re.I)
        if m:
            tex.add(os.path.splitext(m.group(1).lower())[0])
    o_used = [o for o in objects if o in strings]
    models = set()
    for o in o_used:
        for m in re.finditer(r"^\s*(?:Model|ModelName|BridgeModelName\w*)\s*=\s*(\S+)", objects[o], re.I | re.M):
            if m.group(1).lower() != "none":
                models.add(m.group(1).lower())
        for m in re.finditer(r"^\s*(?:Texture\w*|TextureName)\s*=\s*([\w\-]+)\.(?:tga|dds)", objects[o], re.I | re.M):
            tex.add(m.group(1).lower())
    w3d = {}
    for arch in MODEL_ARCHIVES:
        path = os.path.join(args.game_dir, arch)
        if os.path.isfile(path):
            for name, off, size in big_entries(path):
                k = os.path.splitext(os.path.basename(name).lower())[0]
                if name.lower().endswith(".w3d") and k not in w3d:
                    w3d[k] = (path, off, size)
    todo, seen_models = list(models), set()
    while todo:
        mname = todo.pop()
        if mname in seen_models or mname not in w3d:
            continue
        seen_models.add(mname)
        blob = big_read(*w3d[mname])
        for s in re.findall(rb"([A-Za-z0-9_\-]+)\.(?:tga|dds)", blob, re.I):
            tex.add(s.decode("latin1").lower())
        # HLOD sub-objects live in other files named like "<container>.<mesh>" -> container
        for s in re.findall(rb"([A-Za-z0-9_\-]{3,})\.[A-Za-z0-9_\-]+\0", blob):
            todo.append(s.decode("latin1").lower())
    os.makedirs(os.path.join(WORK, "lists"), exist_ok=True)
    outp = os.path.join(WORK, "lists", re.sub(r"\W+", "_", args.map.lower()) + ".txt")
    with open(outp, "w") as f:
        f.write(f"# map={args.map} terrains={len(t_used)} objects={len(o_used)} models={len(seen_models)}\n")
        for t in sorted(tex):
            f.write(t + "\n")
    log(f"[mapuse] terrains={len(t_used)} objects={len(o_used)} models={len(seen_models)} textures={len(tex)} -> {outp}")


# ----------------------------------------------------------------------------- main
def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--game-dir", default=DEFAULT_GAME_DIR, help="dir with the original .big files (read-only)")
    ap.add_argument("--runtime-dir", default=DEFAULT_RUNTIME_DIR, help="dir the game runs from (install target)")
    ap.add_argument("--max-dim", type=int, default=2048, help="cap for the output max dimension (non-terrain)")
    sub = ap.add_subparsers(dest="cmd", required=True)
    sub.add_parser("inventory")
    sub.add_parser("classify")
    p = sub.add_parser("mapuse"); p.add_argument("--map", required=True)
    for name in ("upscale", "encode", "run"):
        p = sub.add_parser(name)
        p.add_argument("--category", help="comma list (default: all 'process' categories)")
        p.add_argument("--list", help="file with texture base names to restrict to (e.g. from mapuse)")
        p.add_argument("--limit", type=int, default=0)
        p.add_argument("--force", action="store_true", help="redo even if outputs exist")
        if name in ("upscale", "run"):
            p.add_argument("--chunk", type=int, default=32, help="textures per Real-ESRGAN invocation")
            p.add_argument("--tile", type=int, default=0, help="Real-ESRGAN tile size (0=auto)")
            p.add_argument("--blend", choices=("detail", "esrgan"), default="detail",
                           help="detail: original low freq + ESRGAN high freq + back-projection (default); esrgan: raw")
            p.add_argument("--detail", type=float, default=1.0, help="gain of the ESRGAN high-frequency layer")
        if name in ("encode", "run"):
            p.add_argument("--prune", action="store_true", default=(name == "run"),
                           help="delete the upscaled PNG after encoding (saves disk; always on for run)")
            p.add_argument("--jobs", type=int, default=max(1, (os.cpu_count() or 4) // 2))
        if name == "run":
            p.add_argument("--batch", type=int, default=256)
    p = sub.add_parser("normals")
    p.add_argument("--list", help="file with texture base names (e.g. lists/golden_oasis.txt from mapuse)")
    # GeneralsX @feature dhaap 30/11/2026 default = every model texture (all factions); v2 height model
    p.add_argument("--civilian-only", action="store_true", help="only civilian cb/pm/cv/ct/pe/px (the Phase 5 pilot)")
    p.add_argument("--algo", choices=("v1", "v2"), default=NORMAL_VERSION, help="v1 = pilot Sobel of luminance")
    p.add_argument("--strength", type=float, default=0.8, help="v1 only: slope gain of the luminance height field")
    p.add_argument("--limit", type=int, default=0)
    p.add_argument("--force", action="store_true")
    p.add_argument("--jobs", type=int, default=max(1, (os.cpu_count() or 4) - 2))
    # GeneralsX @feature dhaap 08/12/2026 ModernPBRMaps
    p = sub.add_parser("rma")
    p.add_argument("--list", help="file with texture base names (e.g. lists/golden_oasis.txt from mapuse)")
    p.add_argument("--limit", type=int, default=0)
    p.add_argument("--force", action="store_true")
    p.add_argument("--jobs", type=int, default=max(1, (os.cpu_count() or 4) - 2))
    p = sub.add_parser("pack"); p.add_argument("--single", action="store_true", help="one generalsx_hd_textures.big")
    p.add_argument("--groups", help="comma list of enc/ groups to pack (default: all)")
    p = sub.add_parser("install"); p.add_argument("--groups", help="comma list, e.g. textures,terrain (default: all)")
    sub.add_parser("uninstall")
    sub.add_parser("status")
    args = ap.parse_args()
    os.makedirs(WORK, exist_ok=True)
    globals()["cmd_" + args.cmd](args)


if __name__ == "__main__":
    main()
