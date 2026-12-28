// GeneralsX @feature dhaap 27/12/2026 gxremaster: remasters the player's own Zero Hour textures on the
// player's machine (AI / Lanczos upscale, normal maps, roughness-metal-AO maps) into generalsx_hd_*.big.
// Standalone port of scripts/tooling/hdassets/hdassets.py for the installers. The tool ships; its
// outputs are derived from the game files and never do.
#if defined(__MINGW32__) && !defined(__USE_MINGW_ANSI_STDIO)
#define __USE_MINGW_ANSI_STDIO 1  // C99 printf formats (%zu, %llu) with the old msvcrt
#endif

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <vector>

#ifndef GXR_NO_THREADS
#include <mutex>
#endif

#include "classify.h"
#include "filters.h"
#include "image.h"
#include "maps.h"
#include "upscale.h"
#include "util.h"

using namespace gx;

namespace {

const char* const kVersion = "1.0.0";
const char* const kStateMagic = "gxremaster-state 2";
const char* const kModel = "realesrgan-x4plus";
// BIG offsets are 32 bit and the engine reads them into signed ints on some paths: stay below 2 GB.
const uint64_t kMaxBigBytes = 1900ull * 1000 * 1000;
// Rough speeds before anything is measured (M3 Pro class machine): wall seconds per source megapixel
// for the AI upscale including the blend and the DXT encode, the same for the built-in resampler, and
// CPU seconds per megapixel for one normal or material map.
const double kAiSecondsPerMpx = 17.0;
const double kBuiltinSecondsPerMpx = 1.2;
const double kSidecarCpuSecondsPerMpx = 0.2;

enum ExitCode { kOk = 0, kFailed = 1, kUsage = 2, kNoGame = 3, kNoOutput = 4 };

#ifndef GXR_NO_THREADS
std::mutex g_lock;
#define GX_LOCK() std::lock_guard<std::mutex> guard(g_lock)
#else
#define GX_LOCK() (void)0
#endif

void say(const char* tag, const std::string& msg) {
    std::printf("%s %s\n", tag, msg.c_str());
    std::fflush(stdout);
}

struct Options {
    std::string game, generals, out, upscaler, models, work, quality = "balanced", only = "all", list, dumpClassify, groups;
    bool resume = false, estimate = false, deterministic = false, keepWork = false, inPlace = false, spaceCheck = true;
    int jobs = 0, limit = 0;
};

enum class Kind { Upscale, Normal, Rma };

struct Job {
    Kind kind = Kind::Upscale;
    const TexRow* row = nullptr;
    const TexRow* day = nullptr;
    std::string group;    // textures / terrain / water / fx / normals / rma
    std::string outName;  // name inside the archive
    std::string format;   // DXT1 / DXT5 / TGA24 / TGA32
    int ow = 0, oh = 0;
    double srcMpx = 0.0;  // megapixels the upscaler has to process (with wrap padding)
    uint64_t bytes = 0;
    uint64_t sig = 0;
    bool done = false;
};

std::string stripExt(const std::string& name) {
    const size_t dot = name.find_last_of('.');
    const size_t slash = name.find_last_of('/');
    if (dot == std::string::npos || (slash != std::string::npos && dot < slash)) return name;
    return name.substr(0, dot);
}

bool isPow2(int v) { return v > 0 && (v & (v - 1)) == 0; }

// Removes only what this tool creates in the work folder, then the folder itself if that left it
// empty: --work may point at a folder that holds other things.
void cleanWorkDir(const fs::path& dir) {
    std::error_code ec;
    fs::remove_all(dir / "blobs", ec);
    fs::remove_all(dir / "tmp_upscale", ec);
    fs::remove(dir / "state.txt", ec);
    fs::remove(dir / "state.txt.tmp", ec);
    fs::remove(dir / "upscaler.log", ec);
    fs::remove(dir, ec);
}

// --- resume state ------------------------------------------------------------------------------
// Append-only text file in the work folder. Finished outputs are kept as numbered blobs (never under
// archive names: those can collide on case-insensitive file systems and are not always valid paths).
class State {
public:
    struct Entry {
        int id = 0;
        uint64_t size = 0, sig = 0;
        std::string method;          // ai / builtin / cpu: which path produced the file
        std::string outSha, srcSha;  // SHA-256 of the output bytes and of the source texture bytes
    };

    bool open(const fs::path& workDir, bool resume, std::string& err) {
        dir_ = workDir;
        std::error_code ec;
        if (!resume) cleanWorkDir(dir_);
        fs::create_directories(dir_ / "blobs", ec);
        const fs::path file = dir_ / "state.txt";
        std::vector<uint8_t> data;
        bool valid = false;
        if (readFile(file, data)) {
            const std::string text(data.begin(), data.end());
            size_t pos = 0;
            bool first = true;
            while (pos < text.size()) {
                size_t nl = text.find('\n', pos);
                if (nl == std::string::npos) break;  // a line without newline is a torn write: ignore it
                const std::string line = text.substr(pos, nl - pos);
                pos = nl + 1;
                if (first) {
                    first = false;
                    valid = line == kStateMagic;
                    if (!valid) break;
                    continue;
                }
                std::vector<std::string> f;
                size_t p = 0;
                for (;;) {
                    const size_t t = line.find('\t', p);
                    f.push_back(line.substr(p, t == std::string::npos ? std::string::npos : t - p));
                    if (t == std::string::npos) break;
                    p = t + 1;
                }
                if (f[0] == "F" && f.size() == 9) {
                    Entry e;
                    e.id = std::atoi(f[2].c_str());
                    e.size = std::strtoull(f[3].c_str(), nullptr, 10);
                    e.sig = std::strtoull(f[4].c_str(), nullptr, 16);
                    e.method = f[5];
                    e.outSha = f[6];
                    e.srcSha = f[7];
                    files_[f[1] + "|" + lower(f[8])] = e;
                    nextId_ = std::max(nextId_, e.id + 1);
                } else if (f[0] == "P" && f.size() == 3) {
                    packed_[f[1]] = std::strtoull(f[2].c_str(), nullptr, 16);
                }
            }
        }
        if (!valid) {
            fs::remove_all(dir_ / "blobs", ec);
            fs::create_directories(dir_ / "blobs", ec);
            files_.clear();
            packed_.clear();
            nextId_ = 0;
            const std::string head = std::string(kStateMagic) + "\n";
            if (!writeFileAtomic(file, head.data(), head.size())) {
                err = "cannot write " + pathToUtf8(file);
                return false;
            }
        }
        f_ = openFile(file, "ab");
        if (!f_) {
            err = "cannot append to " + pathToUtf8(file);
            return false;
        }
        return true;
    }

