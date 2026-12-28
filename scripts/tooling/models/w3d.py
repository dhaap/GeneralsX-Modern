#!/usr/bin/env python3
# GeneralsX @feature dhaap 27/12/2026 W3D chunk reader / writer for the model rebuild tooling.
"""Minimal Westwood 3D (W3D) reader and writer.

A W3D file is a tree of chunks: u32 id, u32 size (top bit set = the payload is a list of sub-chunks).
`parse` / `serialize` keep every byte, so reading a file and writing it back is lossless.
The helpers below decode / encode the leaf chunks the model exporter needs (mesh, hierarchy, HLOD, box).
"""
import struct

# chunk ids (w3d_file.h)
MESH = 0x00
VERTICES = 0x02
VERTEX_NORMALS = 0x03
MESH_USER_TEXT = 0x0C
VERTEX_INFLUENCES = 0x0E
MESH_HEADER3 = 0x1F
TRIANGLES = 0x20
VERTEX_SHADE_INDICES = 0x22
MATERIAL_INFO = 0x28
SHADERS = 0x29
VERTEX_MATERIALS = 0x2A
VERTEX_MATERIAL = 0x2B
VERTEX_MATERIAL_NAME = 0x2C
VERTEX_MATERIAL_INFO = 0x2D
VERTEX_MAPPER_ARGS0 = 0x2E
VERTEX_MAPPER_ARGS1 = 0x2F
TEXTURES = 0x30
TEXTURE = 0x31
TEXTURE_NAME = 0x32
TEXTURE_INFO = 0x33
MATERIAL_PASS = 0x38
VERTEX_MATERIAL_IDS = 0x39
SHADER_IDS = 0x3A
DCG = 0x3B
DIG = 0x3C
SCG = 0x3E
TEXTURE_STAGE = 0x48
TEXTURE_IDS = 0x49
STAGE_TEXCOORDS = 0x4A
PER_FACE_TEXCOORD_IDS = 0x4B
AABTREE = 0x90
AABTREE_HEADER = 0x91
AABTREE_POLYINDICES = 0x92
AABTREE_NODES = 0x93
HIERARCHY = 0x100
HIERARCHY_HEADER = 0x101
PIVOTS = 0x102
PIVOT_FIXUPS = 0x103
HLOD = 0x700
HLOD_HEADER = 0x701
HLOD_LOD_ARRAY = 0x702
HLOD_SUB_OBJECT_ARRAY_HEADER = 0x703
HLOD_SUB_OBJECT = 0x704
HLOD_AGGREGATE_ARRAY = 0x705
BOX = 0x740

NAMES = {v: k for k, v in list(globals().items()) if isinstance(v, int) and k.isupper()}

# mesh header attribute bits
GEOMETRY_TYPE_MASK = 0x00FF0000
GEOMETRY_TYPE_SKIN = 0x00020000
ATTR_HIDDEN = 0x00001000
ATTR_TWO_SIDED = 0x00002000
ATTR_CAST_SHADOW = 0x00008000


class Chunk:
    __slots__ = ("id", "data", "children")

    def __init__(self, cid, data=None, children=None):
        self.id = cid
        self.data = data          # bytes for a leaf
        self.children = children  # list of Chunk for a container

    def find(self, cid):
        for c in self.children or []:
            if c.id == cid:
                return c
        return None

    def find_all(self, cid):
        return [c for c in (self.children or []) if c.id == cid]


def parse(buf, start=0, end=None):
    """bytes -> list of Chunk."""
    end = len(buf) if end is None else end
    out = []
    pos = start
    while pos < end:
        cid, size = struct.unpack_from("<II", buf, pos)
        pos += 8
        length = size & 0x7FFFFFFF
        if size & 0x80000000:
            out.append(Chunk(cid, children=parse(buf, pos, pos + length)))
        else:
            out.append(Chunk(cid, data=bytes(buf[pos:pos + length])))
        pos += length
    return out


def serialize(chunks):
    parts = []
    for c in chunks:
        if c.children is not None:
            body = serialize(c.children)
            parts.append(struct.pack("<II", c.id, len(body) | 0x80000000))
        else:
            body = c.data
            parts.append(struct.pack("<II", c.id, len(body)))
        parts.append(body)
    return b"".join(parts)


def read_file(path):
    with open(path, "rb") as f:
        return parse(f.read())


def write_file(path, chunks):
    with open(path, "wb") as f:
        f.write(serialize(chunks))


def cstr(b):
    return b.split(b"\0", 1)[0].decode("latin1")


def fixed(s, n):
    b = s.encode("latin1")
    assert len(b) < n, s
    return b + b"\0" * (n - len(b))


# ---- decoding -------------------------------------------------------------------------------------------------------

MESH_HEADER3_FMT = "<II16s16sIIIIiIIII3f3f3ff"
MESH_HEADER3_KEYS = ("version", "attributes", "mesh_name", "container_name", "num_tris", "num_vertices",
                     "num_materials", "num_damage_stages", "sort_level", "prelit_version", "future_count",
                     "vertex_channels", "face_channels")


