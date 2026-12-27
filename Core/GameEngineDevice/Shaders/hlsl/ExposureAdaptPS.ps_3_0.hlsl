// GeneralsX @feature dhaap 07/12/2026 ModernHDR auto exposure, step 3: 8x8 -> 1x1 average and temporal adaptation.
// Writes r = log2(exposure multiplier) into a 1x1 RGBA16F target (ping-pong with the previous frame's), read by the tonemap.
// Partial adaptation around a reference: log2(exposure) = strength x (reference - average log2 luminance), clamped to
// [-down, +up] EV, so the look stays anchored and only clearly darker / brighter views adapt.
//   s0 = 8x8 reduction (r = weighted log2 luminance, g = weight), s1 = previous 1x1 exposure
//   c0 = (1 / 8, 1 / 8, 0, 0)
//   c1 = (reference log2 luminance, strength, max EV up, 1 = snap (first frame / reset))
//   c2 = (adaptation factor brighter (exposure going down), adaptation factor darker (exposure going up), max EV down, 0)
sampler2D Src  : register(s0);
sampler2D Prev : register(s1);
float4 Texel : register(c0);
float4 Ref   : register(c1);
float4 Rate  : register(c2);

float4 main(float2 uv : TEXCOORD0) : COLOR
{
	float2 acc = 0.0;
	for (int y = 0; y < 4; ++y)
	{
		for (int x = 0; x < 4; ++x)
		{
			acc += tex2D(Src, (float2(x, y) * 2.0 + 1.0) * Texel.xy).rg;
		}
	}
	float avgLog = acc.x / max(acc.y, 1e-4);
	float target = clamp((Ref.x - avgLog) * Ref.y, -Rate.z, Ref.z);
	float prev = tex2D(Prev, float2(0.5, 0.5)).r;
	// GeneralsX @bugfix dhaap 24/12/2026 (almost) nothing but unexplored ground in view: hold the exposure
	if (acc.y < 0.3)
		target = (Ref.w > 0.5) ? 0.0 : prev;
	float k = (target < prev) ? Rate.x : Rate.y;
	float e = (Ref.w > 0.5) ? target : lerp(prev, target, k);
	return float4(e, avgLog, 0.0, 1.0);
}
