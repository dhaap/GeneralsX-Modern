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

// FILE: UpdateChecker.h //////////////////////////////////////////////////
// GeneralsX @feature BenderAI 21/04/2026 Non-blocking update checker via
// GitHub Releases API. Only active for builds with SAGE_UPDATE_CHECK (needs SDL3 and libcurl).
// GeneralsX @feature dhaap 27/12/2026 Checks the GeneralsX Modern repository (github.com/dhaap/GeneralsX-Modern) and
// compares release tags (v1.2.3) numerically with the built-in mod version (GENERALSX_MODERN_VERSION). Also fetches
// the list of published releases for the "Versions" window of the main menu.

#pragma once

#ifdef SAGE_UPDATE_CHECK

// ---------------------------------------------------------------------------
// UpdateChecker
//
// All network access happens on detached background SDL threads with short
// timeouts; the main thread only polls atomics. Failures are silent.
//
// NOTE: SDL3 types are intentionally NOT exposed here to avoid propagating
// SDL3 headers to every translation unit that includes this header.
// All implementation state lives as file-statics in UpdateChecker.cpp.
// ---------------------------------------------------------------------------
class UpdateChecker
{
public:
    // Spawn the background check thread.
    // Safe to call multiple times: a second call is a no-op if already started.
    // Skips silently if m_checkForUpdates is false.
    static void start();

    // Poll for the result from the main thread (call from MainMenuUpdate).
    // Returns true and fills outLatestTag if a newer version was detected.
    // Returns false if still in progress or no update found.
    static bool poll(const char** outLatestTag);

    // Returns true if background update check is finished
    static bool isDone();

    // Returns true if a newer version is available
    static bool hasUpdate();

    // Returns latest tag string or empty
    static const char* getLatestTag();

    // Page with the newest release, for the browser (not the API endpoint).
    static const char* getReleasesUrl();

    // Page with all releases, for the browser.
    static const char* getAllReleasesUrl();

    // The running mod version without a leading v, e.g. "1.1.0".
    static const char* getInstalledVersion();

    // Numeric comparison of two versions / tags ("v1.10.0" > "1.9.0"); a leading v or V is ignored,
    // missing parts count as 0. Returns <0, 0 or >0.
    static int compareVersions(const char* a, const char* b);

    // Opens a page in the player's browser (SDL_OpenURL) and logs it. With GX_DEV=1 GX_NO_BROWSER=1 it only logs
    // (automated menu checks).
    static void openUrl(const char* url);

    // --- list of published releases (the Versions window) -------------------
    enum ListState
    {
        LIST_IDLE,     // never requested
        LIST_LOADING,  // request running
        LIST_READY,    // getReleaseCount() / getRelease() are valid
        LIST_FAILED    // no network / unexpected answer
    };

    struct ReleaseInfo
    {
        char tag[64];        // e.g. "v1.0.0"
        char published[16];  // "YYYY-MM-DD" or empty
        char url[192];       // the release page (built from the tag, never taken from the answer)
        bool prerelease;
        bool installed;      // same version as the running game
    };

    // Starts fetching the list in the background (no-op while a request is running).
    static void requestReleaseList();
    static ListState getReleaseListState();
    // Newest first. Only valid in LIST_READY (the list is not modified until the next requestReleaseList()).
    static int getReleaseCount();
    static const ReleaseInfo* getRelease(int index);
};

#endif // SAGE_UPDATE_CHECK
