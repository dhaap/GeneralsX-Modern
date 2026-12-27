// GeneralsX @feature dhaap 07/12/2026 ModernHDR post-chain helpers.
// The RGBA16F scene stores sRGB-encoded values extended past 1 (see Tonemap.hlsli HDR_LINEAR): the linear-light shaders
// encode their result, the fixed-function / gamma draws write their usual values. SceneToLinear() is the exact inverse up to 1.0.
// GeneralsX @bugfix dhaap 08/12/2026 above 1.0 the stored value is decoded with a soft shoulder instead of the sRGB power
// curve: additive fire / flash layers write gamma values, and 3-5 overlapping layers summed to 3-5 "gamma" = 15-50 linear,
// which the tonemap flattened into a white / pink blob covering the vehicle (the 8-bit path clipped each channel at 1, so
// the fire kept its orange and its texture). Value and slope match the sRGB curve at 1.0; the extra light is capped at
// SCENE_HDR_HEADROOM (linear 1 + headroom), still above the tonemap white, so hot cores stay hot and bloom.
#define SCENE_HDR_HEADROOM 1.6
float3 SceneToLinear(float3 e)
{
	e = max(e, 0.0);
	float3 lin = (e <= 0.04045) ? e * (1.0 / 12.92) : pow((min(e, 1.0) + 0.055) * (1.0 / 1.055), 2.4);
	float3 over = max(e - 1.0, 0.0) * (2.4 / 1.055);
	return lin + SCENE_HDR_HEADROOM * (1.0 - exp(-over * (1.0 / SCENE_HDR_HEADROOM)));
}

float3 LinearToSRGB(float3 c)
{
	c = max(c, 0.0);
	return (c <= 0.0031308) ? c * 12.92 : 1.055 * pow(c, 1.0 / 2.4) - 0.055;
}

float HDRLuma(float3 c)
{
	return dot(c, float3(0.2126, 0.7152, 0.0722));
}