    ~State() {
        if (f_) std::fclose(f_);
    }

    fs::path blob(int id) const { return dir_ / "blobs" / (std::to_string(id) + ".dat"); }

    const Entry* find(const std::string& group, const std::string& name) const {
        const auto it = files_.find(group + "|" + lower(name));
        return it == files_.end() ? nullptr : &it->second;
    }

    bool hasBlob(const Job& j, const std::string& method) const {
        const Entry* e = find(j.group, j.outName);
        if (!e || e->sig != j.sig || (j.kind == Kind::Upscale && e->method != method)) return false;
        std::error_code ec;
        return fs::file_size(blob(e->id), ec) == e->size && !ec;
    }

    bool isPacked(const std::string& group, uint64_t hash) const {
        const auto it = packed_.find(group);
        return it != packed_.end() && it->second == hash;
    }

    // Thread safe. Returns false when the blob could not be written (disk full).
    bool add(const Job& j, const std::vector<uint8_t>& data, const std::string& method, const std::string& srcSha) {
        int id;
        {
            GX_LOCK();
            id = nextId_++;
        }
        if (!writeFileAtomic(blob(id), data.data(), data.size())) return false;
        GX_LOCK();
        Entry e;
        e.id = id;
        e.size = data.size();
        e.sig = j.sig;
        e.method = method;
        e.outSha = sha256Hex(data.data(), data.size());
        e.srcSha = srcSha;
        files_[j.group + "|" + lower(j.outName)] = e;
        std::fprintf(f_, "F\t%s\t%d\t%llu\t%llx\t%s\t%s\t%s\t%s\n", j.group.c_str(), id, static_cast<unsigned long long>(e.size),
                     static_cast<unsigned long long>(e.sig), method.c_str(), e.outSha.c_str(), e.srcSha.c_str(), j.outName.c_str());
        std::fflush(f_);
        return true;
    }

    void markPacked(const std::string& group, uint64_t hash) {
        packed_[group] = hash;
        std::fprintf(f_, "P\t%s\t%llx\n", group.c_str(), static_cast<unsigned long long>(hash));
        std::fflush(f_);
    }

    void dropBlobs(const std::string& group) {
        std::error_code ec;
        for (auto& kv : files_)
            if (startsWith(kv.first, (group + "|").c_str())) fs::remove(blob(kv.second.id), ec);
    }

