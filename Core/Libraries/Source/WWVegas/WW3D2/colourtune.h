// GeneralsX @feature dhaap 25/12/2026 colour richness of the modern view: the values that decide how much colour the modern
// stages (light, terrain, haze, tone curve, night look) keep, in one place. Dev: GX_COLOUR_FILE=<file with the values in this order>
// is read again twice a second, so they can be tuned in a running game; GX_OLDCOLOUR=1 = the look before 2026-12-25.
#pragma once

#include <chrono>
#include <stdio.h>
#include <stdlib.h>

struct ColourTune
{
	enum { COUNT = 23 };
	union
	{
		struct
		{
			float hazeDensity;		// aerial haze (ModernAtmosphere): x extinction
			float hazeMax;			// ... cap
			float fogDensity;		// ModernHeightFog: x density
			float fogMax;			// ... cap
			float terrainSat;		// ModernTerrainVariation: base saturation of warm ground
			float slopeDesat;		// ... taken away on slopes
			float distDesat;		// ... taken away in the distance
			float bleach;			// ... amplitude of the bleached / compacted variation
			float liftScale;		// grade: x lift of the blacks
			float lightTint;		// 0..1 light colour follows the stock (clamped) light of the map instead of the unclamped linear sum
			float nightGrade;		// x night look of the grade
			float gradeSat;			// display-space saturation
			float nightBlue;		// 0..1 blueness of the night tint
			float exposureUp;		// EV range of the auto exposure for dark views
			float waterSat;			// saturation of the water body and its reflection
			float toe;				// tone curve toe gamma
			float exposure;			// x base exposure
			float waterTeal;		// 0..1 deep water leans to teal like the map art instead of navy
			float lightSplit;		// 0 = one light tint for sun and sky light, 1 = each gets the stock hue on its own (0: violet shade on snow)
			float teamDesat;		// ModernTeamColor: saturation taken from painted house colour
			float teamRim;			// ... pale sky rim of its clearcoat
			float teamWear;			// ... grey cavity / edge wear
			float snowPatches;		// ModernTerrainVariation on snow maps: wind-packed darker, bluer patches (> 0 also gives the full light / noise map)
		};
		float v[COUNT];
	};

	static const ColourTune &get()
	{
		static ColourTune t = load();
		static const char *file = getenv("GX_COLOUR_FILE");
		if (file)
		{
			static double last = 0.0;
			const double now = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
			if (now - last > 0.5)
			{
				last = now;
				if (FILE *f = fopen(file, "r"))
				{
					for (int i = 0; i < COUNT && fscanf(f, "%f%*[ ,\n]", &t.v[i]) >= 1; ++i) {}
					fclose(f);
				}
			}
		}
		return t;
	}

private:
	static ColourTune load()
	{
		static const float old[COUNT] = { 1.0f, 0.6f, 1.0f, 0.25f, 0.90f, 0.12f, 0.10f, 0.22f, 1.0f, 0.0f, 1.0f, 1.04f, 1.0f, 1.0f, 1.0f, 0.72f, 1.0f, 0.0f, 0.0f, 0.18f, 2.5f, 0.35f, 0.0f };
		static const float now[COUNT] = { 0.5f, 0.4f, 0.6f, 0.15f, 0.97f, 0.04f, 0.0f, 0.18f, 0.4f, 1.0f, 0.2f, 1.04f, 0.4f, 1.0f, 1.2f, 0.72f, 1.0f, 1.0f, 1.0f, 0.0f, 0.2f, 0.0f, 0.6f };
		ColourTune t;
		const float *src = getenv("GX_OLDCOLOUR") ? old : now;
		for (int i = 0; i < COUNT; ++i)
			t.v[i] = src[i];
		return t;
	}
};
