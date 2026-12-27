// GeneralsX @feature dhaap 30/11/2026 ModernBloom bright pass: full-res scene -> half-res RGBA16F.
// The scene target is 8-bit, so the effects clip at 1. The destination alpha holds the emissive mask (additive draws
// only: explosions, muzzle flashes, tracers, beams), so the sunlit ground and white walls never bloom. Masked colour is
// boosted into HDR (x Boost), then a soft threshold keeps only the hot cores. 4 bilinear taps (4x4 texels) with a
// Karis weight (1 / (1 + luma)) so single bright pixels do not flicker.
//   c0 = (1 / source width, 1 / source height, 0, 0)
//   c1 = (boost, threshold, knee, mask gain)
sampler2D Scene : register(s0);
float4 Texel  : register(c0);
float4 Bright : register(c1);

float3 BrightTap(float2 uv, out float w)
{
	float4 s = tex2D(Scene, uv);
	float3 e = s.rgb * (saturate(s.a * Bright.w) * Bright.x);
	float l = max(e.r, max(e.g, e.b));
	// soft knee threshold
	float rq = clamp(l - Bright.y + Bright.z, 0.0, 2.0 * Bright.z);
	rq = rq * rq / (4.0 * Bright.z + 1e-4);
	e *= max(rq, l - Bright.y) / max(l, 1e-4);
	w = 1.0 / (1.0 + max(e.r, max(e.g, e.b)));
	return e;
}

float4 main(float2 uv : TEXCOORD0) : COLOR
{
	float w0, w1, w2, w3;
	float3 a = BrightTap(uv + Texel.xy * float2(-1.0, -1.0), w0);
	float3 b = BrightTap(uv + Texel.xy * float2( 1.0, -1.0), w1);
	float3 c = BrightTap(uv + Texel.xy * float2(-1.0,  1.0), w2);
	float3 d = BrightTap(uv + Texel.xy * float2( 1.0,  1.0), w3);
	float3 sum = a * w0 + b * w1 + c * w2 + d * w3;
	return float4(sum / (w0 + w1 + w2 + w3), 1.0);
}