    void close() {
        if (f_) std::fclose(f_);
        f_ = nullptr;
    }

private:
    fs::path dir_;
    std::map<std::string, Entry> files_;
    std::map<std::string, uint64_t> packed_;
    int nextId_ = 0;
    FILE* f_ = nullptr;
};

// --- plan --------------------------------------------------------------------------------------
// Scale factor of a preset for one texture (0 = leave the original).
//   full:     everything 4x (what hdassets.py does), terrain included
//   balanced: units (vehicles, infantry) 4x; buildings, props and roads 2x; terrain untouched
//   fast:     units 4x only
double presetScale(const std::string& quality, const TexRow& r) {
    const bool unit = r.category == "model" && (r.cls == "vehicle" || r.cls == "infantry");
    if (quality == "full") return 4.0;
    if (unit) return 4.0;
    if (quality == "balanced") return r.category == "terrain" ? 0.0 : 2.0;
    return 0.0;
}

bool inOnly(const std::string& only, const TexRow& r) {
    if (only == "all") return true;
    const bool unit = r.cls == "vehicle" || r.cls == "infantry";
    const bool modelLike = r.category == "model" || r.category == "code";
    if (only == "units") return modelLike && unit;
    return !(modelLike && unit) && r.category != "terrain" && r.category != "water" && r.category != "fx";  // buildings
}

uint64_t jobSig(const Job& j) {
    std::string s = std::to_string(static_cast<int>(j.kind)) + "|" + j.row->archive + "|" + std::to_string(j.row->entry.offset) + "|" +
                    std::to_string(j.row->entry.size) + "|" + std::to_string(j.ow) + "x" + std::to_string(j.oh) + "|" + j.format + "|" +
                    kVersion;
    if (j.day) s += "|" + j.day->archive + "|" + std::to_string(j.day->entry.offset);
    return fnv1a(s);
}

std::vector<Job> buildJobs(const Inventory& inv, const Options& opt, const std::set<std::string>& groups,
                           const std::set<std::string>& listed) {
    std::vector<Job> jobs;
    std::map<std::string, const TexRow*> byBase;  // day variants of night textures
    for (const TexRow& r : inv.rows)
        if (r.category == "model" || r.category == "code") byBase[r.base] = &r;

    auto selected = [&](const TexRow& r) { return inOnly(opt.only, r) && (listed.empty() || listed.count(r.base)); };

    for (int pass = 0; pass < 2; ++pass) {
        const Kind kind = pass == 0 ? Kind::Normal : Kind::Rma;
        const std::string group = pass == 0 ? "normals" : "rma";
        if (!groups.count(group)) continue;
        const int cap = pass == 0 ? kNormalMaxDim : kRmaMaxDim;
        for (const TexRow& r : inv.rows) {
            if (!wantsSidecar(r) || !selected(r)) continue;
            const int w = r.header.w, h = r.header.h;
            if (w < 8 || h < 8 || !isPow2(w) || !isPow2(h)) continue;
            Job j;
            j.kind = kind;
            j.row = &r;
            j.group = group;
            j.outName = stripExt(r.relpath) + (pass == 0 ? "_nrm.dds" : "_rma.dds");
            j.format = "DXT1";
            j.ow = w;
            j.oh = h;
            if (std::max(w, h) > cap) {
                const double f = static_cast<double>(cap) / std::max(w, h);
                j.ow = std::max(4, static_cast<int>(w * f));
                j.oh = std::max(4, static_cast<int>(h * f));
            }
            // night variant "<name>_<flags with n>": the day texture of the same size is the source
            const size_t us = r.base.find_last_of('_');
            if (us != std::string::npos && us + 1 < r.base.size()) {
                std::string flags = r.base.substr(us + 1);
                const bool letters = std::all_of(flags.begin(), flags.end(), [](char c) { return c >= 'a' && c <= 'z'; });
                const size_t npos = flags.find('n');
                if (letters && npos != std::string::npos) {
                    flags.erase(npos, 1);
                    const auto it = byBase.find(r.base.substr(0, us) + (flags.empty() ? "" : "_" + flags));
                    if (it != byBase.end() && it->second->header.w == w && it->second->header.h == h) j.day = it->second;
                }
            }
            j.srcMpx = w * static_cast<double>(h) / 1e6;
            j.bytes = ddsBytes(j.ow, j.oh, false);
            j.sig = jobSig(j);
            jobs.push_back(j);
        }
    }

    for (const TexRow& r : inv.rows) {
        if (r.refAction != "process" || !groups.count(r.refGroup) || !selected(r)) continue;
        if (r.alpha == "error" || r.header.w <= 0 || r.header.h <= 0) continue;
        if (r.category == "terrain" && r.ext != ".tga") continue;  // WorldHeightMap only reads TGA
        const double scale = presetScale(opt.quality, r);
        if (scale <= 0.0) continue;
        Job j;
        j.kind = Kind::Upscale;
        j.row = &r;
        j.group = r.refGroup;
        if (!planSize(r, scale, categoryCap(r.category, 2048), j.ow, j.oh)) continue;
        if (r.category == "terrain") {
            j.outName = r.relpath;
            j.format = r.refOutFormat;
            j.bytes = 18 + static_cast<uint64_t>(j.ow) * j.oh * (j.format == "TGA32" ? 4 : 3) + 26;
        } else {
            j.outName = stripExt(r.relpath) + ".dds";
            j.format = r.refOutFormat;
            j.bytes = ddsBytes(j.ow, j.oh, j.format == "DXT5");
        }
        const int pad = (r.category == "terrain" || r.category == "road") ? 2 * kWrapPad : 0;
        j.srcMpx = (r.header.w + pad) * static_cast<double>(r.header.h + pad) / 1e6;
        j.sig = jobSig(j);
        jobs.push_back(j);
    }
    if (opt.limit > 0 && jobs.size() > static_cast<size_t>(opt.limit)) jobs.resize(static_cast<size_t>(opt.limit));
    return jobs;
}

// --- progress ----------------------------------------------------------------------------------
struct Progress {
    size_t done = 0, total = 0, failed = 0;
    double aiMpxLeft = 0, sideMpxLeft = 0;
    double aiRate = kAiSecondsPerMpx, sideRate = kSidecarCpuSecondsPerMpx;
    double aiSeconds = 0, aiMpxDone = 0, upStart = 0, sideStart = 0, sideMpxDone = 0;

    void tick(const Job& j, bool ok) {
        GX_LOCK();
        ++done;
        if (!ok) ++failed;
        if (j.kind == Kind::Upscale) {
            aiMpxLeft = std::max(0.0, aiMpxLeft - j.srcMpx);
        } else {
            sideMpxLeft = std::max(0.0, sideMpxLeft - j.srcMpx);
            sideMpxDone += j.srcMpx;
            const double el = nowSeconds() - sideStart;
            if (sideMpxDone > 2.0 && el > 1.0) sideRate = el / sideMpxDone;
        }
        const double eta = aiMpxLeft * aiRate + sideMpxLeft * sideRate;
        std::printf("PROGRESS %zu %zu %.0f %s\n", done, total, eta, asciiSafe(j.outName).c_str());
        std::fflush(stdout);
    }
};

// Debug aid (GXREMASTER_DUMP_DIR=<folder>): writes every result before DXT compression as an RGB PNG,
// to compare the image maths with hdassets.py without the compressor's noise.
void debugDump(const Job& j, const Image& img) {
    static const char* const dir = std::getenv("GXREMASTER_DUMP_DIR");
    if (!dir || !*dir) return;
    std::string name = j.outName.substr(j.outName.find_last_of('/') + 1);
    std::vector<uint8_t> png;
    if (encodePngRgb(img, png)) writeFileAtomic(pathFromUtf8(dir) / pathFromUtf8(stripExt(name) + ".png"), png.data(), png.size());
}

// --- sidecars ----------------------------------------------------------------------------------
// 0 = ok, 1 = the texture could not be decoded, 2 = the result could not be written.
int runSidecar(const Inventory& inv, const Job& j, State& state) {
    Image albedo, day;
    std::vector<uint8_t> srcBytes;
    if (!readTexture(inv, *j.row, srcBytes) || !decodeTextureData(*j.row, srcBytes, albedo)) return 1;
    const bool haveDay = j.day && decodeTexture(inv, *j.day, day);
    const Image map = j.kind == Kind::Normal ? makeNormalMap(albedo, haveDay ? &day : nullptr)
                                             : makeRmaMap(albedo, haveDay ? &day : nullptr, textureClass(j.row->base));
    debugDump(j, map);
    std::vector<uint8_t> dds;
    encodeDds(map, false, dds);
    return state.add(j, dds, "cpu", sha256Hex(srcBytes.data(), srcBytes.size())) ? 0 : 2;
}

// --- upscaler ----------------------------------------------------------------------------------
struct Upscaler {
    fs::path exe, models, tmp, log;
    bool ai = false;

