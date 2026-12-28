// GeneralsX @feature dhaap 10/12/2026 ModernTerrainTransitions (roadmap G6): gritty transition band between terrain
// types instead of the soft blob of the per-vertex blend alpha (linear across a 10-unit cell).
// The blend alpha is pushed by world-space value noise (3 octaves: clumps, gravel, grit) and re-sharpened around 0.5,
// so the edge between e.g. sand and grass breaks into patches and specks. Pure tiles (alpha 0 / 1) stay unchanged as
// long as the noise shift (amplitude / 2) stays below 0.5 - band.
//
// c45 x = on, y = noise amplitude, z = band half width, w = 1 / clump size (world units)
float4 TTrans : register(c45);

float TTransHash(float2 p)
{
	p = frac(p * float2(123.34, 456.21));
	p += dot(p, p + 45.32);
	return frac(p.x * p.y);
}

float TTransNoise(float2 p)
{
	float2 i = floor(p);
	float2 f = frac(p);
	f = f * f * (3.0 - 2.0 * f);
	float a = TTransHash(i);
	float b = TTransHash(i + float2(1.0, 0.0));
	float c = TTransHash(i + float2(0.0, 1.0));
	float d = TTransHash(i + float2(1.0, 1.0));
	return lerp(lerp(a, b, f.x), lerp(c, d, f.x), f.y);
}

// Anti-aliased: an octave whose features are smaller than ~2 pixels fades to its mean, and the sharpening band widens
// with the pixel footprint, so the edge does not shimmer when the camera moves (derivatives taken outside the branch).
// GeneralsX @feature dhaap 28/12/2026 ModernTerrainBorders: fray > 0 (pixels whose border is warped) turns the push into
// a coverage test. The noise is stretched to fill -0.5..0.5 (clamped), so in the middle of the ramp the share of pixels
// that flip follows the alpha: grass thins out into the sand in tongues and detached patches instead of ending in one
// clean line. Towards both ends of the ramp the push fades out (below alpha 1/6 nothing can flip): a patch that reached
// the end of the ramp would be cut off straight where the neighbouring cell is pure. fray also scales the clump size
// down (finer patches).
float TerrainTransition(float blend, float2 world, float fray)
{
	float2 p = world * TTrans.w * (fray > 0.0 ? 1.8 : 1.0);
	float px = max(length(ddx(p)), length(ddy(p)));	// noise cells per pixel
	[branch] if (TTrans.x > 0.5 && blend > 0.002 && blend < 0.998)
	{
		float w1 = 0.55 * saturate(2.0 - px * 4.0);
		float w2 = 0.30 * saturate(2.0 - px * 2.7 * 4.0);
		float w3 = 0.15 * saturate(2.0 - px * 7.9 * 4.0);
		float n = w1 * (TTransNoise(p) - 0.5) + w2 * (TTransNoise(p * 2.7 + 7.1) - 0.5) + w3 * (TTransNoise(p * 7.9 + 3.3) - 0.5);
		float b = blend + (fray > 0.0 ? clamp(n * fray, -0.5, 0.5) * saturate(min(blend, 1.0 - blend) * 4.0) : n * TTrans.y);
		float band = min(TTrans.z + px * 0.5, 0.5);
		blend = smoothstep(0.5 - band, 0.5 + band, b);
	}
	return blend;
}
