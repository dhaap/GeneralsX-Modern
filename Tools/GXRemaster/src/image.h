// GeneralsX @feature dhaap 27/12/2026 gxremaster: texture codecs (DDS / TGA / PNG) and BIG archives.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "util.h"

namespace gx {

// 8-bit RGBA image. hasAlpha mirrors the Pillow mode the Python pipeline saw (RGBA vs RGB): every
// DDS and every 32-bit TGA is "RGBA", 24/16-bit TGA is "RGB" (alpha is then 255 everywhere).
struct Image {
    int w = 0, h = 0;
    bool hasAlpha = false;
    std::vector<uint8_t> px;  // w*h*4
    void alloc(int width, int height) {
        w = width;
        h = height;
        px.assign(static_cast<size_t>(w) * h * 4, 255);
    }
};

struct TexHeader {
    int w = 0, h = 0, mips = 0;
    std::string format;  // "DXT1", "DXT5", "TGA32a8", ... (same strings as hdassets.py inventory.csv)
    bool tgaTopDown = false;
};

bool parseDdsHeader(const uint8_t* d, size_t n, TexHeader& out);
bool parseTgaHeader(const uint8_t* d, size_t n, TexHeader& out);

// Top mip level only. DXT1/3/5 and uncompressed 16/24/32-bit DDS; TGA through stb_image.
bool decodeDds(const uint8_t* d, size_t n, Image& out);
bool decodeTga(const uint8_t* d, size_t n, Image& out);
bool decodePng(const uint8_t* d, size_t n, Image& out);

// RGB PNG (alpha dropped), fast compression: these are short-lived inputs for the upscaler.
bool encodePngRgb(const Image& img, std::vector<uint8_t>& out);
// DXT1 (alpha ignored) or DXT5 with a full mip chain and the legacy 124-byte header.
void encodeDds(const Image& img, bool dxt5, std::vector<uint8_t>& out);
// Uncompressed true-colour TGA, 24 or 32 bit, with the given row order.
void encodeTga(const Image& img, bool with_alpha, bool top_down, std::vector<uint8_t>& out);
uint64_t ddsBytes(int w, int h, bool dxt5);

// --- BIG archives ------------------------------------------------------------------------------
struct BigEntry {
    std::string name;  // forward slashes, original case, latin1 bytes
    uint32_t offset = 0, size = 0;
};

struct BigArchive {
    fs::path path;
    std::vector<BigEntry> entries;
    bool open(const fs::path& p, std::string* err = nullptr);
    bool read(const BigEntry& e, std::vector<uint8_t>& out) const;
    bool readHead(const BigEntry& e, size_t n, std::vector<uint8_t>& out) const;
};

struct BigInput {
    std::string name;  // archive name with forward slashes
    fs::path file;     // blob on disk
    uint64_t size = 0;
};

// Writes BIGF archives like scripts/tooling/build_big.py (sorted by lower-case name, backslashes,
// 4-byte alignment). The format has 32-bit offsets, so the set is split into "<stem>.big",
// "<stem>_2.big", ... when it would pass maxBytes. Returns the files written (empty on error).
std::vector<fs::path> writeBig(const fs::path& dir, const std::string& stem, std::vector<BigInput> files,
                               uint64_t maxBytes, std::string* err);

}  // namespace gx
