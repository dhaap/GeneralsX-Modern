// GeneralsX @feature dhaap 30/11/2026 ModernSSGI composite (full resolution, additive (ONE, ONE) onto the scene target at
// the AO split): 4x4 bilateral upsample of the half-res SSGIPS bounce (box x depth similarity; the block holds each of the
// 16 ray-set rotations once), times an albedo estimate of the receiver (its own lit colour, normalised by its brightest
// channel so shadowed and sunlit surfaces of one material get the same tint) and the strength. Bright receivers get less
// (the bounce is a small share of direct sun there), so lit sand does not wash out.
//
// s0 = opaque scene copy (full res, point), s1 = scene depth (full res, point), s2 = bounce (half res, point)
// c0 = (1/full width, 1/full height, half width, half height)
// c1 = (strength, bilateral depth sharpness, max added light, debug (1 = bounce only))
#include "SceneAOCommon.hlsli"

sampler2D SceneTex : register(s0);
sampler2D DepthTex : register(s1);
sampler2D GITex    : register(s2);
float4 Size   : register(c0);
float4 Params : register(c1);

float4 main(float2 uv : TEXCOORD0) : COLOR
{
	float sc = SceneDepthAt(DepthTex, uv);
	if (sc >= 0.9999)
		return float4(0.0, 0.0, 0.0, 0.0);

	float2 invHalf = 2.0 * Size.xy;
	float2 hp = uv * Size.zw - 0.5;
	float2 base = floor(hp) - 1.0;
	float3 giSum = 0.0;
	float wSum = 0.0;
	[unroll]
	for (int y = 0; y < 4; ++y)
	{
		[unroll]
		for (int x = 0; x < 4; ++x)
		{
			float2 tuv = (base + float2(x, y) + 0.5) * invHalf;
			float3 g = tex2Dlod(GITex, float4(tuv, 0.0, 0.0)).rgb;
			float sd = SceneDepthAt(DepthTex, tuv - 0.5 * Size.xy);
			float rel = abs(sd - sc) / sc * Params.y;
			float w = 1.0 / (1.0 + rel * rel) + 1e-5;
			giSum += g * w;
			wSum += w;
		}
	}
	float3 gi = giSum / wSum;
	if (Params.w > 0.0)
		return float4(gi, 0.0);

	float3 c = tex2Dlod(SceneTex, float4(uv, 0.0, 0.0)).rgb;
	float m = max(max(c.r, c.g), c.b);
	float3 albedo = c / (m + 0.2);
	float luma = dot(c, float3(0.2126, 0.7152, 0.0722));
	float3 add = gi * albedo * (Params.x * (1.0 - 0.6 * saturate(luma)));
	return float4(min(add, Params.z), 0.0);
}
