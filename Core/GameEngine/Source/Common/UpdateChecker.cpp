/*
**	Command & Conquer Generals Zero Hour(tm)
**	Copyright 2025 Electronic Arts Inc.
**
**	This program is free software: you can redistribute it and/or modify
**	it under the terms of the GNU General Public License as published by
**	the Free Software Foundation, either version 3 of the License, or
**	(at your option) any later version.
**
**	This program is distributed in the hope that it will be useful,
**	but WITHOUT ANY WARRANTY; without even the implied warranty of
**	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
**	GNU General Public License for more details.
**
**	You should have received a copy of the GNU General Public License
**	along with this program.  If not, see <http://www.gnu.org/licenses/>.
*/

// FILE: UpdateChecker.cpp ////////////////////////////////////////////////
// GeneralsX @feature BenderAI 21/04/2026 Non-blocking update checker via
// GitHub Releases API. Only active for builds with SAGE_UPDATE_CHECK.
// GeneralsX @feature dhaap 27/12/2026 Repointed to the GeneralsX Modern repository; numeric version comparison with
// the built-in mod version instead of commit dates; release list for the Versions window.

#ifdef SAGE_UPDATE_CHECK

#include "Common/UpdateChecker.h"
#include "Common/GeneralsXModernVersion.h"
#include "Common/GlobalData.h"

#include <SDL3/SDL.h>
#include <curl/curl.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <algorithm>
#include <string>

// ---------------------------------------------------------------------------
// File-static implementation state (not exposed in the header to avoid
// leaking SDL3 includes to every consumer of UpdateChecker.h)
// ---------------------------------------------------------------------------
static SDL_Thread*   s_thread    = nullptr;
// s_done defaults to 1 ("already done / not started") so poll() returns
// false immediately on early-return paths in start() that never launch a
// thread. It is reset to 0 just before the thread is created.
static SDL_AtomicInt s_done      = {1};
static SDL_AtomicInt s_hasUpdate = {0};
static char          s_latestTag[128] = {0};

// release list (Versions window)
enum { MAX_RELEASES = 64 };
static SDL_AtomicInt              s_listState = {UpdateChecker::LIST_IDLE};
static UpdateChecker::ReleaseInfo s_releases[MAX_RELEASES];
static int                        s_releaseCount = 0;
static bool                       s_curlReady = false;

const char* UpdateChecker::getReleasesUrl()
{
    return GENERALSX_MODERN_LATEST_URL;
}

const char* UpdateChecker::getAllReleasesUrl()
{
    return GENERALSX_MODERN_RELEASES_URL;
}

const char* UpdateChecker::getInstalledVersion()
{
    return GENERALSX_MODERN_VERSION;
}

void UpdateChecker::openUrl(const char* url)
{
    if (!url || !url[0])
        return;
    const char* dev = SDL_getenv("GX_DEV");
    const bool logOnly = dev && dev[0] == '1' && SDL_getenv("GX_NO_BROWSER") != nullptr;
    fprintf(stderr, "[UpdateChecker] open %s%s\n", url, logOnly ? " (GX_NO_BROWSER: not opened)" : "");
    fflush(stderr);
    if (!logOnly)
        SDL_OpenURL(url);
}

// ---------------------------------------------------------------------------
// "v1.10.0" / "1.10" -> up to four numbers; anything after them (e.g. "-beta") is ignored
// ---------------------------------------------------------------------------
static void parseVersion(const char* s, long out[4])
{
    out[0] = out[1] = out[2] = out[3] = 0;
    if (!s)
        return;
    if (*s == 'v' || *s == 'V')
        ++s;
    for (int i = 0; i < 4; ++i)
    {
        if (*s < '0' || *s > '9')
            return;
        char* end = nullptr;
        out[i] = strtol(s, &end, 10);
        s = end;
        if (*s != '.')
            return;
        ++s;
    }
}

int UpdateChecker::compareVersions(const char* a, const char* b)
{
    long va[4], vb[4];
    parseVersion(a, va);
    parseVersion(b, vb);
    for (int i = 0; i < 4; ++i)
    {
        if (va[i] != vb[i])
            return va[i] < vb[i] ? -1 : 1;
    }
    return 0;
}

