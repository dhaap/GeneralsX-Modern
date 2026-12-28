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


// GeneralsX @perf dhaap 29/11/2026 Dev frame-time metric, see gxframestats.h.

#include "gxframestats.h"

#include <algorithm>
#include <stdio.h>
#include <stdlib.h>
#include <vector>

int GXFrameStats::s_enabled = -1;
double GXFrameStats::s_sectionMs[GXFS_COUNT] = {};
double GXFrameStats::s_totalMs[GXFS_COUNT] = {};

namespace
{
	double s_windowSeconds = 0.0;
	std::vector<double> s_frameMs;
	std::vector<double> s_drawMs;
	double s_drawTotalAtLastFrame = 0.0;
	std::vector<double> s_sortScratch;
	std::chrono::steady_clock::time_point s_lastFrame;
	std::chrono::steady_clock::time_point s_windowStart;
	bool s_haveLast = false;
	const char *const s_sectionNames[GXFS_COUNT] = { "draw", "prert", "shadow", "terrain", "mesh", "post", "ui", "present", "zpre" };	// GeneralsX @feature dhaap 30/11/2026 + zpre (ModernAO depth prepass)
}

const char *GXFrameStats::Name(GXFrameSection section)
{
	return s_sectionNames[section];
}

void GXFrameStats::Init()
{
	const char *env = getenv("GX_FRAMESTATS");
	s_windowSeconds = env ? atof(env) : 0.0;
	s_enabled = s_windowSeconds > 0.0 ? 1 : 0;
	if (s_enabled)
	{
		s_frameMs.reserve(4096);
		s_drawMs.reserve(4096);
		s_sortScratch.reserve(4096);
	}
}

void GXFrameStats::Frame()
{
	if (!Enabled())
		return;

	const std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now();
	if (!s_haveLast)
	{
		s_haveLast = true;
		s_lastFrame = now;
		s_windowStart = now;
		std::fill(s_sectionMs, s_sectionMs + GXFS_COUNT, 0.0);
		s_drawTotalAtLastFrame = 0.0;
		return;
	}

	s_frameMs.push_back(std::chrono::duration<double, std::milli>(now - s_lastFrame).count());
	s_drawMs.push_back(s_sectionMs[GXFS_DRAW] - s_drawTotalAtLastFrame);
	s_drawTotalAtLastFrame = s_sectionMs[GXFS_DRAW];
	s_lastFrame = now;

	const double windowSec = std::chrono::duration<double>(now - s_windowStart).count();
	if (windowSec < s_windowSeconds || s_frameMs.empty())
		return;

	const size_t n = s_frameMs.size();
	double sum = 0.0;
	double maxMs = 0.0;
	for (size_t i = 0; i < n; ++i)
	{
		sum += s_frameMs[i];
		maxMs = std::max(maxMs, s_frameMs[i]);
	}
	const size_t p95 = std::min(n - 1, (size_t)(0.95 * (double)n));
	s_sortScratch.assign(s_drawMs.begin(), s_drawMs.end());
	std::nth_element(s_sortScratch.begin(), s_sortScratch.begin() + p95, s_sortScratch.end());
	const double drawP95 = s_sortScratch[p95];
	const double drawMax = *std::max_element(s_drawMs.begin(), s_drawMs.end());
	// time outside W3DDisplay::draw (logic, audio, input, frame limiter) of each frame
	double outsideMax = 0.0;
	s_sortScratch.resize(n);
	for (size_t i = 0; i < n; ++i)
	{
		s_sortScratch[i] = s_frameMs[i] - s_drawMs[i];
		outsideMax = std::max(outsideMax, s_sortScratch[i]);
	}
	std::nth_element(s_sortScratch.begin(), s_sortScratch.begin() + p95, s_sortScratch.end());
	const double outsideP95 = s_sortScratch[p95];
	s_sortScratch.assign(s_frameMs.begin(), s_frameMs.end());
	std::nth_element(s_sortScratch.begin(), s_sortScratch.begin() + p95, s_sortScratch.end());

	char sections[256];
	int len = 0;
	for (int i = 0; i < GXFS_COUNT && len < (int)sizeof(sections); ++i)
		len += snprintf(sections + len, sizeof(sections) - len, " %s=%.2f", s_sectionNames[i], s_sectionMs[i] / (double)n);

	fprintf(stderr, "[FRAMESTATS] frames=%u avg_ms=%.2f p95_ms=%.2f max_ms=%.2f fps=%.1f | draw p95/max=%.2f/%.2f"
		" outside p95/max=%.2f/%.2f | cpu ms/frame:%s\n",
		(unsigned)n, sum / (double)n, s_sortScratch[p95], maxMs, (double)n / windowSec, drawP95, drawMax,
		outsideP95, outsideMax, sections);

	s_frameMs.clear();
	s_drawMs.clear();
	std::fill(s_sectionMs, s_sectionMs + GXFS_COUNT, 0.0);
	s_drawTotalAtLastFrame = 0.0;
	s_windowStart = now;
}