    void cleanTmp() const {
        std::error_code ec;
        fs::remove_all(tmp, ec);
        fs::create_directories(tmp / "in", ec);
        fs::create_directories(tmp / "out", ec);
    }

    int run() const {
        return runProcess(exe, {"-i", pathToUtf8(tmp / "in"), "-o", pathToUtf8(tmp / "out"), "-n", kModel, "-s", "4", "-m",
                                pathToUtf8(models), "-f", "png"},
                          log);
    }

    static std::string ident(int i) {
        char buf[16];
        std::snprintf(buf, sizeof(buf), "%05d", i);
        return buf;
    }

    // Runs the upscaler on `count` synthetic size x size images. Returns seconds per megapixel, or
    // a negative value when it does not work on this machine (no Vulkan GPU, missing model, ...).
    double probe(int count, int size) const {
        cleanTmp();
        Image img;
        img.alloc(size, size);
        uint32_t seed = 12345;
        for (size_t i = 0; i < img.px.size(); ++i) {
            seed = seed * 1664525u + 1013904223u;
            const size_t x = (i / 4) % static_cast<size_t>(size), y = (i / 4) / static_cast<size_t>(size);
            img.px[i] = static_cast<uint8_t>(((x / 8 + y / 8) % 2 ? 150 : 90) + (seed >> 27));
        }
        std::vector<uint8_t> png;
        encodePngRgb(img, png);
        for (int i = 0; i < count; ++i) writeFileAtomic(tmp / "in" / (ident(i) + ".png"), png.data(), png.size());
        const double t0 = nowSeconds();
        const int rc = run();
        const double dt = nowSeconds() - t0;
        bool ok = rc == 0;
        for (int i = 0; ok && i < count; ++i) {
            std::vector<uint8_t> data;
            Image out;
            ok = readFile(tmp / "out" / (ident(i) + ".png"), data) && decodePng(data.data(), data.size(), out) && out.w == size * 4 &&
                 out.h == size * 4;
        }
        cleanTmp();
        return ok ? dt / (count * size * static_cast<double>(size) / 1e6) : -1.0;
    }
};

struct UpscaleStats {
    size_t ai = 0, builtin = 0;
    size_t gateFallback = 0;  // AI result rejected by the quality gate, redone with the built-in resampler
    size_t gateDropped = 0;   // rejected on both paths: not packed
};

void runUpscales(const Inventory& inv, std::vector<Job*>& pending, Upscaler& up, State& state, Progress& prog, int jobs,
                 UpscaleStats& stats, bool& diskFull) {
    size_t pos = 0;
    prog.upStart = nowSeconds();
    prog.aiMpxDone = 0;
    while (pos < pending.size() && !diskFull) {
        // one upscaler invocation: bounded temp disk (<= ~3 source Mpx -> <= ~48 output Mpx of PNG)
        size_t end = pos;
        double mpx = 0.0;
        while (end < pending.size() && end - pos < 48 && (end == pos || mpx + pending[end]->srcMpx <= 3.0)) mpx += pending[end++]->srcMpx;
        const int n = static_cast<int>(end - pos);
        // The blend holds ~32 bytes per output texel (a 1024 px source is ~540 MB): few jobs, and one
        // at a time for the largest textures in a 32-bit process.
        double largest = 0.0;
        for (size_t i = pos; i < end; ++i) largest = std::max(largest, pending[i]->srcMpx);
        const int postJobs = std::max(1, std::min(jobs, sizeof(void*) == 4 ? (largest > 0.4 ? 1 : 2) : 6));
        std::vector<Image> src(static_cast<size_t>(n));
        std::vector<char> ok(static_cast<size_t>(n), 0);
        std::vector<std::string> srcSha(static_cast<size_t>(n));
        up.cleanTmp();
        parallelFor(n, jobs, [&](int i) {
            const Job& j = *pending[pos + static_cast<size_t>(i)];
            Image& img = src[static_cast<size_t>(i)];
            std::vector<uint8_t> srcBytes;
            if (!readTexture(inv, *j.row, srcBytes) || !decodeTextureData(*j.row, srcBytes, img)) return;
            srcSha[static_cast<size_t>(i)] = sha256Hex(srcBytes.data(), srcBytes.size());
            if (j.row->alpha == "binary" || j.row->alpha == "smooth") bleedRgb(img);
            if (j.row->category == "terrain" || j.row->category == "road") img = wrapPad(img, kWrapPad);
            ok[static_cast<size_t>(i)] = 1;
            if (!up.ai) return;
            std::vector<uint8_t> png;
            if (!encodePngRgb(img, png) || !writeFileAtomic(up.tmp / "in" / (Upscaler::ident(i) + ".png"), png.data(), png.size()))
                ok[static_cast<size_t>(i)] = 2;  // decoded, but no upscaler input
        });
        bool aiChunk = up.ai;
        if (aiChunk) {
            const double t0 = nowSeconds();
            const int rc = up.run();
            const double dt = nowSeconds() - t0;
            if (rc != 0) say("WARN", "upscaler exited with code " + std::to_string(rc) + " (see " + pathToUtf8(up.log) + ")");
            GX_LOCK();
            prog.aiSeconds += dt;
        }
        size_t aiOk = 0;
        parallelFor(n, postJobs, [&](int i) {
            const Job& j = *pending[pos + static_cast<size_t>(i)];
            bool good = false, usedAi = false;
            if (ok[static_cast<size_t>(i)]) {
                const Image& s = src[static_cast<size_t>(i)];
                Image up4;
                if (aiChunk && ok[static_cast<size_t>(i)] == 1) {
                    std::vector<uint8_t> data;
                    usedAi = readFile(up.tmp / "out" / (Upscaler::ident(i) + ".png"), data) && decodePng(data.data(), data.size(), up4) &&
                             up4.w == s.w * 4 && up4.h == s.h * 4;
                }
                const bool wrapped = j.row->category == "terrain" || j.row->category == "road";
                const Image plain = wrapped ? cropImage(s, kWrapPad, kWrapPad, s.w - 2 * kWrapPad, s.h - 2 * kWrapPad) : s;
                // Quality gate: the raw AI output (loose: the model legitimately changes contrast), then the
                // finished texture (tight). A rejected AI result is redone with the built-in resampler; a
                // texture that still fails is left out of the pack (the game keeps the original).
                std::string why;
                Image fin;
                bool pass = false;
                if (usedAi) {
                    pass = qualityGate(s, up4, "none", kGateRaw, why);
                    if (pass) {
                        fin = finishUpscale(s, up4, wrapped, j.row->alpha, j.ow, j.oh);
                        pass = qualityGate(plain, fin, j.row->alpha, kGateFinal, why);
                    }
                    if (!pass) {
                        say("WARN", "AI result rejected (" + why + "), using the built-in resampler: " + asciiSafe(j.row->relpath));
                        usedAi = false;
                        GX_LOCK();
                        ++stats.gateFallback;
                    }
                }
                if (!pass) {
                    up4 = builtinUpscale4x(s);
                    fin = finishUpscale(s, up4, wrapped, j.row->alpha, j.ow, j.oh);
                    pass = qualityGate(plain, fin, j.row->alpha, kGateFinal, why);
                }
                if (!pass) {
                    say("WARN", "result rejected (" + why + "), keeping the original: " + asciiSafe(j.row->relpath));
                    GX_LOCK();
                    ++stats.gateDropped;
                } else {
                    debugDump(j, fin);
                    std::vector<uint8_t> blob;
                    if (j.row->category == "terrain")
                        encodeTga(fin, j.format == "TGA32", j.row->header.tgaTopDown, blob);
                    else
                        encodeDds(fin, j.format == "DXT5", blob);
                    good = state.add(j, blob, usedAi ? "ai" : "builtin", srcSha[static_cast<size_t>(i)]);
                    if (!good) {
                        GX_LOCK();
                        diskFull = true;
                    }
                }
                src[static_cast<size_t>(i)] = Image();
            }
            {
                GX_LOCK();
                if (good && usedAi) {
                    ++stats.ai;
                    ++aiOk;
                } else if (good) {
                    ++stats.builtin;
                }
            }
            if (!ok[static_cast<size_t>(i)]) say("WARN", "could not decode " + asciiSafe(j.row->relpath));
            prog.tick(j, good);
        });
        if (aiChunk && aiOk == 0) {
            say("WARN", "the AI upscaler produced no output: continuing with the built-in resampler");
            up.ai = false;
            GX_LOCK();
            prog.aiRate = kBuiltinSecondsPerMpx;
            prog.upStart = nowSeconds();
            prog.aiMpxDone = -mpx;
        }
        pos = end;
        {
            GX_LOCK();
            prog.aiMpxDone += mpx;
            if (prog.aiMpxDone > 0.5) prog.aiRate = (nowSeconds() - prog.upStart) / prog.aiMpxDone;
        }
    }
    std::error_code ec;
    fs::remove_all(up.tmp, ec);
}

// --- pack --------------------------------------------------------------------------------------
uint64_t groupHash(const std::vector<Job>& jobs, const std::string& group, const std::string& method) {
    std::vector<std::string> parts;
    for (const Job& j : jobs)
        if (j.group == group) parts.push_back(lower(j.outName) + ":" + std::to_string(j.sig));
    std::sort(parts.begin(), parts.end());
    uint64_t h = fnv1a(method);
    for (const std::string& p : parts) h = fnv1a(p, h);
    return h;
}

void removeOldBigs(const fs::path& outDir, const std::string& stem) {
    std::error_code ec;
    for (fs::directory_iterator it(outDir, ec), end; !ec && it != end; it.increment(ec)) {
        const std::string name = lower(pathToUtf8(it->path().filename()));
        if (name == stem + ".big" || (startsWith(name, (stem + "_").c_str()) && endsWith(name, ".big") &&
                                      name.find_first_not_of("0123456789", stem.size() + 1) == name.size() - 4))
            fs::remove(it->path(), ec);
    }
}

bool packGroup(const std::vector<Job>& jobs, const std::string& group, const std::string& method, State& state, const fs::path& outDir,
               bool keepWork, uint64_t& bytesOut, size_t& filesOut) {
    std::vector<BigInput> files;
    std::vector<std::pair<std::string, std::string>> manifest;  // sort key, line
    for (const Job& j : jobs) {
        if (j.group != group) continue;
        const State::Entry* e = state.find(group, j.outName);
        if (!e || e->sig != j.sig) continue;  // failed textures simply keep the original
        BigInput in;
        in.name = j.outName;
        in.file = state.blob(e->id);
        in.size = e->size;
        files.push_back(in);
        manifest.emplace_back(lower(j.outName), j.outName + "\t" + std::to_string(e->size) + "\t" + e->outSha + "\t" + e->method + "\t" +
                                                    j.row->archive + "\t" + j.row->relpath + "\t" + std::to_string(j.row->entry.size) +
                                                    "\t" + e->srcSha + "\n");
    }
    const std::string stem = "generalsx_hd_" + group;
    if (files.empty()) return true;
    removeOldBigs(outDir, stem);
    std::string err;
    // GXREMASTER_MAX_BIG_MB: test aid for the split into several archives.
    const char* const maxMb = std::getenv("GXREMASTER_MAX_BIG_MB");
    const uint64_t maxBytes = maxMb && std::atoi(maxMb) > 0 ? static_cast<uint64_t>(std::atoi(maxMb)) * 1000 * 1000 : kMaxBigBytes;
    const std::vector<fs::path> written = writeBig(outDir, stem, files, maxBytes, &err);
    if (written.empty()) {
        say("ERROR", "packing " + stem + ".big failed: " + err);
        return false;
    }
    std::error_code ec;
    for (const fs::path& p : written) {
        const uint64_t size = fs::file_size(p, ec);
        bytesOut += size;
        say("INFO", "wrote " + pathToUtf8(p.filename()) + " (" + std::to_string(size / 1000000) + " MB)");
    }
    filesOut += files.size();
    // Manifest beside the pack: no timestamps or machine data, sorted, so two runs can be compared.
    std::sort(manifest.begin(), manifest.end());
    std::string text = std::string("# gxremaster ") + kVersion + " manifest for " + stem + "\n";
    for (const fs::path& p : written) text += "# archive\t" + pathToUtf8(p.filename()) + "\t" + sha256HexFile(p) + "\n";
    text += "# output name\toutput bytes\toutput sha256\tpath (ai/builtin/cpu)\tsource archive\tsource name\tsource bytes\tsource sha256\n";
    for (const auto& m : manifest) text += m.second;
    writeFileAtomic(outDir / (stem + ".manifest.txt"), text.data(), text.size());
    state.markPacked(group, groupHash(jobs, group, method));
    if (!keepWork) state.dropBlobs(group);
    return true;
}

// --- command line ------------------------------------------------------------------------------
void usage() {
    std::printf(
        "gxremaster %s - remaster your own Zero Hour textures for GeneralsX Modern\n\n"
        "  gxremaster --game <folder> --out <folder> [options]\n\n"
        "  --game <folder>       game folder with the original .big archives (opened read-only)\n"
        "  --generals <folder>   base Generals archives, when they are not in <game>/ZH_Generals\n"
        "  --out <folder>        where generalsx_hd_*.big are written (the folder the mod runs from)\n"
        "  --upscaler <path>     realesrgan-ncnn-vulkan executable (models/ beside it, or --models <dir>);\n"
        "                        without it, or when it fails, a built-in Lanczos resampler is used\n"
        "  --quality <preset>    fast | balanced (default) | full\n"
        "                          fast      units 4x, everything else keeps its size\n"
        "                          balanced  units 4x, buildings / props / roads 2x\n"
        "                          full      everything 4x, terrain included\n"
        "  --only <set>          units | buildings | all (default)\n"
        "  --deterministic       never use the AI upscaler: the whole result is reproducible bit for bit\n"
        "  --resume              continue an interrupted run (finished textures are skipped)\n"
        "  --estimate            print texture count, megapixels, time and size estimates; do no work\n"
        "  --jobs <n>            worker threads (default: cores - 2)\n"
        "  --groups <list>       comma list of textures,terrain,normals,rma,water,fx (default: by preset)\n"
        "  --work <folder>       scratch folder (default: <out>/gxremaster_work); removed when finished\n"
        "  --keep-work           keep the scratch folder\n"
        "  --list <file>         only the texture base names listed in the file\n"
        "  --dump-classify <csv> write the classification table (for comparison with hdassets.py)\n"
        "  --in-place            allow --out to be the game folder itself\n"
        "  --no-space-check      do not stop when the disk looks too small\n\n"
        "Output lines: INFO / WARN / ERROR text, PROGRESS <done> <total> <eta_seconds> <name>,\n"
        "ESTIMATE key=value ..., SUMMARY key=value ...\n"
        "Exit codes: 0 ok, 1 failed, 2 bad arguments, 3 game files not found, 4 cannot write output.\n",
        kVersion);
}

bool parseArgs(const std::vector<std::string>& a, Options& o, std::string& err) {
    for (size_t i = 1; i < a.size(); ++i) {
        const std::string& k = a[i];
        auto value = [&](std::string& dst) {
            if (i + 1 >= a.size()) {
                err = "missing value for " + k;
                return false;
            }
            dst = a[++i];
            return true;
        };
        std::string num;
        if (k == "--game") { if (!value(o.game)) return false; }
        else if (k == "--generals") { if (!value(o.generals)) return false; }
        else if (k == "--out") { if (!value(o.out)) return false; }
        else if (k == "--upscaler") { if (!value(o.upscaler)) return false; }
        else if (k == "--models") { if (!value(o.models)) return false; }
        else if (k == "--work") { if (!value(o.work)) return false; }
        else if (k == "--quality") { if (!value(o.quality)) return false; }
        else if (k == "--only") { if (!value(o.only)) return false; }
        else if (k == "--list") { if (!value(o.list)) return false; }
        else if (k == "--groups") { if (!value(o.groups)) return false; }
        else if (k == "--dump-classify") { if (!value(o.dumpClassify)) return false; }
        else if (k == "--jobs") { if (!value(num)) return false; o.jobs = std::atoi(num.c_str()); }
        else if (k == "--limit") { if (!value(num)) return false; o.limit = std::atoi(num.c_str()); }
        else if (k == "--resume") o.resume = true;
        else if (k == "--estimate") o.estimate = true;
        else if (k == "--deterministic") o.deterministic = true;
        else if (k == "--keep-work") o.keepWork = true;
        else if (k == "--in-place") o.inPlace = true;
        else if (k == "--no-space-check") o.spaceCheck = false;
        else if (k == "--help" || k == "-h") { err = "help"; return false; }
        else { err = "unknown option " + k; return false; }
    }
    if (o.game.empty()) err = "--game is required";
    else if (o.out.empty() && o.dumpClassify.empty() && !o.estimate) err = "--out is required";
    else if (o.quality != "fast" && o.quality != "balanced" && o.quality != "full") err = "--quality must be fast, balanced or full";
    else if (o.only != "units" && o.only != "buildings" && o.only != "all") err = "--only must be units, buildings or all";
    return err.empty();
}

}  // namespace