// A tag we are willing to show and to put into a URL: starts like a version, plain characters only.
static bool isSaneTag(const char* tag)
{
    const char* s = tag;
    if (*s == 'v' || *s == 'V')
        ++s;
    if (*s < '0' || *s > '9')
        return false;
    for (s = tag; *s; ++s)
    {
        const char c = *s;
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '.' || c == '-' || c == '_'))
            return false;
    }
    return (s - tag) < 48;
}

// ---------------------------------------------------------------------------
// libcurl write callback: accumulates response body into a std::string*
// ---------------------------------------------------------------------------
struct ResponseBody
{
    std::string text;
    size_t      limit;
};

static size_t curlWriteCallback(char* ptr, size_t size, size_t nmemb, void* userdata)
{
    ResponseBody* body = static_cast<ResponseBody*>(userdata);
    const size_t total = size * nmemb;
    // Guard against enormous responses
    if (body->text.size() + total > body->limit)
        return 0; // signal error to curl
    body->text.append(ptr, total);
    return total;
}

// ---------------------------------------------------------------------------
// HTTP GET with short timeouts. Runs on a background thread only.
// ---------------------------------------------------------------------------
static bool httpGet(const char* url, size_t limit, std::string& out)
{
    CURL* curl = curl_easy_init();
    if (!curl)
        return false;

    ResponseBody body;
    body.limit = limit;

    curl_easy_setopt(curl, CURLOPT_URL, url);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "GeneralsX-Modern/update-checker");
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, curlWriteCallback);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &body);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 8L);         // total timeout (s)
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 5L);  // connect timeout (s)
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L);
    // Prevent libcurl from using process-wide POSIX signals in multi-threaded builds.
    // Required whenever curl is used from a non-main thread.
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);

    struct curl_slist* headers = nullptr;
    headers = curl_slist_append(headers, "Accept: application/vnd.github+json");
    headers = curl_slist_append(headers, "X-GitHub-Api-Version: 2022-11-28");
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);

    const CURLcode res = curl_easy_perform(curl);
    long status = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);

    curl_slist_free_all(headers);
    curl_easy_cleanup(curl);

    if (res != CURLE_OK || status != 200)
    {
        // Network error, rate limit, no release yet: fail silently (one line in the log)
        fprintf(stderr, "[UpdateChecker] request failed (curl %d, http %ld)\n", (int)res, status);
        return false;
    }
    out.swap(body.text);
    return true;
}

// ---------------------------------------------------------------------------
// Minimal JSON helpers (no external JSON library required): the string value of "key" at or after pos.
// Returns the position after the value, or nullptr.
// ---------------------------------------------------------------------------
static const char* extractString(const char* pos, const char* limit, const char* key, char* out, int outSize)
{
    const char* p = strstr(pos, key);
    if (!p || (limit && p >= limit))
        return nullptr;
    p += strlen(key);
    while (*p == ' ' || *p == '\t' || *p == ':')
        ++p;
    if (*p != '"')
        return nullptr;
    ++p; // skip opening quote

    int i = 0;
    while (*p && *p != '"' && i < outSize - 1)
        out[i++] = *p++;
    out[i] = '\0';
    return i > 0 ? p : nullptr;
}

// true when "key": true is found in [pos, limit)
static bool boolAfter(const char* pos, const char* limit, const char* key)
{
    const char* p = strstr(pos, key);
    if (!p || (limit && p >= limit))
        return false;
    p += strlen(key);
    while (*p == ' ' || *p == '\t' || *p == ':')
        ++p;
    return strncmp(p, "true", 4) == 0;
}

// ---------------------------------------------------------------------------
// GX_DEV=1 GX_UPDATE_TEST_LATEST=v9.9.9: pretend that tag is the newest release (no network). Development only.
// ---------------------------------------------------------------------------
static const char* devTestLatestTag()
{
    const char* dev = SDL_getenv("GX_DEV");
    if (!dev || dev[0] != '1')
        return nullptr;
    const char* tag = SDL_getenv("GX_UPDATE_TEST_LATEST");
    return (tag && isSaneTag(tag)) ? tag : nullptr;
}

