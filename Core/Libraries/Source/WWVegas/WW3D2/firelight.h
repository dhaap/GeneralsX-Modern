// GeneralsX @bugfix dhaap 26/12/2026 colour and strength of explosion / fire point lights in linear light (ModernHDR).
// The light colours are authored in gamma. Decoding (1, 0.8, 0.5) gives (1, 0.6, 0.21): far more saturated than it was tuned, and a
// gain applied before the decoding grows with the power of 2.4 (x 4.5 became x 37), so a hit painted a whole building orange.
#pragma once
#include "WWMath/vector3.h"
#include <algorithm>
#include <cmath>

namespace FireLight
{
	inline float To_Linear(float c)
	{
		c = std::max(c, 0.0f);
		return (c <= 0.04045f) ? c * (1.0f / 12.92f) : powf((c + 0.055f) * (1.0f / 1.055f), 2.4f);
	}
	inline float To_Gamma(float c)
	{
		c = std::max(c, 0.0f);
		return (c <= 0.0031308f) ? c * 12.92f : 1.055f * powf(c, 1.0f / 2.4f) - 0.055f;
	}
	// Gamma light colour -> linear, pulled half way to a warm white. Red (heroic) light, green / red below 0.2, keeps its hue.
	inline Vector3 Linear_Color(const Vector3& c, float white = 0.5f)
	{
		const float m = std::max(c.X, std::max(c.Y, c.Z));
		if (m <= 1e-4f) return Vector3(0.0f, 0.0f, 0.0f);
		const Vector3 hue(To_Linear(c.X / m), To_Linear(c.Y / m), To_Linear(c.Z / m));
		const float warm = c.X >= m * 0.999f ? std::clamp((c.Y / m - 0.2f) / 0.3f, 0.0f, 1.0f) : 0.0f;
		const float w = white * warm;
		return (hue * (1.0f - w) + Vector3(1.0f, 0.80f, 0.58f) * w) * To_Linear(m);
	}
}