int main(int argc, char** argv) {
    const std::vector<std::string> args = utf8Args(argc, argv);
    Options opt;
    std::string err;
    if (!parseArgs(args, opt, err)) {
        if (err == "help" || args.size() <= 1) {
            usage();
            return args.size() <= 1 ? kUsage : kOk;
        }
        std::fprintf(stderr, "ERROR %s (see --help)\n", err.c_str());
        return kUsage;
    }
    const int jobs = opt.jobs > 0 ? opt.jobs : defaultJobs();
    const fs::path gameDir = pathFromUtf8(opt.game);
    std::error_code ec;
    if (!fs::is_directory(gameDir, ec)) {
        std::fprintf(stderr, "ERROR game folder not found: %s\n", opt.game.c_str());
        return kNoGame;
    }

    // ---- inventory + classification
    const double tStart = nowSeconds();
    Inventory inv;
    if (!buildInventory(gameDir, opt.generals.empty() ? fs::path() : pathFromUtf8(opt.generals), jobs, inv, err)) {
        std::fprintf(stderr, "ERROR %s\n", err.c_str());
        return kNoGame;
    }
    for (const std::string& m : inv.missingArchives) say("INFO", "archive not present: " + m);
    say("INFO", std::to_string(inv.allTextureFiles) + " texture files, " + std::to_string(inv.rows.size()) + " effective, classified in " +
                    std::to_string(static_cast<int>(nowSeconds() - tStart)) + " s");
    if (!opt.dumpClassify.empty()) {
        dumpClassifyCsv(inv, pathFromUtf8(opt.dumpClassify));
        if (opt.out.empty() && !opt.estimate) return kOk;
    }

    // ---- plan
    std::set<std::string> groups;
    if (opt.groups.empty()) {
        groups = {"textures", "normals", "rma"};
        if (opt.quality == "full") groups.insert("terrain");
    } else {
        size_t p = 0;
        for (;;) {
            const size_t c = opt.groups.find(',', p);
            groups.insert(opt.groups.substr(p, c == std::string::npos ? std::string::npos : c - p));
            if (c == std::string::npos) break;
            p = c + 1;
        }
    }
    std::set<std::string> listed;
    if (!opt.list.empty()) {
        std::vector<uint8_t> data;
        if (!readFile(pathFromUtf8(opt.list), data)) {
            std::fprintf(stderr, "ERROR cannot read --list file\n");
            return kUsage;
        }
        std::string line;
        data.push_back('\n');
        for (uint8_t c : data) {
            if (c == '\n' || c == '\r') {
                while (!line.empty() && (line.back() == ' ' || line.back() == '\t')) line.pop_back();
                const size_t s = line.find_first_not_of(" \t");
                if (s != std::string::npos && line[s] != '#') {
                    line = lower(line.substr(s));
                    const size_t slash = line.find_last_of("/\\");
                    if (slash != std::string::npos) line = line.substr(slash + 1);
                    listed.insert(stripExt(line));
                }
                line.clear();
            } else {
                line.push_back(static_cast<char>(c));
            }
        }
        if (listed.empty()) listed.insert("\x01none");
    }
    std::vector<Job> jobList = buildJobs(inv, opt, groups, listed);

    size_t nUp = 0, nSide = 0;
    double upMpx = 0, sideMpx = 0, outMpx = 0;
    uint64_t bytes = 0;
    for (const Job& j : jobList) {
        bytes += j.bytes + j.outName.size() + 12;
        if (j.kind == Kind::Upscale) {
            ++nUp;
            upMpx += j.srcMpx;
            outMpx += j.ow * static_cast<double>(j.oh) / 1e6;
        } else {
            ++nSide;
            sideMpx += j.srcMpx;
        }
    }

    // ---- upscaler
    Upscaler up;
    fs::path outDir, workDir;
    if (!opt.out.empty()) {
        outDir = pathFromUtf8(opt.out);
        fs::create_directories(outDir, ec);
        if (!fs::is_directory(outDir, ec)) {
            std::fprintf(stderr, "ERROR cannot create the output folder: %s\n", opt.out.c_str());
            return kNoOutput;
        }
        if (!opt.inPlace && fs::equivalent(outDir, gameDir, ec)) {
            std::fprintf(stderr, "ERROR --out is the game folder; this tool never writes there (pass --in-place to allow it)\n");
            return kUsage;
        }
        workDir = opt.work.empty() ? outDir / "gxremaster_work" : pathFromUtf8(opt.work);
    } else {
        workDir = fs::temp_directory_path(ec) / "gxremaster_probe";
    }
    up.tmp = workDir / "tmp_upscale";
    up.log = workDir / "upscaler.log";
    double probeRate = -1.0;
    if (opt.deterministic && !opt.upscaler.empty()) say("INFO", "--deterministic: the AI upscaler is not used");
    if (!opt.upscaler.empty() && nUp > 0 && !opt.deterministic) {
        up.exe = pathFromUtf8(opt.upscaler);
        up.models = opt.models.empty() ? up.exe.parent_path() / "models" : pathFromUtf8(opt.models);
        if (!fs::is_regular_file(up.exe, ec) || !fs::is_regular_file(up.models / (std::string(kModel) + ".param"), ec)) {
            say("WARN", "upscaler or its models/" + std::string(kModel) + ".param not found: using the built-in resampler");
        } else {
            fs::create_directories(workDir, ec);
            // --estimate calibrates on eight 256 px images (about 10 s), a normal run only checks that it works.
            probeRate = opt.estimate ? up.probe(8, 256) : up.probe(1, 64);
            up.ai = probeRate > 0.0;
            if (!up.ai) say("WARN", "the AI upscaler does not run on this machine (no Vulkan GPU?): using the built-in resampler");
            if (opt.out.empty()) cleanWorkDir(workDir);
        }
    }
    const std::string method = up.ai ? "ai" : "builtin";
    // The probe's start-up cost stands in for the blend and encode time of a real run.
    const double aiRate = up.ai ? (opt.estimate && probeRate > 0 ? probeRate : kAiSecondsPerMpx) : kBuiltinSecondsPerMpx;

    if (opt.estimate) {
        const double seconds = upMpx * aiRate + sideMpx * kSidecarCpuSecondsPerMpx / std::max(1, jobs) + 10.0;
        std::printf("ESTIMATE items=%zu upscale_textures=%zu sidecar_maps=%zu source_megapixels=%.1f output_megapixels=%.1f "
                    "seconds=%.0f bytes=%llu upscaler=%s quality=%s only=%s\n",
                    jobList.size(), nUp, nSide, upMpx, outMpx, seconds, static_cast<unsigned long long>(bytes), method.c_str(),
                    opt.quality.c_str(), opt.only.c_str());
        return kOk;
    }
    if (jobList.empty()) {
        say("INFO", "nothing to do for this selection");
        std::printf("SUMMARY status=ok items=0 failed=0 upscaler=%s bytes=0 seconds=0\n", method.c_str());
        return kOk;
    }

    // ---- resume state
    State state;
    if (!state.open(workDir, opt.resume, err)) {
        std::fprintf(stderr, "ERROR %s\n", err.c_str());
        return kNoOutput;
    }
    std::vector<std::string> groupOrder = {"normals", "rma", "textures", "terrain", "water", "fx"};
    std::map<std::string, bool> groupPacked;
    for (const std::string& g : groupOrder) {
        const std::string m = (g == "normals" || g == "rma") ? "cpu" : method;
        std::error_code e2;
        groupPacked[g] = state.isPacked(g, groupHash(jobList, g, m)) && fs::exists(outDir / ("generalsx_hd_" + g + ".big"), e2);
    }
    Progress prog;
    prog.total = jobList.size();
    prog.aiRate = aiRate;
    prog.sideRate = kSidecarCpuSecondsPerMpx / std::max(1, jobs);
    uint64_t pendingBytes = 0, largestGroup = 0;
    std::map<std::string, uint64_t> groupBytes;
    for (Job& j : jobList) {
        j.done = groupPacked[j.group] || state.hasBlob(j, method);
        groupBytes[j.group] += j.bytes;
        if (j.done) {
            ++prog.done;
            continue;
        }
        pendingBytes += j.bytes;
        if (j.kind == Kind::Upscale) prog.aiMpxLeft += j.srcMpx;
        else prog.sideMpxLeft += j.srcMpx;
    }
    for (const auto& kv : groupBytes) largestGroup = std::max(largestGroup, kv.second);
    if (prog.done) say("INFO", "resuming: " + std::to_string(prog.done) + " of " + std::to_string(prog.total) + " already finished");
    if (opt.spaceCheck) {
        const fs::space_info si = fs::space(outDir, ec);
        const uint64_t need = pendingBytes + largestGroup + 200ull * 1000 * 1000;
        if (!ec && si.available < need) {
            std::fprintf(stderr, "ERROR not enough free disk space in the output folder: %llu MB needed, %llu MB free\n",
                         static_cast<unsigned long long>(need / 1000000), static_cast<unsigned long long>(si.available / 1000000));
            return kNoOutput;
        }
    }
    say("INFO", "quality=" + opt.quality + " only=" + opt.only + " upscaler=" + method + " jobs=" + std::to_string(jobs) + ": " +
                    std::to_string(nUp) + " textures to upscale (" + std::to_string(static_cast<int>(upMpx)) + " Mpx), " +
                    std::to_string(nSide) + " normal / material maps");

    // ---- work
    const double tWork = nowSeconds();
    bool diskFull = false, packOk = true, mixed = false;
    uint64_t bytesOut = 0;
    size_t filesOut = 0;
    UpscaleStats stats;
    for (const std::string& g : groupOrder) {
        if (groupPacked[g] || diskFull) continue;
        std::vector<Job*> pending;
        bool any = false;
        for (Job& j : jobList) {
            if (j.group != g) continue;
            any = true;
            if (!j.done) pending.push_back(&j);
        }
        if (!any) continue;
        if (g == "normals" || g == "rma") {
            prog.sideStart = nowSeconds();
            prog.sideMpxDone = 0;
            parallelFor(static_cast<int>(pending.size()), jobs, [&](int i) {
                const Job& j = *pending[static_cast<size_t>(i)];
                if (diskFull) return;
                const int rc = runSidecar(inv, j, state);
                if (rc == 2) {
                    GX_LOCK();
                    diskFull = true;
                } else if (rc == 1) {
                    say("WARN", "could not process " + asciiSafe(j.outName));
                }
                prog.tick(j, rc == 0);
            });
        } else {
            runUpscales(inv, pending, up, state, prog, jobs, stats, diskFull);
        }
        if (diskFull) break;
        // The AI upscaler died half way: the archive is still written (every texture has a result), but
        // the finished pieces are kept so that a later --resume only redoes the built-in ones.
        const bool sidecar = g == "normals" || g == "rma";
        mixed = mixed || (!sidecar && method == "ai" && !up.ai);
        const std::string m = sidecar ? "cpu" : (mixed ? "mixed" : method);
        if (!packGroup(jobList, g, m, state, outDir, opt.keepWork || mixed, bytesOut, filesOut)) {
            packOk = false;
            break;
        }
    }
    state.close();
    const double seconds = nowSeconds() - tWork;
    if (diskFull) {
        std::fprintf(stderr, "ERROR writing failed (disk full?). Free some space and run again with --resume.\n");
        std::printf("SUMMARY status=failed reason=write items=%zu failed=%zu seconds=%.0f\n", prog.done, prog.failed, seconds);
        return kNoOutput;
    }
    if (!packOk) {
        std::printf("SUMMARY status=failed reason=pack items=%zu failed=%zu seconds=%.0f\n", prog.done, prog.failed, seconds);
        return kNoOutput;
    }
    if (!opt.keepWork && !mixed) cleanWorkDir(workDir);
    const char* used = stats.ai && stats.builtin ? "mixed" : (stats.ai ? "ai" : (stats.builtin ? "builtin" : method.c_str()));
    std::printf("SUMMARY status=ok items=%zu failed=%zu upscaled_ai=%zu upscaled_builtin=%zu upscaler=%s files=%zu bytes=%llu "
                "seconds=%.0f upscaler_seconds=%.0f gate_fallback=%zu gate_rejected=%zu\n",
                prog.total, prog.failed, stats.ai, stats.builtin, used, filesOut, static_cast<unsigned long long>(bytesOut), seconds,
                prog.aiSeconds, stats.gateFallback, stats.gateDropped);
    if (!stats.ai && stats.builtin)
        say("INFO", "textures were upscaled with the built-in resampler (no AI upscaler available): sharper, but not AI quality");
    return prog.failed ? kFailed : kOk;
}
