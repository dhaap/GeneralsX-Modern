// GeneralsX @feature dhaap 30/11/2026 ModernTerrainVariation (TerrainSM3PS family): large-scale ground variation.
//
// The terrain atlas repeats one saturated tile colour over whole maps and the scrolling cloud / static noise maps are
// multiplied straight into the colour, which reads as dark stains. With the option on:
//   - albedo: two low-frequency world-space value-noise fields (wavelengths ~300-900 world units) drive a
//     "sun-bleached flat <-> compacted dirt" axis (brightness up + desaturated vs darker + richer) and an independent
//     saturation / warmth wobble; the whole ground is a little less saturated, more so on slopes and in the distance
//     (helps the aerial haze and lets units separate from the ground);
//   - cloud / light-map: only part of their darkening is applied, from a blurrier mip, so they read as soft shade.
//
// c27 (SM3_PS_FEATURE_BASE + 11, always written by TerrainShaderSM3::setPixelPass):
//       x = on (0|1), y = cloud strength (1 = old), z = bleach amplitude, w = saturation wobble amplitude
// c28   x = macro frequency (1 / world units), y = base saturation, z = slope desaturation, w = distance desaturation
// c29   xyz = camera position (world), w = 1 / distance at which the distance desaturation is complete
// c30   x = static light/noise map strength (1 = old), y = cloud blur (mip bias), z = warm-hue weighting of the
//       saturation cut (0 = all hues alike, 1 = greens keep their colour), w = snow patches (snow maps only, 0 = off)
// x = 0 leaves the old colour untouched (the caller branches on it).
float4 TerrainVarParams : register(c27);
float4 TerrainVarShape  : register(c28);
float4 TerrainVarEye    : register(c29);
float4 TerrainVarShade  : register(c30);

float tvHash(float2 p)
{
	float3 p3 = frac(float3(p.x, p.y, p.x) * 0.1031);
	p3 += dot(p3, p3.yzx + 33.33);
	return frac((p3.x + p3.y) * p3.z);
}

// Value noise in [-1, 1] with a quintic fade (no visible lattice at these scales).
float tvNoise(float2 p)
{
	float2 i = floor(p);
	float2 f = p - i;
	float2 u = f * f * f * (f * (f * 6.0 - 15.0) + 10.0);
	float a = tvHash(i);
	float b = tvHash(i + float2(1.0, 0.0));
	float c = tvHash(i + float2(0.0, 1.0));
	float d = tvHash(i + float2(1.0, 1.0));
	return lerp(lerp(a, b, u.x), lerp(c, d, u.x), u.y) * 2.0 - 1.0;
}

// Three octaves, rotated against each other so the grid axes never line up.
float tvFbm(float2 p)
{
	float n = 0.56 * tvNoise(p);
	p = float2(p.x * 0.8 - p.y * 0.6, p.x * 0.6 + p.y * 0.8) * 2.13 + 17.3;
	n += 0.30 * tvNoise(p);
	p = float2(p.x * 0.8 - p.y * 0.6, p.x * 0.6 + p.y * 0.8) * 2.07 + 41.9;
	n += 0.14 * tvNoise(p);
	return n;
}

// world: pixel world position, nz: smooth normal z.
float3 TerrainMacroAlbedo(float3 albedo, float3 world, float nz)
{
	const float3 lumaW = float3(0.299, 0.587, 0.114);
	float2 p = world.xy * TerrainVarShape.x;
	float bleach = tvFbm(p);
	float wobble = tvFbm(p * 0.71 + float2(53.1, -27.7));

	// Sun-bleached (brighter, paler) vs compacted (darker, richer), with a soft knee so it never posterizes.
	bleach = bleach * (1.5 - 0.5 * bleach * bleach);
	float bright = 1.0 + TerrainVarParams.z * bleach;
	float sat = TerrainVarShape.y * (1.0 - 1.1 * TerrainVarParams.z * bleach) + TerrainVarParams.w * wobble;

	// Steep ground and distant ground lose some colour.
	sat -= TerrainVarShape.z * saturate((1.0 - nz) * 3.0);
	float dist = length(world - TerrainVarEye.xyz);
	sat -= TerrainVarShape.w * saturate(dist * TerrainVarEye.w);

	// The cut targets the mustard (r > g) ground; grass (g >= r) keeps most of its colour.
	float warm = saturate((albedo.r - albedo.g) * 8.0 + 0.3);
	sat = lerp(1.0, sat, lerp(1.0, warm, TerrainVarShade.z));

	float l = dot(albedo, lumaW);
	float3 c = lerp(float3(l, l, l), albedo, max(sat, 0.0)) * bright;
	// Slight warm / olive drift along the wobble field (hue variation without new colours).
	c *= float3(1.0 + 0.025 * wobble, 1.0, 1.0 - 0.035 * wobble);
	// GeneralsX @feature dhaap 26/12/2026 snow (bright, almost neutral ground): wind-packed patches of ~60-250 world units,
	// drawn out along one direction. Packed / wet snow is darker and bluer, fresh drifts are brighter and neutral.
	[branch] if (TerrainVarShade.w > 0.0)
	{
		float chroma = max(albedo.r, max(albedo.g, albedo.b)) - min(albedo.r, min(albedo.g, albedo.b));
		float snow = smoothstep(0.42, 0.6, l) * (1.0 - smoothstep(0.08, 0.18, chroma));
		float2 q = float2(world.x * 0.8 - world.y * 0.6, (world.x * 0.6 + world.y * 0.8) * 1.8) * 0.0065;
		float packed = smoothstep(-0.35, 0.45, tvFbm(q + 0.35 * wobble));
		c *= lerp(float3(1.0, 1.0, 1.0), lerp(float3(1.01, 1.01, 1.02), float3(0.80, 0.86, 0.95), packed), snow * TerrainVarShade.w);
	}
	return c;
}

// Softened multiplicative shade map term (cloud / light map).
float3 TerrainSoftShade(float3 shade, float strength)
{
	return lerp(float3(1.0, 1.0, 1.0), shade, strength);
}
