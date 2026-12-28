#!/usr/bin/env python3
# GeneralsX @feature dhaap 27/12/2026 Round-trip test of the W3D reader / writer on the player's own game files.
"""test_roundtrip.py <dir with .w3d files> [name filter regex]

Reads every W3D below the folder, writes it back to memory and compares the bytes; also decodes the mesh, hierarchy
and HLOD chunks. Exit code 1 on any difference."""
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import w3d  # noqa: E402


def main():
    root = sys.argv[1]
    flt = re.compile(sys.argv[2], re.I) if len(sys.argv) > 2 else None
    bad = total = 0
    for dirpath, _, files in sorted(os.walk(root)):
        for fn in sorted(files):
            if not fn.lower().endswith(".w3d") or (flt and not flt.search(fn)):
                continue
            path = os.path.join(dirpath, fn)
            with open(path, "rb") as f:
                data = f.read()
            chunks = w3d.parse(data)
            same = w3d.serialize(chunks) == data
            meshes = 0
            for c in chunks:
                if c.id == w3d.MESH:
                    h = w3d.decode_mesh_header(c.find(w3d.MESH_HEADER3).data)
                    same = same and w3d.encode_mesh_header(h) == c.find(w3d.MESH_HEADER3).data
                    assert len(w3d.decode_vec3s(c.find(w3d.VERTICES).data)) == h["num_vertices"]
                    assert len(w3d.decode_triangles(c.find(w3d.TRIANGLES).data)) == h["num_tris"]
                    meshes += 1
                elif c.id == w3d.HIERARCHY:
                    w3d.decode_hierarchy(c)
                elif c.id == w3d.HLOD:
                    w3d.decode_hlod(c)
            total += 1
            bad += 0 if same else 1
            print("%-9s %-24s %7d bytes %2d meshes" % ("identical" if same else "DIFFERENT", fn, len(data), meshes))
    print("%d files, %d different" % (total, bad))
    sys.exit(1 if bad or not total else 0)


if __name__ == "__main__":
    main()
