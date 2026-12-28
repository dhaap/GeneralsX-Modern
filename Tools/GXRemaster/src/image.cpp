// GeneralsX @feature dhaap 27/12/2026 gxremaster: texture codecs (DDS / TGA / PNG) and BIG archives.
#include "image.h"

#include <algorithm>
#include <cstring>

#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_ONLY_TGA
#define STBI_NO_STDIO
#define STBI_NO_FAILURE_STRINGS
#include "../third_party/stb_image.h"

#define STB_IMAGE_WRITE_IMPLEMENTATION
#define STBI_WRITE_NO_STDIO
#include "../third_party/stb_image_write.h"

#define STB_DXT_IMPLEMENTATION
#include "../third_party/stb_dxt.h"

namespace gx {

static inline uint32_t rd32(const uint8_t* p) { return p[0] | (p[1] << 8) | (p[2] << 16) | (static_cast<uint32_t>(p[3]) << 24); }
static inline uint16_t rd16(const uint8_t* p) { return static_cast<uint16_t>(p[0] | (p[1] << 8)); }
static inline uint32_t be32(const uint8_t* p) { return (static_cast<uint32_t>(p[0]) << 24) | (p[1] << 16) | (p[2] << 8) | p[3]; }
static inline void wr32(std::vector<uint8_t>& v, uint32_t x) {
    v.push_back(static_cast<uint8_t>(x));
    v.push_back(static_cast<uint8_t>(x >> 8));
    v.push_back(static_cast<uint8_t>(x >> 16));
    v.push_back(static_cast<uint8_t>(x >> 24));
}

bool parseDdsHeader(const uint8_t* d, size_t n, TexHeader& out) {
    if (n < 128 || std::memcmp(d, "DDS ", 4) != 0) return false;
    out.h = static_cast<int>(rd32(d + 12));
    out.w = static_cast<int>(rd32(d + 16));
    out.mips = static_cast<int>(rd32(d + 28));
    if (out.mips == 0) out.mips = 1;
    const uint32_t pfFlags = rd32(d + 80);
    const uint32_t bits = rd32(d + 88);
    const uint32_t amask = rd32(d + 104);
    if (pfFlags & 0x4) {
        out.format.assign(reinterpret_cast<const char*>(d + 84), 4);
    } else if (bits == 32) {
        out.format = amask ? "A8R8G8B8" : "X8R8G8B8";
    } else if (bits == 24) {
        out.format = "R8G8B8";
    } else if (bits == 16) {
        out.format = "RGB16";
    } else {
        out.format = "RGB" + std::to_string(bits);
    }
    return true;
}

bool parseTgaHeader(const uint8_t* d, size_t n, TexHeader& out) {
    if (n < 18) return false;
    const int type = d[2];
    out.w = rd16(d + 12);
    out.h = rd16(d + 14);
    const int bpp = d[16];
    const int abits = d[17] & 0x0F;
    out.mips = 1;
    out.tgaTopDown = (d[17] & 0x20) != 0;
    out.format = "TGA" + std::to_string(bpp) + ((type & 0x08) ? "RLE" : "") + (abits ? "a" + std::to_string(abits) : "");
    return true;
}

// Same integer maths as Pillow's BcnDecode.c, so alpha statistics match the Python pipeline.
static inline void rgb565(uint16_t c, int& r, int& g, int& b) {
    r = (c & 0xf800) >> 8;
    r |= r >> 5;
    g = (c & 0x7e0) >> 3;
    g |= g >> 6;
    b = (c & 0x1f) << 3;
    b |= b >> 5;
}

static void decodeColorBlock(const uint8_t* src, uint8_t out[16][4], bool opaque) {
    const uint16_t c0 = rd16(src), c1 = rd16(src + 2);
    int r0, g0, b0, r1, g1, b1;
    rgb565(c0, r0, g0, b0);
    rgb565(c1, r1, g1, b1);
    uint8_t p[4][4];
    p[0][0] = static_cast<uint8_t>(r0); p[0][1] = static_cast<uint8_t>(g0); p[0][2] = static_cast<uint8_t>(b0); p[0][3] = 255;
    p[1][0] = static_cast<uint8_t>(r1); p[1][1] = static_cast<uint8_t>(g1); p[1][2] = static_cast<uint8_t>(b1); p[1][3] = 255;
    if (c0 > c1 || opaque) {
        p[2][0] = static_cast<uint8_t>((2 * r0 + r1) / 3); p[2][1] = static_cast<uint8_t>((2 * g0 + g1) / 3);
        p[2][2] = static_cast<uint8_t>((2 * b0 + b1) / 3); p[2][3] = 255;
        p[3][0] = static_cast<uint8_t>((r0 + 2 * r1) / 3); p[3][1] = static_cast<uint8_t>((g0 + 2 * g1) / 3);
        p[3][2] = static_cast<uint8_t>((b0 + 2 * b1) / 3); p[3][3] = 255;
    } else {
        p[2][0] = static_cast<uint8_t>((r0 + r1) / 2); p[2][1] = static_cast<uint8_t>((g0 + g1) / 2);
        p[2][2] = static_cast<uint8_t>((b0 + b1) / 2); p[2][3] = 255;
        p[3][0] = p[3][1] = p[3][2] = p[3][3] = 0;
    }
    const uint32_t lut = rd32(src + 4);
    for (int i = 0; i < 16; ++i) std::memcpy(out[i], p[(lut >> (2 * i)) & 3], 4);
}

bool decodeDds(const uint8_t* d, size_t n, Image& out) {
    TexHeader hd;
    if (!parseDdsHeader(d, n, hd) || hd.w <= 0 || hd.h <= 0 || hd.w > 16384 || hd.h > 16384) return false;
    const uint8_t* src = d + 128;
    const size_t avail = n - 128;
    out.alloc(hd.w, hd.h);
    const std::string& f = hd.format;
    if (f == "DXT1" || f == "DXT3" || f == "DXT5" || f == "DXT2" || f == "DXT4") {
        const bool dxt1 = f == "DXT1";
        const bool dxt3 = f == "DXT3" || f == "DXT2";
        const size_t bs = dxt1 ? 8 : 16;
        const int bw = (hd.w + 3) / 4, bh = (hd.h + 3) / 4;
        if (avail < static_cast<size_t>(bw) * bh * bs) return false;
        out.hasAlpha = true;
        uint8_t blk[16][4];
        for (int by = 0; by < bh; ++by)
            for (int bx = 0; bx < bw; ++bx) {
                const uint8_t* b = src + (static_cast<size_t>(by) * bw + bx) * bs;
                decodeColorBlock(dxt1 ? b : b + 8, blk, !dxt1);
                if (dxt3) {
                    for (int i = 0; i < 16; ++i) blk[i][3] = static_cast<uint8_t>(((b[i / 2] >> ((i & 1) * 4)) & 0xF) * 17);
                } else if (!dxt1) {
                    int a[8];
                    a[0] = b[0];
                    a[1] = b[1];
                    if (a[0] > a[1]) {
                        for (int i = 1; i < 7; ++i) a[i + 1] = ((7 - i) * a[0] + i * a[1]) / 7;
                    } else {
                        for (int i = 1; i < 5; ++i) a[i + 1] = ((5 - i) * a[0] + i * a[1]) / 5;
                        a[6] = 0;
                        a[7] = 255;
                    }
                    uint64_t bits = 0;
                    for (int i = 0; i < 6; ++i) bits |= static_cast<uint64_t>(b[2 + i]) << (8 * i);
                    for (int i = 0; i < 16; ++i) blk[i][3] = static_cast<uint8_t>(a[(bits >> (3 * i)) & 7]);
                }
                for (int y = 0; y < 4; ++y) {
                    const int py = by * 4 + y;
                    if (py >= hd.h) break;
                    for (int x = 0; x < 4; ++x) {
                        const int pxx = bx * 4 + x;
                        if (pxx >= hd.w) break;
                        std::memcpy(&out.px[(static_cast<size_t>(py) * hd.w + pxx) * 4], blk[y * 4 + x], 4);
                    }
                }
            }
        return true;
    }
    const uint32_t pfFlags = rd32(d + 80);
    if (pfFlags & 0x4) return false;  // unknown FourCC
    const uint32_t bits = rd32(d + 88);
    if (bits != 16 && bits != 24 && bits != 32) return false;
    const uint32_t masks[4] = {rd32(d + 92), rd32(d + 96), rd32(d + 100), (pfFlags & 0x1) ? rd32(d + 104) : 0};
    const size_t bpp = bits / 8;
    if (avail < static_cast<size_t>(hd.w) * hd.h * bpp) return false;
    out.hasAlpha = masks[3] != 0;
    int shift[4], width[4];
    for (int c = 0; c < 4; ++c) {
        shift[c] = 0;
        width[c] = 0;
        uint32_t m = masks[c];
        if (!m) continue;
        while (!(m & 1)) {
            m >>= 1;
            ++shift[c];
        }
        while (m & 1) {
            m >>= 1;
            ++width[c];
        }
    }
    for (size_t i = 0, cnt = static_cast<size_t>(hd.w) * hd.h; i < cnt; ++i) {
        uint32_t v = 0;
        for (size_t k = 0; k < bpp; ++k) v |= static_cast<uint32_t>(src[i * bpp + k]) << (8 * k);
        for (int c = 0; c < 4; ++c) {
            if (!width[c]) {
                out.px[i * 4 + c] = 255;
                continue;
            }
            const uint32_t x = (v & masks[c]) >> shift[c];
            const uint32_t maxv = (1u << width[c]) - 1;
            out.px[i * 4 + c] = static_cast<uint8_t>((x * 255 + maxv / 2) / maxv);
        }
    }
    return true;
}

static bool decodeStb(const uint8_t* d, size_t n, Image& out) {
    if (n > 0x7fffffffu) return false;
    int w = 0, h = 0, comp = 0;
    stbi_uc* p = stbi_load_from_memory(d, static_cast<int>(n), &w, &h, &comp, 4);
    if (!p) return false;
    out.w = w;
    out.h = h;
    out.hasAlpha = (comp == 4 || comp == 2);
    out.px.assign(p, p + static_cast<size_t>(w) * h * 4);
    stbi_image_free(p);
    return true;
}

bool decodeTga(const uint8_t* d, size_t n, Image& out) { return decodeStb(d, n, out); }
bool decodePng(const uint8_t* d, size_t n, Image& out) { return decodeStb(d, n, out); }

static void pngSink(void* ctx, void* data, int size) {
    std::vector<uint8_t>* v = static_cast<std::vector<uint8_t>*>(ctx);
    const uint8_t* p = static_cast<const uint8_t*>(data);
    v->insert(v->end(), p, p + size);
}

bool encodePngRgb(const Image& img, std::vector<uint8_t>& out) {
    std::vector<uint8_t> rgb(static_cast<size_t>(img.w) * img.h * 3);
    for (size_t i = 0, n = static_cast<size_t>(img.w) * img.h; i < n; ++i) {
        rgb[i * 3] = img.px[i * 4];
        rgb[i * 3 + 1] = img.px[i * 4 + 1];
        rgb[i * 3 + 2] = img.px[i * 4 + 2];
    }
    out.clear();
    stbi_write_png_compression_level = 1;
    return stbi_write_png_to_func(pngSink, &out, img.w, img.h, 3, rgb.data(), img.w * 3) != 0;
}

static int mipCount(int w, int h) {
    int m = std::max(w, h), n = 1;
    while (m > 1) {
        m >>= 1;
        ++n;
    }
    return n;
}

uint64_t ddsBytes(int w, int h, bool dxt5) {
    uint64_t total = 128;
    for (int i = 0, n = mipCount(w, h); i < n; ++i) {
        const int mw = std::max(1, w >> i), mh = std::max(1, h >> i);
        total += static_cast<uint64_t>((mw + 3) / 4) * ((mh + 3) / 4) * (dxt5 ? 16 : 8);
    }
    return total;
}

static void compressLevel(const std::vector<uint8_t>& px, int w, int h, bool dxt5, std::vector<uint8_t>& out) {
    const int bw = (w + 3) / 4, bh = (h + 3) / 4;
    const size_t bs = dxt5 ? 16 : 8;
    const size_t base = out.size();
    out.resize(base + static_cast<size_t>(bw) * bh * bs);
    uint8_t blk[64];
    for (int by = 0; by < bh; ++by)
        for (int bx = 0; bx < bw; ++bx) {
            for (int y = 0; y < 4; ++y) {
                const int sy = std::min(by * 4 + y, h - 1);
                for (int x = 0; x < 4; ++x) {
                    const int sx = std::min(bx * 4 + x, w - 1);
                    std::memcpy(blk + (y * 4 + x) * 4, &px[(static_cast<size_t>(sy) * w + sx) * 4], 4);
                    if (!dxt5) blk[(y * 4 + x) * 4 + 3] = 255;
                }
            }
            stb_compress_dxt_block(&out[base + (static_cast<size_t>(by) * bw + bx) * bs], blk, dxt5 ? 1 : 0, STB_DXT_HIGHQUAL);
        }
}

void encodeDds(const Image& img, bool dxt5, std::vector<uint8_t>& out) {
    const int levels = mipCount(img.w, img.h);
    out.clear();
    out.reserve(static_cast<size_t>(ddsBytes(img.w, img.h, dxt5)));
    out.insert(out.end(), {'D', 'D', 'S', ' '});
    wr32(out, 124);
    wr32(out, 0x000A1007);  // CAPS | HEIGHT | WIDTH | PIXELFORMAT | MIPMAPCOUNT | LINEARSIZE
    wr32(out, static_cast<uint32_t>(img.h));
    wr32(out, static_cast<uint32_t>(img.w));
    wr32(out, static_cast<uint32_t>(((img.w + 3) / 4) * ((img.h + 3) / 4) * (dxt5 ? 16 : 8)));
    wr32(out, 0);
    wr32(out, static_cast<uint32_t>(levels));
    for (int i = 0; i < 11; ++i) wr32(out, 0);
    wr32(out, 32);
    wr32(out, 0x4);  // FOURCC
    out.insert(out.end(), {'D', 'X', 'T', static_cast<uint8_t>(dxt5 ? '5' : '1')});
    for (int i = 0; i < 5; ++i) wr32(out, 0);
    wr32(out, 0x401008);  // COMPLEX | TEXTURE | MIPMAP
    for (int i = 0; i < 4; ++i) wr32(out, 0);

    std::vector<uint8_t> cur = img.px, next;
    int w = img.w, h = img.h;
    for (int level = 0; level < levels; ++level) {
        compressLevel(cur, w, h, dxt5, out);
        if (level + 1 == levels) break;
        const int nw = std::max(1, w / 2), nh = std::max(1, h / 2);
        next.resize(static_cast<size_t>(nw) * nh * 4);
        for (int y = 0; y < nh; ++y) {
            const int y0 = std::min(y * 2, h - 1), y1 = std::min(y * 2 + 1, h - 1);
            for (int x = 0; x < nw; ++x) {
                const int x0 = std::min(x * 2, w - 1), x1 = std::min(x * 2 + 1, w - 1);
                for (int c = 0; c < 4; ++c) {
                    const int s = cur[(static_cast<size_t>(y0) * w + x0) * 4 + c] + cur[(static_cast<size_t>(y0) * w + x1) * 4 + c] +
                                  cur[(static_cast<size_t>(y1) * w + x0) * 4 + c] + cur[(static_cast<size_t>(y1) * w + x1) * 4 + c];
                    next[(static_cast<size_t>(y) * nw + x) * 4 + c] = static_cast<uint8_t>((s + 2) / 4);
                }
            }
        }
        cur.swap(next);
        w = nw;
        h = nh;
    }
}

void encodeTga(const Image& img, bool with_alpha, bool top_down, std::vector<uint8_t>& out) {
    const int bpp = with_alpha ? 4 : 3;
    out.assign(18, 0);
    out[2] = 2;
    out[12] = static_cast<uint8_t>(img.w & 0xFF);
    out[13] = static_cast<uint8_t>(img.w >> 8);
    out[14] = static_cast<uint8_t>(img.h & 0xFF);
    out[15] = static_cast<uint8_t>(img.h >> 8);
    out[16] = static_cast<uint8_t>(bpp * 8);
    out[17] = static_cast<uint8_t>((with_alpha ? 8 : 0) | (top_down ? 0x20 : 0));
    out.reserve(18 + static_cast<size_t>(img.w) * img.h * bpp + 26);
    for (int row = 0; row < img.h; ++row) {
        const int y = top_down ? row : img.h - 1 - row;
        const uint8_t* s = &img.px[static_cast<size_t>(y) * img.w * 4];
        for (int x = 0; x < img.w; ++x) {
            out.push_back(s[x * 4 + 2]);
            out.push_back(s[x * 4 + 1]);
            out.push_back(s[x * 4]);
            if (with_alpha) out.push_back(s[x * 4 + 3]);
        }
    }
    static const char footer[] = "\0\0\0\0\0\0\0\0TRUEVISION-XFILE.";
    out.insert(out.end(), footer, footer + 26);
}

// --- BIG ---------------------------------------------------------------------------------------
bool BigArchive::open(const fs::path& p, std::string* err) {
    path = p;
    entries.clear();
    FILE* f = openFile(p, "rb");
    if (!f) {
        if (err) *err = "cannot open";
        return false;
    }
    uint8_t hdr[16];
    bool ok = std::fread(hdr, 1, 16, f) == 16 && (!std::memcmp(hdr, "BIGF", 4) || !std::memcmp(hdr, "BIG4", 4));
    std::vector<uint8_t> table;
    uint32_t count = 0;
    if (ok) {
        count = be32(hdr + 8);
        const uint32_t first = be32(hdr + 12);
        ok = first >= 16 && first < 0x10000000u;
        if (ok) {
            table.resize(first - 16);
            ok = table.empty() || std::fread(table.data(), 1, table.size(), f) == table.size();
        }
    }
    std::fclose(f);
    if (!ok) {
        if (err) *err = "not a BIG archive";
        return false;
    }
    size_t pos = 0;
    for (uint32_t i = 0; i < count; ++i) {
        if (pos + 9 > table.size()) break;
        BigEntry e;
        e.offset = be32(&table[pos]);
        e.size = be32(&table[pos + 4]);
        size_t end = pos + 8;
        while (end < table.size() && table[end]) ++end;
        e.name.assign(reinterpret_cast<const char*>(&table[pos + 8]), end - pos - 8);
        std::replace(e.name.begin(), e.name.end(), '\\', '/');
        pos = end + 1;
        entries.push_back(std::move(e));
    }
    return true;
}

bool BigArchive::readHead(const BigEntry& e, size_t n, std::vector<uint8_t>& out) const {
    out.clear();
    FILE* f = openFile(path, "rb");
    if (!f) return false;
    n = std::min<size_t>(n, e.size);
    out.resize(n);
    const bool ok = seekFile(f, e.offset) && (n == 0 || std::fread(out.data(), 1, n, f) == n);
    std::fclose(f);
    return ok;
}

bool BigArchive::read(const BigEntry& e, std::vector<uint8_t>& out) const { return readHead(e, e.size, out); }

static void be32put(std::vector<uint8_t>& v, uint32_t x) {
    v.push_back(static_cast<uint8_t>(x >> 24));
    v.push_back(static_cast<uint8_t>(x >> 16));
    v.push_back(static_cast<uint8_t>(x >> 8));
    v.push_back(static_cast<uint8_t>(x));
}

static bool writeOneBig(const fs::path& target, const std::vector<BigInput>& files, size_t from, size_t to, std::string* err) {
    uint64_t tableSize = 0;
    for (size_t i = from; i < to; ++i) tableSize += 8 + files[i].name.size() + 1;
    const uint64_t first = (16 + tableSize + 3) & ~static_cast<uint64_t>(3);
    std::vector<uint8_t> head;
    head.reserve(static_cast<size_t>(first));
    head.insert(head.end(), {'B', 'I', 'G', 'F'});
    uint64_t off = first;
    std::vector<uint64_t> offsets;
    for (size_t i = from; i < to; ++i) {
        offsets.push_back(off);
        off = (off + files[i].size + 3) & ~static_cast<uint64_t>(3);
    }
    const uint64_t total = off;
    wr32(head, static_cast<uint32_t>(total));
    be32put(head, static_cast<uint32_t>(to - from));
    be32put(head, static_cast<uint32_t>(first));
    for (size_t i = from; i < to; ++i) {
        be32put(head, static_cast<uint32_t>(offsets[i - from]));
        be32put(head, static_cast<uint32_t>(files[i].size));
        std::string n = files[i].name;
        std::replace(n.begin(), n.end(), '/', '\\');
        head.insert(head.end(), n.begin(), n.end());
        head.push_back(0);
    }
    head.resize(static_cast<size_t>(first), 0);

    fs::path tmp = target;
    tmp += ".tmp";
    FILE* f = openFile(tmp, "wb");
    if (!f) {
        if (err) *err = "cannot create " + pathToUtf8(tmp);
        return false;
    }
    bool ok = std::fwrite(head.data(), 1, head.size(), f) == head.size();
    std::vector<uint8_t> blob;
    static const uint8_t zeros[4] = {0, 0, 0, 0};
    for (size_t i = from; ok && i < to; ++i) {
        ok = readFile(files[i].file, blob) && blob.size() == files[i].size;
        if (!ok) {
            if (err) *err = "cannot read " + pathToUtf8(files[i].file);
            break;
        }
        ok = blob.empty() || std::fwrite(blob.data(), 1, blob.size(), f) == blob.size();
        const size_t pad = static_cast<size_t>((4 - (files[i].size & 3)) & 3);
        if (ok && pad) ok = std::fwrite(zeros, 1, pad, f) == pad;
        if (!ok && err) *err = "write failed (disk full?) " + pathToUtf8(tmp);
    }
    ok = (std::fclose(f) == 0) && ok;
    std::error_code ec;
    if (!ok) {
        fs::remove(tmp, ec);
        if (err && err->empty()) *err = "write failed " + pathToUtf8(tmp);
        return false;
    }
    fs::remove(target, ec);
    fs::rename(tmp, target, ec);
    if (ec) {
        if (err) *err = "cannot rename to " + pathToUtf8(target);
        return false;
    }
    return true;
}

std::vector<fs::path> writeBig(const fs::path& dir, const std::string& stem, std::vector<BigInput> files, uint64_t maxBytes,
                               std::string* err) {
    std::sort(files.begin(), files.end(), [](const BigInput& a, const BigInput& b) {
        std::string x = lower(a.name), y = lower(b.name);
        std::replace(x.begin(), x.end(), '/', '\\');
        std::replace(y.begin(), y.end(), '/', '\\');
        return x < y;
    });
    std::vector<fs::path> written;
    size_t from = 0;
    int part = 1;
    while (from < files.size() || part == 1) {
        uint64_t bytes = 16;
        size_t to = from;
        while (to < files.size()) {
            const uint64_t add = 8 + files[to].name.size() + 1 + files[to].size + 4;
            if (to > from && bytes + add > maxBytes) break;
            bytes += add;
            ++to;
        }
        const fs::path target = dir / pathFromUtf8(part == 1 ? stem + ".big" : stem + "_" + std::to_string(part) + ".big");
        if (!writeOneBig(target, files, from, to, err)) return std::vector<fs::path>();
        written.push_back(target);
        from = to;
        ++part;
        if (from >= files.size()) break;
    }
    return written;
}

}  // namespace gx
