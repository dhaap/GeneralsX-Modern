// GeneralsX @feature dhaap 27/12/2026 gxremaster: texture inventory, effective-file selection and
// classification. Port of hdassets.py cmd_inventory / cmd_classify.
#pragma once

#include <set>
#include <string>
#include <vector>

#include "image.h"

namespace gx {

struct TexRow {
    std::string key;      // lower-case dir + "/" + base name without extension
    std::string base;     // lower-case base name without extension
    std::string relpath;  // name in the archive (forward slashes, original case)
    std::string archive;  // "TexturesZH.big", "ZH_Generals/Textures.big", ...
    std::string ext;      // ".dds" / ".tga"
    int archiveIndex = -1;
    int prio = 0;
    BigEntry entry;
    TexHeader header;
    std::string alpha;     // none / binary / smooth / error
    std::string category;  // model / terrain / road / water / fx / ui / tiny / zhc / normal / code / tree / large
    std::string reason;
    std::string cls;       // vehicle / infantry / static / other (art naming convention)
    // The plan hdassets.py classify would write (4x, cap 2048): used for --dump-classify and tests.
    std::string refAction, refGroup, refOutRel, refOutFormat;
    int refOutW = 0, refOutH = 0;
};

struct Inventory {
    std::vector<BigArchive> archives;  // index = TexRow::archiveIndex
    std::vector<TexRow> rows;          // effective textures only, in hdassets.py inventory order
    size_t allTextureFiles = 0;
    std::vector<std::string> missingArchives;
    std::set<std::string> uiSet, fxSet, roadSet, waterSet, terrainSet, codeSet;
};

// Reads the archives of gameDir (read-only). The base Generals archives are taken from
// gameDir/ZH_Generals, or from generalsDir when that is not empty. Returns false when no texture
// archive was found.
bool buildInventory(const fs::path& gameDir, const fs::path& generalsDir, int jobs, Inventory& inv, std::string& err);

bool readTexture(const Inventory& inv, const TexRow& r, std::vector<uint8_t>& data);
bool decodeTextureData(const TexRow& r, const std::vector<uint8_t>& data, Image& out);
bool decodeTexture(const Inventory& inv, const TexRow& r, Image& out);

// Output size for a wanted scale factor under a cap (0 = no cap, terrain). Returns false when the
// texture would gain less than 1.5x (hdassets.py skips those).
bool planSize(const TexRow& r, double wantScale, int cap, int& outW, int& outH);
int categoryCap(const std::string& category, int maxDim);

std::string textureClass(const std::string& base);
// Selection of hdassets.py normal_selection (normal and RMA sidecars share it).
bool wantsSidecar(const TexRow& r);

void dumpClassifyCsv(const Inventory& inv, const fs::path& file);

}  // namespace gx
