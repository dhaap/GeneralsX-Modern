// GeneralsX @feature dhaap 27/12/2026 gxremaster: texture inventory, effective-file selection and
// classification. Port of hdassets.py cmd_inventory / cmd_classify.
#include "classify.h"

#include <algorithm>
#include <cmath>
#include <map>

namespace gx {

// Highest priority first. Zero Hour archives override the base Generals ones (ZH_Generals/).
static const char* const kTextureArchives[] = {
    "TexturesZH.big", "TerrainZH.big", "W3DZH.big", "WindowZH.big", "EnglishZH.big",
    "ZH_Generals/Textures.big", "ZH_Generals/Terrain.big", "ZH_Generals/W3D.big",
    "ZH_Generals/Window.big", "ZH_Generals/English.big",
};
static const char* const kIniArchives[] = {"INIZH.big", "ZH_Generals/INI.big"};

static const char* const kCodeTextures[] = {
#include "code_textures.inc"
};

static std::string baseName(const std::string& path) {
    const size_t slash = path.find_last_of('/');
    return slash == std::string::npos ? path : path.substr(slash + 1);
}

static std::string stripExt(const std::string& name) {
    const size_t slash = name.find_last_of('/');
    const size_t dot = name.find_last_of('.');
    if (dot == std::string::npos || (slash != std::string::npos && dot < slash) || dot == (slash == std::string::npos ? 0 : slash + 1))
        return name;
    return name.substr(0, dot);
}

// --- INI references (hdassets.py ini_texture_refs) ---------------------------------------------
// Python's \w and \s on latin1-decoded text.
static bool isWord(unsigned char c) {
    if ((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_') return true;
    if (c == 0xAA || c == 0xB5 || c == 0xBA || c == 0xB2 || c == 0xB3 || c == 0xB9 || (c >= 0xBC && c <= 0xBE)) return true;
    return c >= 0xC0 && c != 0xD7 && c != 0xF7;
}

static bool isSpace(unsigned char c) {
    return c == ' ' || (c >= 9 && c <= 13) || (c >= 0x1C && c <= 0x1F) || c == 0x85 || c == 0xA0;
}

// Equivalent of  ^\s*(KEY)\s*=\s*([\w\-\.]+\.(?:tga|dds))  with re.I | re.M, where KEY is
// "texture" (exactTexture) or  \w*texture\w*|particlename|\w*image\w* .
static void iniTextureRefs(const std::vector<uint8_t>& text, bool exactTexture, std::set<std::string>& refs) {
    const size_t n = text.size();
    size_t lineStart = 0;
    while (lineStart <= n) {
        size_t p = lineStart;
        while (p < n && isSpace(text[p])) ++p;
        size_t q = p;
        while (q < n && isWord(text[q])) ++q;
        if (q > p) {
            const std::string key = lower(std::string(text.begin() + static_cast<std::ptrdiff_t>(p), text.begin() + static_cast<std::ptrdiff_t>(q)));
            const bool keyOk = exactTexture ? key == "texture"
                                            : (key.find("texture") != std::string::npos || key == "particlename" ||
                                               key.find("image") != std::string::npos);
            if (keyOk) {
                while (q < n && isSpace(text[q])) ++q;
                if (q < n && text[q] == '=') {
                    ++q;
                    while (q < n && isSpace(text[q])) ++q;
                    size_t e = q;
                    while (e < n && (isWord(text[e]) || text[e] == '-' || text[e] == '.')) ++e;
                    const std::string run = lower(std::string(text.begin() + static_cast<std::ptrdiff_t>(q), text.begin() + static_cast<std::ptrdiff_t>(e)));
                    for (size_t len = run.size(); len >= 5; --len) {
                        if (run.compare(len - 4, 4, ".tga") == 0 || run.compare(len - 4, 4, ".dds") == 0) {
                            refs.insert(run.substr(0, len - 4));
                            break;
                        }
                    }
                }
            }
        }
        size_t nl = lineStart;
        while (nl < n && text[nl] != '\n') ++nl;
        if (nl >= n) break;
        lineStart = nl + 1;
    }
}

// "ZH_Generals/X.big" lives in generalsDir when one was given.
static fs::path findArchive(const fs::path& gameDir, const fs::path& generalsDir, const std::string& name) {
    if (!generalsDir.empty() && startsWith(name, "ZH_Generals/")) return findNoCase(generalsDir, name.substr(12));
    return findNoCase(gameDir, name);
}

static void loadIniSets(const fs::path& gameDir, const fs::path& generalsDir, Inventory& inv) {
    struct Ref {
        size_t archive;
        BigEntry entry;
    };
    std::vector<BigArchive> archives;
    std::map<std::string, Ref> files;  // path below Data/INI, lower case; ZH wins over the base game
    for (const char* name : kIniArchives) {
        const fs::path p = findArchive(gameDir, generalsDir, name);
        BigArchive a;
        if (p.empty() || !a.open(p)) continue;
        archives.push_back(a);
        for (const BigEntry& e : archives.back().entries) {
            const std::string l = lower(e.name);
            if (!endsWith(l, ".ini") || !startsWith(l, "data/ini/")) continue;
            const std::string rel = l.substr(9);
            if (!files.count(rel)) files[rel] = Ref{archives.size() - 1, e};
        }
    }
    std::vector<uint8_t> text;
    for (const auto& kv : files) {
        const std::string& rel = kv.first;
        const bool mapped = startsWith(rel, "mappedimages/");
        const bool particle = rel == "particlesystem.ini" || rel == "default/particlesystem.ini";
        const bool road = rel == "roads.ini";
        const bool water = rel == "water.ini" || rel == "weather.ini";
        const bool terrain = rel == "terrain.ini";
        if (!(mapped || particle || road || water || terrain)) continue;
        if (!archives[kv.second.archive].read(kv.second.entry, text)) continue;
        if (mapped) iniTextureRefs(text, true, inv.uiSet);
        if (particle) iniTextureRefs(text, false, inv.fxSet);
        if (road) iniTextureRefs(text, false, inv.roadSet);
        if (water) iniTextureRefs(text, false, inv.waterSet);
        if (terrain) iniTextureRefs(text, true, inv.terrainSet);
    }
}

// --- classify ----------------------------------------------------------------------------------
static bool endsWithBump(const std::string& b) {
    size_t e = b.size();
    while (e > 0 && b[e - 1] >= '0' && b[e - 1] <= '9') --e;
    return e >= 4 && b.compare(e - 4, 4, "bump") == 0;
}

// (_nrm|_norm|normal|bump\d*)$
static bool isNormalName(const std::string& b) {
    return endsWith(b, "_nrm") || endsWith(b, "_norm") || endsWith(b, "normal") || endsWithBump(b);
}

// (water|wave|caust|^tssky|^tscloud)
static bool isWaterName(const std::string& b) {
    return b.find("water") != std::string::npos || b.find("wave") != std::string::npos || b.find("caust") != std::string::npos ||
           startsWith(b, "tssky") || startsWith(b, "tscloud");
}

// ^(sn(?!ow)|sc[cu]|sa(cb|cmd|control|user|faction)|loadpage|loadscreen|mainmenu|mapselect|scoresc|cursor|font|logo)
static bool isUiPrefix(const std::string& b) {
    if (startsWith(b, "sn") && !startsWith(b, "snow")) return true;
    if (startsWith(b, "scc") || startsWith(b, "scu")) return true;
    for (const char* p : {"sacb", "sacmd", "sacontrol", "sauser", "safaction", "loadpage", "loadscreen", "mainmenu", "mapselect",
                          "scoresc", "cursor", "font", "logo"})
        if (startsWith(b, p)) return true;
    return false;
}

std::string textureClass(const std::string& base) {
    std::string b = base;
    if (startsWith(b, "zhca_")) b = b.substr(5);
    if (b.size() < 2) return "other";
    const std::string two = b.substr(0, 2);
    for (const char* p : {"cb", "cm", "ca", "ab", "nb", "ub", "zb", "at", "nt", "ut", "ct", "zt", "pm", "pa"})
        if (two == p) return "static";
    const bool faction = b[0] == 'a' || b[0] == 'n' || b[0] == 'u' || b[0] == 'c';
    if (faction && b[1] == 'v') return "vehicle";
    if (faction && b[1] == 'i') return "infantry";
    return "other";
}

bool wantsSidecar(const TexRow& r) {
    const std::string& b = r.base;
    if (endsWith(b, "_nrm")) return false;
    // NORMAL_EXCLUDE_RE
    for (const char* p : {"ts", "cine_", "muzzflsh", "lightbeam", "spotlight", "searchlight", "xb_glow", "flame", "zz", "locater",
                          "defeated", "frame", "arcbackground", "skirmish", "scattckhnt", "scmovehint", "scveter", "tmp_", "dm_ring",
                          "foam", "snowtmplt", "lakedusk", "leaflets", "wire", "untitled", "test", "txtest", "reviseduvtezt",
                          "binggordon", "officerclubflag", "nuclearsymbol", "parachute", "fake_supply"})
        if (startsWith(b, p)) return false;
    if (b == "shadow" || b == "shadowd" || b == "shadowi" || b == "shadows" || b == "snow" || endsWith(b, "spec")) return false;
    if (r.category == "model") return true;
    if (r.category != "code") return false;
    // NORMAL_CODE_MODEL_RE: ^(cb|cv|pm|pa|pe|pt(?!s)|uv|av|nv|ub|ab|nb|zb|ut|at|nt)
    for (const char* p : {"cb", "cv", "pm", "pa", "pe", "uv", "av", "nv", "ub", "ab", "nb", "zb", "ut", "at", "nt"})
        if (startsWith(b, p)) return true;
    return startsWith(b, "pt") && !startsWith(b, "pts");
}

int categoryCap(const std::string& category, int maxDim) {
    if (category == "terrain") return 0;
    if (category == "fx") return 1024;
    return maxDim;
}

bool planSize(const TexRow& r, double wantScale, int cap, int& outW, int& outH) {
    const int w = r.header.w, h = r.header.h;
    double scale = wantScale;
    if (cap > 0) {
        scale = std::min(wantScale, static_cast<double>(cap) / std::max(w, h));
        if (scale < 1.5) return false;
    }
    // Python round(): half to even.
    outW = static_cast<int>(std::nearbyint(w * scale));
    outH = static_cast<int>(std::nearbyint(h * scale));
    if (r.category != "terrain") {
        outW = std::max(4, outW / 4 * 4);
        outH = std::max(4, outH / 4 * 4);
    }
    return true;
}

static void classifyRow(TexRow& r, const Inventory& inv, int maxDim) {
    const std::string& base = r.base;
    const std::string d = lower(r.relpath);
    const int w = r.header.w, h = r.header.h, m = std::max(w, h);
    auto set = [&](const char* cat, const std::string& why) {
        r.category = cat;
        r.reason = why;
    };
    if (startsWith(base, "zhc")) {
        set("zhc", "house-colour palette texture (exact palette row, recolored at load)");
    } else if (inv.uiSet.count(base)) {
        set("ui", "MappedImages atlas (exact pixel coordinates)");
    } else if (startsWith(r.archive, "WindowZH") || startsWith(r.archive, "EnglishZH") || startsWith(r.archive, "ZH_Generals/Window") ||
               startsWith(r.archive, "ZH_Generals/English") || d.find("/english/") != std::string::npos) {
        set("ui", "UI/localised archive");
    } else if (startsWith(d, "art/terrain/")) {
        if (!inv.terrainSet.count(base))
            set("tree", "Art/Terrain non-terrain sheet (W3DTreeBuffer: HD size would be misread as 4x4 legacy tiles)");
        else if (m <= 32)
            set("tiny", "32px half tile");
        else
            set("terrain", "terrain tile sheet (64px cells -> 256px)");
    } else if (m <= 32) {
        set("tiny", std::to_string(w) + "x" + std::to_string(h));
    } else if (isNormalName(base)) {
        set("normal", "normal/bump map");
    } else if (inv.codeSet.count(base)) {
        set("code", "texture name hard-coded in engine source (size assumptions possible)");
    } else if (isUiPrefix(base)) {
        set("ui", "UI name prefix");
    } else if (inv.roadSet.count(base)) {
        set("road", "Roads.ini");
    } else if (inv.waterSet.count(base) || isWaterName(base)) {
        set("water", "water/sky");
    } else if (inv.fxSet.count(base) || startsWith(base, "ex") || startsWith(base, "fx") || startsWith(base, "pt_")) {
        set("fx", "particle/FX");
    } else if (m >= maxDim) {
        set("large", "already >= max output dim");
    } else {
        set("model", "model texture (unit/building/prop)");
    }
    r.cls = textureClass(base);

    const std::string& c = r.category;
    const bool process = c == "model" || c == "terrain" || c == "road" || c == "water" || c == "fx";
    r.refAction = process ? "process" : "skip";
    if (!process) return;
    r.refGroup = c == "terrain" ? "terrain" : (c == "water" ? "water" : (c == "fx" ? "fx" : "textures"));
    if (!planSize(r, 4.0, categoryCap(c, maxDim), r.refOutW, r.refOutH)) {
        // hdassets.py still writes the size / path columns for these.
        r.refAction = "skip";
        const double scale = static_cast<double>(categoryCap(c, maxDim)) / std::max(w, h);
        r.refOutW = std::max(4, static_cast<int>(std::nearbyint(w * scale)) / 4 * 4);
        r.refOutH = std::max(4, static_cast<int>(std::nearbyint(h * scale)) / 4 * 4);
    }
    if (c != "terrain") {
        r.refOutRel = stripExt(r.relpath) + ".dds";
        r.refOutFormat = (r.alpha == "none" || r.alpha.empty()) ? "DXT1" : "DXT5";
    } else {
        r.refOutRel = r.relpath;
        const bool a = r.alpha == "binary" || r.alpha == "smooth" || r.header.format.find("a8") != std::string::npos;
        r.refOutFormat = a ? "TGA32" : "TGA24";
    }
}

// --- inventory ---------------------------------------------------------------------------------
bool readTexture(const Inventory& inv, const TexRow& r, std::vector<uint8_t>& data) {
    return inv.archives[static_cast<size_t>(r.archiveIndex)].read(r.entry, data);
}

bool decodeTextureData(const TexRow& r, const std::vector<uint8_t>& data, Image& out) {
    return r.ext == ".dds" ? decodeDds(data.data(), data.size(), out) : decodeTga(data.data(), data.size(), out);
}

bool decodeTexture(const Inventory& inv, const TexRow& r, Image& out) {
    std::vector<uint8_t> data;
    return readTexture(inv, r, data) && decodeTextureData(r, data, out);
}

static std::string alphaKind(const Image& img) {
    if (!img.hasAlpha) return "none";
    const size_t n = static_cast<size_t>(img.w) * img.h;
    int minA = 255;
    size_t mid = 0;
    for (size_t i = 0; i < n; ++i) {
        const int a = img.px[i * 4 + 3];
        minA = std::min(minA, a);
        if (a > 8 && a < 247) ++mid;
    }
    if (minA >= 250) return "none";
    return (static_cast<double>(mid) / static_cast<double>(n)) < 0.002 ? "binary" : "smooth";
}

bool buildInventory(const fs::path& gameDir, const fs::path& generalsDir, int jobs, Inventory& inv, std::string& err) {
    std::vector<TexRow> rows;
    int prio = 0;
    for (const char* name : kTextureArchives) {
        const int thisPrio = prio++;
        const fs::path p = findArchive(gameDir, generalsDir, name);
        BigArchive a;
        if (p.empty() || !a.open(p)) {
            inv.missingArchives.push_back(name);
            continue;
        }
        // Never read our own archives (kTextureArchives has none, this guards a renamed copy).
        if (startsWith(lower(pathToUtf8(p.filename())), "generalsx")) continue;
        inv.archives.push_back(a);
        const int index = static_cast<int>(inv.archives.size()) - 1;
        FILE* f = openFile(p, "rb");
        if (!f) continue;
        uint8_t head[128];
        for (const BigEntry& e : inv.archives.back().entries) {
            const std::string l = lower(e.name);
            const bool dds = endsWith(l, ".dds");
            if (!dds && !endsWith(l, ".tga")) continue;
            TexRow r;
            r.relpath = e.name;
            r.archive = name;
            r.archiveIndex = index;
            r.prio = thisPrio;
            r.entry = e;
            r.ext = dds ? ".dds" : ".tga";
            const size_t slash = l.find_last_of('/');
            const std::string dir = slash == std::string::npos ? "" : l.substr(0, slash);
            r.base = stripExt(baseName(l));
            r.key = dir + "/" + r.base;
            const size_t want = std::min<size_t>(128, e.size);
            const size_t got = seekFile(f, e.offset) ? std::fread(head, 1, want, f) : 0;
            const bool ok = dds ? parseDdsHeader(head, got, r.header) : parseTgaHeader(head, got, r.header);
            if (!ok) {
                r.header = TexHeader();
                r.header.format = "?";
            }
            rows.push_back(std::move(r));
        }
        std::fclose(f);
    }
    inv.allTextureFiles = rows.size();
    if (rows.empty()) {
        err = "no texture archives (TexturesZH.big, ZH_Generals/Textures.big, ...) found in the game folder";
        return false;
    }

    // Effective file per key, as the engine resolves it: DDS beats TGA for the same base name
    // (DDSFileClass is tried first), then archive priority (ZH over base), except that
    // W3DFileSystem::reprioritizeTexturesBySize lets a larger ZH_Generals/Textures.big file win
    // over the same Art/Textures file in TexturesZH.big.
    std::map<std::string, size_t> best;
    auto rank = [&](size_t i) { return std::make_pair(rows[i].ext == ".dds" ? 0 : 1, rows[i].prio); };
    std::map<std::string, std::pair<int, int>> bestRank;
    for (size_t i = 0; i < rows.size(); ++i) {
        auto it = best.find(rows[i].key);
        if (it == best.end() || rank(i) < bestRank[rows[i].key]) {
            best[rows[i].key] = i;
            bestRank[rows[i].key] = rank(i);
        }
    }
    for (size_t i = 0; i < rows.size(); ++i) {
        const TexRow& r = rows[i];
        const TexRow& cur = rows[best[r.key]];
        if (&r != &cur && r.ext == cur.ext && cur.archive == "TexturesZH.big" && r.archive == "ZH_Generals/Textures.big" &&
            startsWith(lower(r.relpath), "art/textures/") && r.entry.size > cur.entry.size)
            best[r.key] = i;
    }
    for (size_t i = 0; i < rows.size(); ++i)
        if (best[rows[i].key] == i) inv.rows.push_back(rows[i]);

    // Alpha analysis (decodes every effective texture once).
    parallelFor(static_cast<int>(inv.rows.size()), jobs, [&](int i) {
        TexRow& r = inv.rows[static_cast<size_t>(i)];
        Image img;
        r.alpha = decodeTexture(inv, r, img) ? alphaKind(img) : "error";
    });

    loadIniSets(gameDir, generalsDir, inv);
    for (const char* n : kCodeTextures) inv.codeSet.insert(n);
    for (TexRow& r : inv.rows) classifyRow(r, inv, 2048);
    return true;
}

void dumpClassifyCsv(const Inventory& inv, const fs::path& file) {
    std::string s = "key,relpath,archive,ext,width,height,format,mips,alpha,bytes,category,action,group,out_w,out_h,out_relpath,out_format,class,sidecar\n";
    for (const TexRow& r : inv.rows) {
        s += r.key + "," + r.relpath + "," + r.archive + "," + r.ext + "," + std::to_string(r.header.w) + "," +
             std::to_string(r.header.h) + "," + r.header.format + "," + std::to_string(r.header.mips) + "," + r.alpha + "," +
             std::to_string(r.entry.size) + "," + r.category + "," + r.refAction + "," + r.refGroup + "," +
             std::to_string(r.refOutW) + "," + std::to_string(r.refOutH) + "," + r.refOutRel + "," + r.refOutFormat + "," + r.cls +
             "," + (wantsSidecar(r) ? "1" : "0") + "\n";
    }
    writeFileAtomic(file, s.data(), s.size());
}

}  // namespace gx
