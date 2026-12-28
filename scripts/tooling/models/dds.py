#!/usr/bin/env python3
# GeneralsX @feature dhaap 27/12/2026 BIG archive reading and a deterministic DXT1 writer for the model bake.
"""File formats the bake needs, in plain numpy so the logic can be ported to Tools/GXRemaster.

  * BIG archives: list / read entries (read only).
  * textures: decode DDS (DXT1 / DXT3 / DXT5 / uncompressed) and TGA to float RGBA through Pillow.
  * DXT1 with a full mip chain: principal-axis range fit, written without any library so the bytes depend only on
    the input pixels.
"""
import io
import os
import struct

import numpy as np
from PIL import Image


# ---- BIG ------------------------------------------------------------------------------------------------------------

def big_entries(path):
    """[(name with forward slashes, offset, size)] of a BIGF / BIG4 archive."""
    with open(path, "rb") as f:
        hdr = f.read(16)
        if hdr[:4] not in (b"BIGF", b"BIG4"):
            raise ValueError("not a BIG archive: " + path)
        count, first = struct.unpack(">II", hdr[8:16])
        table = f.read(first - 16)
    out, pos = [], 0
    for _ in range(count):
        off, size = struct.unpack(">II", table[pos:pos + 8])
        end = table.index(b"\0", pos + 8)
        out.append((table[pos + 8:end].decode("latin1").replace("\\", "/"), off, size))
        pos = end + 1
    return out


class GameFiles:
    """Finds files by name in the archives of a game folder. `archives`: relative paths in search order."""

    def __init__(self, root, archives):
        self.index = {}
        for rel in archives:
            path = os.path.join(root, rel)
            if not os.path.isfile(path):
                continue
            for name, off, size in big_entries(path):
                self.index.setdefault(name.lower(), (path, off, size))

    def read(self, name):
        hit = self.index.get(name.lower())
        if hit is None:
            return None
        with open(hit[0], "rb") as f:
            f.seek(hit[1])
            return f.read(hit[2])

    def texture(self, base):
        """Bytes of Art/Textures/<base>.dds or .tga, or None."""
        for ext in (".dds", ".tga"):
            data = self.read("art/textures/" + base.lower() + ext)
            if data is not None:
                return data
        return None


def decode_image(data):
    """Texture bytes -> float64 RGBA array (h, w, 4), 0..1, row 0 = top."""
    img = Image.open(io.BytesIO(data))
    img.load()
    return np.asarray(img.convert("RGBA"), dtype=np.float64) / 255.0


# ---- DXT1 -----------------------------------------------------------------------------------------------------------

def _to565(c):
    """float (n, 3) 0..255 -> integer 5:6:5 components."""
    r = np.clip(np.floor(c[:, 0] * 31.0 / 255.0 + 0.5), 0, 31).astype(np.int64)
    g = np.clip(np.floor(c[:, 1] * 63.0 / 255.0 + 0.5), 0, 63).astype(np.int64)
    b = np.clip(np.floor(c[:, 2] * 31.0 / 255.0 + 0.5), 0, 31).astype(np.int64)
    return r, g, b


def _from565(r, g, b):
    return np.stack([(r << 3) | (r >> 2), (g << 2) | (g >> 4), (b << 3) | (b >> 2)], 1).astype(np.float64)


