#!/usr/bin/env python3
# GeneralsX @feature dhaap 27/12/2026 Build the rebuilt unit models and pack generalsx_models.big.
"""Build every unit description in units/ into W3D files and pack them.

    build_models.py [--out <dir>] [--big <file>] [--only <unit>]

Default output: assets/generalsx-models/Art/W3D/*.w3d (committed) and build/generalsx_models.big.
The result depends only on the files in this folder: running it twice gives byte-identical files (the SHA-256 of
every output is printed).
"""
import hashlib
import importlib.util
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", "..", ".."))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(ROOT, "scripts", "tooling"))
import kit  # noqa: E402
import build_big  # noqa: E402


def load_unit(path):
    spec = importlib.util.spec_from_file_location("unit_" + os.path.basename(path)[:-3], path)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def main():
    args = sys.argv[1:]
    pack_dir = os.path.join(ROOT, "assets", "generalsx-models")
    big = os.path.join(ROOT, "build", "generalsx_models.big")
    only = None
    i = 0
    while i < len(args):
        if args[i] == "--out":
            pack_dir = os.path.abspath(args[i + 1]); i += 2
        elif args[i] == "--big":
            big = os.path.abspath(args[i + 1]); i += 2
        elif args[i] == "--only":
            only = args[i + 1].lower(); i += 2
        else:
            raise SystemExit("unknown argument " + args[i])
    out_dir = os.path.join(pack_dir, "Art", "W3D")
    os.makedirs(out_dir, exist_ok=True)
    units_dir = os.path.join(HERE, "units")
    for fn in sorted(os.listdir(units_dir)):
        if not fn.endswith(".py") or (only and fn[:-3].lower() != only):
            continue
        unit = load_unit(os.path.join(units_dir, fn))
        if getattr(unit, "BAKE", False):
            continue   # own atlas and baked textures: built on the player's machine by bake.py
        model = kit.Model(os.path.join(units_dir, unit.REF))
        unit.build(model)
        for out_name, container, texmap in unit.OUTPUTS:
            path = os.path.join(out_dir, out_name)
            model.export(path, container, texmap)
            with open(path, "rb") as f:
                digest = hashlib.sha256(f.read()).hexdigest()
            print("%-20s %6d tris  sha256 %s" % (out_name, model.tri_count(), digest))
    if not only:
        os.makedirs(os.path.dirname(big), exist_ok=True)
        build_big.pack_big(pack_dir, big)
        with open(big, "rb") as f:
            print("%-20s sha256 %s" % (os.path.basename(big), hashlib.sha256(f.read()).hexdigest()))


if __name__ == "__main__":
    main()
