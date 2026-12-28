#!/usr/bin/env python3
# GeneralsX @feature dhaap 27/12/2026 Measuring views of a W3D model: top / side / front with a world-unit grid.
"""ortho.py <model.w3d> <out.jpg> [--tex dir] [--hide A,B] [--scale px_per_unit]"""
import os
import sys

import numpy as np
from PIL import Image, ImageDraw

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import preview  # noqa: E402


def main():
    args = sys.argv[1:]
    tex, hide, scale, pos = [], (), 30.0, []
    i = 0
    while i < len(args):
        if args[i] == "--tex":
            tex.append(args[i + 1]); i += 2
        elif args[i] == "--hide":
            hide = tuple(x.upper() for x in args[i + 1].split(",")); i += 2
        elif args[i] == "--scale":
            scale = float(args[i + 1]); i += 2
        else:
            pos.append(args[i]); i += 1
    meshes = preview.load_model(pos[0])
    allv = np.concatenate([m["verts"] for m in meshes if "FX" not in m["name"].upper()])
    lo, hi = np.floor(allv.min(0)) - 1, np.ceil(allv.max(0)) + 1
    center = (lo + hi) / 2
    views = (("top", -90, 89.99, 0, 1), ("side", -90, 0, 0, 2), ("front", 0, 0, 1, 2))
    imgs = []
    for name, yaw, pitch, ax, ay in views:
        w, h = int((hi[ax] - lo[ax]) * scale), int((hi[ay] - lo[ay]) * scale)
        img = preview.render(meshes, (w, h), yaw, pitch, tex, scale=scale, center=center, hide=hide,
                             light=(0.3, -0.3, 0.9) if name == "top" else (0.4, -0.6, 0.6))
        d = ImageDraw.Draw(img)
        for axis, lo_v, hi_v, horiz in ((ax, lo[ax], hi[ax], True), (ay, lo[ay], hi[ay], False)):
            v = np.ceil(lo_v)
            while v <= hi_v:
                p = (v - lo_v) * scale if horiz else (hi_v - v) * scale
                col = (255, 255, 0) if int(v) % 5 == 0 else (70, 110, 70)
                if int(v) % 5 == 0 or scale >= 24:
                    if horiz:
                        d.line([(p, 0), (p, h)], fill=col)
                    else:
                        d.line([(0, p), (w, p)], fill=col)
                if int(v) % 5 == 0:
                    d.text((p + 2, 2) if horiz else (2, p + 2), "%s%d" % ("xyz"[axis], int(v)), fill=(255, 60, 60))
                v += 1
        imgs.append(img)
    sheet = Image.new("RGB", (max(i.width for i in imgs), sum(i.height for i in imgs) + 8), (0, 0, 0))
    y = 0
    for im in imgs:
        sheet.paste(im, (0, y))
        y += im.height + 4
    sheet.save(pos[1], quality=88)


if __name__ == "__main__":
    main()