def dxt1_blocks(rgb):
    """uint8 (h, w, 3), h and w multiples of 4 (or smaller than 4: padded by repetition) -> DXT1 bytes."""
    h, w = rgb.shape[:2]
    if h % 4 or w % 4:
        rgb = np.pad(rgb, ((0, (4 - h % 4) % 4), (0, (4 - w % 4) % 4), (0, 0)), mode="edge")
        h, w = rgb.shape[:2]
    px = rgb.reshape(h // 4, 4, w // 4, 4, 3).transpose(0, 2, 1, 3, 4).reshape(-1, 16, 3).astype(np.float64)
    mean = px.mean(1)
    d = px - mean[:, None, :]
    # principal axis of each block: covariance, then a few power iterations from the diagonal of the bounding box
    cov = np.empty((len(px), 3, 3))
    for i in range(3):
        for j in range(3):
            cov[:, i, j] = (d[:, :, i] * d[:, :, j]).sum(1)
    axis = px.max(1) - px.min(1) + 1e-3
    for _ in range(4):
        axis = np.stack([cov[:, i, 0] * axis[:, 0] + cov[:, i, 1] * axis[:, 1] + cov[:, i, 2] * axis[:, 2]
                         for i in range(3)], 1)
        ln = np.sqrt((axis * axis).sum(1))
        axis = np.where(ln[:, None] > 1e-9, axis / np.maximum(ln, 1e-9)[:, None], 1.0 / np.sqrt(3.0))
    t = d[:, :, 0] * axis[:, None, 0] + d[:, :, 1] * axis[:, None, 1] + d[:, :, 2] * axis[:, None, 2]
    e0 = mean + axis * t.max(1)[:, None]
    e1 = mean + axis * t.min(1)[:, None]
    r0, g0, b0 = _to565(e0)
    r1, g1, b1 = _to565(e1)
    c0 = (r0 << 11) | (g0 << 5) | b0
    c1 = (r1 << 11) | (g1 << 5) | b1
    swap = c0 < c1
    c0, c1 = np.where(swap, c1, c0), np.where(swap, c0, c1)
    r0, r1 = np.where(swap, r1, r0), np.where(swap, r0, r1)
    g0, g1 = np.where(swap, g1, g0), np.where(swap, g0, g1)
    b0, b1 = np.where(swap, b1, b0), np.where(swap, b0, b1)
    p0, p1 = _from565(r0, g0, b0), _from565(r1, g1, b1)
    pal = np.stack([p0, p1, (2 * p0 + p1) / 3.0, (p0 + 2 * p1) / 3.0], 1)          # (n, 4, 3)
    dist = ((px[:, :, None, :] - pal[:, None, :, :]) ** 2).sum(3)                  # (n, 16, 4)
    idx = dist.argmin(2).astype(np.uint32)
    idx[c0 == c1] = 0   # equal endpoints select the 3-colour mode; index 0 is the colour in both modes
    bits = np.zeros(len(px), dtype=np.uint32)
    for k in range(16):
        bits |= idx[:, k] << np.uint32(2 * k)
    out = np.empty(len(px), dtype=[("c0", "<u2"), ("c1", "<u2"), ("bits", "<u4")])
    out["c0"], out["c1"], out["bits"] = c0, c1, bits
    return out.tobytes()


def mip_chain(img, normalize=False):
    """float (h, w, 3) 0..1 -> list of levels down to 1x1 (2x2 box filter). `normalize`: tangent-space normal maps
    are re-normalised at every level."""
    levels = [img]
    while levels[-1].shape[0] > 1 or levels[-1].shape[1] > 1:
        a = levels[-1]
        h, w = a.shape[:2]
        if h > 1:
            a = (a[0::2] + a[1::2]) * 0.5
        if w > 1:
            a = (a[:, 0::2] + a[:, 1::2]) * 0.5
        if normalize:
            v = a * 2.0 - 1.0
            v = v / np.maximum(np.sqrt((v * v).sum(2, keepdims=True)), 1e-6)
            a = v * 0.5 + 0.5
        levels.append(a)
    return levels


def encode_dxt1(img, normalize=False):
    """float (h, w, 3) 0..1, power-of-two size -> bytes of a DXT1 .dds with all mip levels."""
    h, w = img.shape[:2]
    levels = mip_chain(np.asarray(img, dtype=np.float64), normalize)
    body = b"".join(dxt1_blocks(np.clip(np.floor(lv * 255.0 + 0.5), 0, 255).astype(np.uint8)) for lv in levels)
    flags = 0x1 | 0x2 | 0x4 | 0x1000 | 0x20000 | 0x80000     # caps, height, width, pixelformat, mipmapcount, linearsize
    hdr = struct.pack("<4sIIIIIII44x", b"DDS ", 124, flags, h, w, max(1, w // 4) * max(1, h // 4) * 8, 0, len(levels))
    hdr += struct.pack("<II4sIIIII", 32, 0x4, b"DXT1", 0, 0, 0, 0, 0)
    hdr += struct.pack("<IIIII", 0x1000 | 0x8 | 0x400000, 0, 0, 0, 0)
    assert len(hdr) == 128
    return hdr + body
