// GeneralsX @feature dhaap 27/12/2026 gxremaster: portable helpers (paths, files, processes, threads).
#pragma once

#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace gx {

// --- strings -----------------------------------------------------------------------------------
std::string lower(std::string s);
bool startsWith(const std::string& s, const char* prefix);
bool endsWith(const std::string& s, const char* suffix);
// Archive names are latin1 bytes; this makes them printable on any console.
std::string asciiSafe(const std::string& s);
uint64_t fnv1a(const void* data, size_t n, uint64_t seed = 1469598103934665603ULL);
uint64_t fnv1a(const std::string& s, uint64_t seed = 1469598103934665603ULL);
// SHA-256 as 64 lower-case hex digits (of a buffer / of a whole file; empty string if unreadable).
std::string sha256Hex(const void* data, size_t n);
std::string sha256HexFile(const fs::path& p);

// --- paths (all std::string paths in this tool are UTF-8) ----------------------------------------
fs::path pathFromUtf8(const std::string& s);
std::string pathToUtf8(const fs::path& p);
// Finds dir/rel ignoring case of every component (Linux game folders keep the Windows names).
// Returns an empty path when nothing matches.
fs::path findNoCase(const fs::path& dir, const std::string& rel);
// Command line as UTF-8 (uses the wide command line on Windows).
std::vector<std::string> utf8Args(int argc, char** argv);

// --- files -------------------------------------------------------------------------------------
FILE* openFile(const fs::path& p, const char* mode);
bool seekFile(FILE* f, uint64_t off);
bool readFile(const fs::path& p, std::vector<uint8_t>& out);
// Writes to "<p>.tmp" and renames, so a crash never leaves a half written file under the final name.
bool writeFileAtomic(const fs::path& p, const void* data, size_t n);

// --- processes ---------------------------------------------------------------------------------
// Runs exe with args (UTF-8), stdout+stderr appended to logFile. Returns the exit code, or -1 when
// the process could not be started / was killed by a signal.
int runProcess(const fs::path& exe, const std::vector<std::string>& args, const fs::path& logFile);

// --- threads -----------------------------------------------------------------------------------
int defaultJobs();
// Calls fn(i) for i in [0, n) on up to `jobs` threads (inline when jobs <= 1).
void parallelFor(int n, int jobs, const std::function<void(int)>& fn);

double nowSeconds();

}  // namespace gx
