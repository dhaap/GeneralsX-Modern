// GeneralsX @feature dhaap 08/12/2026 ModernHeatHaze: full-res heat shimmer / refraction (W3DPostProcess::applyHeatHaze).
// Reads the half-res mask (HeatHazeMaskPS): the shimmer amplitude drives two octaves of value noise that rise upward
// on the screen and slowly evolve (hot air), the ring offset is added as is. Pixels outside every source take the scene
// unchanged (point sample, no softening). Offsets fade out at the screen edges, and a sample that lands on something
// clearly nearer than the pixel (a unit in front of the hot air) falls back to the undistorted pixel.
//
// s0 = scene colour (linear, clamp), s1 = mask (linear, clamp), s2 = scene depth (point, clamp)
// c0 = (1 / width, 1 / height, width, height)
// c1 = (time s, 1 / noise wavelength px, rise speed (wavelengths / s), edge fade (uv))
// c2 = (depth guard (relative), debug (1 = mask view), 0, 0)

sampler2D SceneTex : register(s0);
sampler2D MaskTex  : register(s1);
sampler2D DepthTex : register(s2);
float4 Px    : register(c0);
float4 Noise : register(c1);
float4 Misc  : register(c2);

float Hash12(float2 p)
{
	float3 p3 = frac(float3(p.x, p.y, p.x) * 0.1031);
	p3 += dot(p3, p3.yzx + 33.33);
	return frac((p3.x + p3.y) * p3.z);
}

float VNoise(float2 q)
{
	float2 i = floor(q);
	float2 f = q - i;
	float2 u = f * f * (3.0 - 2.0 * f);
	float a = Hash12(i);
	float b = Hash12(i + float2(1.0, 0.0));
	float c = Hash12(i + float2(0.0, 1.0));
	float d = Hash12(i + float2(1.0, 1.0));
	return lerp(lerp(a, b, u.x), lerp(c, d, u.x), u.y);
}

float4 main(float2 uv : TEXCOORD0) : COLOR
{
	float4 m = tex2Dlod(MaskTex, float4(uv, 0.0, 0.0));
	float2 ring = (m.rg * 2.0 - 1.0) * 16.0;
	float amp = m.b * 8.0;
	if (Misc.y > 0.5)
		return float4(amp / 8.0, abs(ring.x) / 8.0, abs(ring.y) / 8.0, 1.0);
	if (amp + abs(ring.x) + abs(ring.y) < 0.12)
		return tex2Dlod(SceneTex, float4(uv, 0.0, 0.0));

	float t = Noise.x;
	float2 q = uv * Px.zw * Noise.y;
	q.y += t * Noise.z;		// pattern travels toward -y: the shimmer rises
	float2 q2 = q * 2.07 + float2(13.7, t * 0.45);
	float nx = VNoise(q) + 0.5 * VNoise(q2);
	float ny = VNoise(q + float2(41.3, 17.9)) + 0.5 * VNoise(q2 + float2(23.1, 7.7));
	float2 shimmer = (float2(nx, ny) * (1.0 / 1.5) - 0.5) * 2.0;	// about -1..1
	shimmer.y *= 0.7;

	float2 offPx = ring + shimmer * amp;
	float2 e = saturate(min(uv, 1.0 - uv) / Noise.w);
	offPx *= e.x * e.y;
	float2 uv2 = uv + offPx * Px.xy;

	float d0 = tex2Dlod(DepthTex, float4(uv, 0.0, 0.0)).r;
	float d1 = tex2Dlod(DepthTex, float4(uv2, 0.0, 0.0)).r;
	if (d1 < d0 * (1.0 - Misc.x))
		uv2 = uv;
	return tex2Dlod(SceneTex, float4(uv2, 0.0, 0.0));
}