// ---------------------------------------------------------------------------
// Background thread: performs HTTP GET and fills s_latestTag
// ---------------------------------------------------------------------------
static int SDLCALL threadFunc(void* /*userData*/)
{
    char latestTag[128] = {0};

    if (const char* testTag = devTestLatestTag())
    {
        strncpy(latestTag, testTag, sizeof(latestTag) - 1);
    }
    else
    {
        std::string responseBody;
        if (!httpGet(GENERALSX_MODERN_API_LATEST, 256 * 1024, responseBody) ||
            !extractString(responseBody.c_str(), nullptr, "\"tag_name\"", latestTag, sizeof(latestTag)) ||
            !isSaneTag(latestTag))
        {
            SDL_SetAtomicInt(&s_done, 1);
            return 0;
        }
    }

    // In force mode: any release is treated as "update available".
    const bool forceCheck = SDL_getenv("GENERALS_FORCE_UPDATE_CHECK") != nullptr;
    const bool hasUpdate = forceCheck || UpdateChecker::compareVersions(latestTag, GENERALSX_MODERN_VERSION) > 0;

    fprintf(stderr, "[UpdateChecker] latest release %s, installed %s: %s\n", latestTag, GENERALSX_MODERN_VERSION,
            hasUpdate ? "update available" : "up to date");
    fflush(stderr);

    if (hasUpdate)
    {
        strncpy(s_latestTag, latestTag, sizeof(s_latestTag) - 1);
        s_latestTag[sizeof(s_latestTag) - 1] = '\0';
        SDL_SetAtomicInt(&s_hasUpdate, 1);
    }

    SDL_SetAtomicInt(&s_done, 1);
    return 0;
}

static void initCurlOnce()
{
    // Must be called once on the main thread before any curl handle is created.
    // curl_global_cleanup() is intentionally omitted: the game process handles
    // cleanup on exit and there is no safe single-owner shutdown hook here.
    if (!s_curlReady)
    {
        curl_global_init(CURL_GLOBAL_DEFAULT);
        s_curlReady = true;
    }
}

// ---------------------------------------------------------------------------
// UpdateChecker::start
// ---------------------------------------------------------------------------
void UpdateChecker::start()
{
    // Only run once per session
    if (s_thread != nullptr)
        return;

    // Respect the user opt-out setting
    if (TheGlobalData && !TheGlobalData->m_checkForUpdates)
    {
        fprintf(stderr, "[UpdateChecker] skipped: update check is turned off in the settings\n");
        fflush(stderr);
        return;
    }

    SDL_SetAtomicInt(&s_done, 0);
    SDL_SetAtomicInt(&s_hasUpdate, 0);
    s_latestTag[0] = '\0';

    initCurlOnce();

    s_thread = SDL_CreateThread(threadFunc, "UpdateChecker", nullptr);
    if (!s_thread)
    {
        // Thread creation failed; fail silently
        SDL_SetAtomicInt(&s_done, 1);
        return;
    }
    // Detach the thread so SDL frees its resources automatically when it exits.
    // We communicate via SDL_AtomicInt (s_done / s_hasUpdate) instead of joining.
    SDL_DetachThread(s_thread);
}

// ---------------------------------------------------------------------------
// UpdateChecker::poll
// ---------------------------------------------------------------------------
bool UpdateChecker::poll(const char** outLatestTag)
{
    if (SDL_GetAtomicInt(&s_done) == 0)
        return false; // still running

    if (SDL_GetAtomicInt(&s_hasUpdate) == 0)
        return false; // done but no update

    if (outLatestTag)
        *outLatestTag = s_latestTag;

    return true;
}

bool UpdateChecker::isDone()
{
    return SDL_GetAtomicInt(&s_done) != 0;
}

bool UpdateChecker::hasUpdate()
{
    return SDL_GetAtomicInt(&s_hasUpdate) != 0;
}