def decode_mesh_header(data):
    v = struct.unpack(MESH_HEADER3_FMT, data)
    h = dict(zip(MESH_HEADER3_KEYS, v[:13]))
    h["mesh_name"] = cstr(h["mesh_name"])
    h["container_name"] = cstr(h["container_name"])
    h["min"] = v[13:16]
    h["max"] = v[16:19]
    h["sph_center"] = v[19:22]
    h["sph_radius"] = v[22]
    return h


def encode_mesh_header(h):
    return struct.pack(MESH_HEADER3_FMT, h["version"], h["attributes"], fixed(h["mesh_name"], 16),
                       fixed(h["container_name"], 16), h["num_tris"], h["num_vertices"], h["num_materials"],
                       h["num_damage_stages"], h["sort_level"], h["prelit_version"], h["future_count"],
                       h["vertex_channels"], h["face_channels"], *h["min"], *h["max"], *h["sph_center"],
                       h["sph_radius"])


def decode_vec3s(data):
    n = len(data) // 12
    return [struct.unpack_from("<3f", data, i * 12) for i in range(n)]


def decode_vec2s(data):
    n = len(data) // 8
    return [struct.unpack_from("<2f", data, i * 8) for i in range(n)]


def decode_triangles(data):
    """-> list of (v0, v1, v2, attributes, normal(3), dist)."""
    n = len(data) // 32
    out = []
    for i in range(n):
        t = struct.unpack_from("<4I4f", data, i * 32)
        out.append((t[0], t[1], t[2], t[3], t[4:7], t[7]))
    return out


def decode_influences(data):
    n = len(data) // 8
    return [struct.unpack_from("<H", data, i * 8)[0] for i in range(n)]


def decode_hierarchy(chunk):
    hdr = chunk.find(HIERARCHY_HEADER).data
    version, name, num, cx, cy, cz = struct.unpack("<I16sI3f", hdr)
    pivots = []
    pd = chunk.find(PIVOTS).data
    for i in range(num):
        nm, parent, tx, ty, tz, ex, ey, ez, qx, qy, qz, qw = struct.unpack_from("<16sI3f3f4f", pd, i * 60)
        pivots.append({"name": cstr(nm), "parent": parent, "translation": (tx, ty, tz), "euler": (ex, ey, ez),
                       "rotation": (qx, qy, qz, qw)})
    return {"version": version, "name": cstr(name), "center": (cx, cy, cz), "pivots": pivots}


def decode_hlod(chunk):
    version, lod_count, name, hname = struct.unpack("<II16s16s", chunk.find(HLOD_HEADER).data)
    lods = []
    for arr in chunk.find_all(HLOD_LOD_ARRAY):
        count, max_size = struct.unpack("<If", arr.find(HLOD_SUB_OBJECT_ARRAY_HEADER).data)
        subs = []
        for so in arr.find_all(HLOD_SUB_OBJECT):
            bone, nm = struct.unpack("<I32s", so.data)
            subs.append((bone, cstr(nm)))
        lods.append({"max_screen_size": max_size, "sub_objects": subs})
    aggregates = []
    for arr in chunk.find_all(HLOD_AGGREGATE_ARRAY):
        for so in arr.find_all(HLOD_SUB_OBJECT):
            bone, nm = struct.unpack("<I32s", so.data)
            aggregates.append((bone, cstr(nm)))
    return {"version": version, "name": cstr(name), "hierarchy": cstr(hname), "lods": lods, "aggregates": aggregates}


def decode_shader(data, i):
    keys = ("depth_compare", "depth_mask", "color_mask", "dest_blend", "fog_func", "pri_gradient", "sec_gradient",
            "src_blend", "texturing", "detail_color_func", "detail_alpha_func", "shader_preset", "alpha_test",
            "post_detail_color_func", "post_detail_alpha_func", "pad")
    return dict(zip(keys, struct.unpack_from("<16B", data, i * 16)))


def dump(chunks, depth=0, out=None):
    """Readable listing of a chunk tree (debug aid)."""
    out = [] if out is None else out
    for c in chunks:
        nm = NAMES.get(c.id, hex(c.id))
        if c.children is not None:
            out.append("  " * depth + nm)
            dump(c.children, depth + 1, out)
        else:
            extra = ""
            if c.id == MESH_HEADER3:
                h = decode_mesh_header(c.data)
                extra = " %s.%s attr=%#x tris=%d verts=%d" % (h["container_name"], h["mesh_name"], h["attributes"],
                                                             h["num_tris"], h["num_vertices"])
            elif c.id in (TEXTURE_NAME, VERTEX_MATERIAL_NAME, MESH_USER_TEXT, VERTEX_MAPPER_ARGS0,
                          VERTEX_MAPPER_ARGS1):
                extra = " " + repr(cstr(c.data))
            elif c.id == HLOD_SUB_OBJECT:
                bone, nm2 = struct.unpack("<I32s", c.data)
                extra = " bone=%d %s" % (bone, cstr(nm2))
            out.append("  " * depth + "%s [%d]%s" % (nm, len(c.data), extra))
    return out


if __name__ == "__main__":
    import sys
    for p in sys.argv[1:]:
        ch = read_file(p)
        with open(p, "rb") as f:
            same = serialize(ch) == f.read()
        print("==", p.split("/")[-1], "round-trip", "OK" if same else "DIFFERENT")
        print("\n".join(dump(ch)))
