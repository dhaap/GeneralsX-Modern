// GeneralsX @feature dhaap 07/12/2026 ModernTAA: writes the accumulated opaque scene (TAAPS output) back into the scene target
// with a light sharpen (unsharp mask on the 4 neighbours, limited to their min/max so edges get no halo). The history itself
// stays unsharpened (no feedback).
// s0 = TAA output (point), c0 = (1/width, 1/height, sharpen amount, 0)
sampler2D SrcTex : register(s0);
float4 Size : register(c0);

float4 main(float2 uv : TEXCOORD0) : COLOR
{
	float3 c = tex2Dlod(SrcTex, float4(uv, 0.0, 0.0)).rgb;
	float3 n = tex2Dlod(SrcTex, float4(uv + float2(0.0, -Size.y), 0.0, 0.0)).rgb;
	float3 s = tex2Dlod(SrcTex, float4(uv + float2(0.0, Size.y), 0.0, 0.0)).rgb;
	float3 e = tex2Dlod(SrcTex, float4(uv + float2(Size.x, 0.0), 0.0, 0.0)).rgb;
	float3 w = tex2Dlod(SrcTex, float4(uv + float2(-Size.x, 0.0), 0.0, 0.0)).rgb;
	float3 lo = min(c, min(min(n, s), min(e, w)));
	float3 hi = max(c, max(max(n, s), max(e, w)));
	float3 sharp = c + (c - 0.25 * (n + s + e + w)) * Size.z;
	return float4(clamp(sharp, lo, hi), 1.0);
}