const char* UpdateChecker::getLatestTag()
{
    return s_latestTag;
}

// ---------------------------------------------------------------------------
// Release list
// ---------------------------------------------------------------------------
static bool releaseNewerFirst(const UpdateChecker::ReleaseInfo& a, const UpdateChecker::ReleaseInfo& b)
{
    return UpdateChecker::compareVersions(a.tag, b.tag) > 0;
}

// Background thread: fetches the releases and fills s_releases. The main thread does not read the array while
// the state is LIST_LOADING.
static int SDLCALL listThreadFunc(void* /*userData*/)
{
    std::string json;
    // GX_DEV=1 GX_UPDATE_TEST_OFFLINE=1: behave as without a network (development only)
    const char* dev = SDL_getenv("GX_DEV");
    const bool testOffline = dev && dev[0] == '1' && SDL_getenv("GX_UPDATE_TEST_OFFLINE") != nullptr;
    if (testOffline || !httpGet(GENERALSX_MODERN_API_RELEASES, 2 * 1024 * 1024, json))
    {
        SDL_SetAtomicInt(&s_listState, UpdateChecker::LIST_FAILED);
        return 0;
    }

    // Every release object has exactly one "tag_name"; "prerelease", "draft" and "published_at" follow it inside
    // the same object (assets and author objects have none of these keys).
    int count = 0;
    const char* pos = json.c_str();
    while (count < MAX_RELEASES)
    {
        UpdateChecker::ReleaseInfo info;
        memset(&info, 0, sizeof(info));
        const char* after = extractString(pos, nullptr, "\"tag_name\"", info.tag, sizeof(info.tag));
        if (!after)
            break;
        const char* next = strstr(after, "\"tag_name\"");
        pos = after;

        if (!isSaneTag(info.tag))
            continue;
        if (boolAfter(after, next, "\"draft\""))
            continue;
        info.prerelease = boolAfter(after, next, "\"prerelease\"");
        char published[40] = {0};
        if (extractString(after, next, "\"published_at\"", published, sizeof(published)) && strlen(published) >= 10)
        {
            memcpy(info.published, published, 10); // YYYY-MM-DD
            info.published[10] = '\0';
        }
        snprintf(info.url, sizeof(info.url), "%s/tag/%s", GENERALSX_MODERN_RELEASES_URL, info.tag);
        info.installed = UpdateChecker::compareVersions(info.tag, GENERALSX_MODERN_VERSION) == 0;
        s_releases[count++] = info;
    }

    if (count == 0)
    {
        SDL_SetAtomicInt(&s_listState, UpdateChecker::LIST_FAILED);
        return 0;
    }

    std::stable_sort(s_releases, s_releases + count, releaseNewerFirst);
    s_releaseCount = count;
    fprintf(stderr, "[UpdateChecker] release list: %d releases, newest %s\n", count, s_releases[0].tag);
    fflush(stderr);
    SDL_SetAtomicInt(&s_listState, UpdateChecker::LIST_READY);
    return 0;
}

void UpdateChecker::requestReleaseList()
{
    if (SDL_GetAtomicInt(&s_listState) == LIST_LOADING)
        return;

    initCurlOnce();
    s_releaseCount = 0;
    SDL_SetAtomicInt(&s_listState, LIST_LOADING);

    SDL_Thread* thread = SDL_CreateThread(listThreadFunc, "UpdateCheckerList", nullptr);
    if (!thread)
    {
        SDL_SetAtomicInt(&s_listState, LIST_FAILED);
        return;
    }
    SDL_DetachThread(thread);
}

UpdateChecker::ListState UpdateChecker::getReleaseListState()
{
    return (ListState)SDL_GetAtomicInt(&s_listState);
}

int UpdateChecker::getReleaseCount()
{
    return getReleaseListState() == LIST_READY ? s_releaseCount : 0;
}

const UpdateChecker::ReleaseInfo* UpdateChecker::getRelease(int index)
{
    if (index < 0 || index >= getReleaseCount())
        return nullptr;
    return &s_releases[index];
}

#endif // SAGE_UPDATE_CHECK
