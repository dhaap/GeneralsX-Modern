// GeneralsX @feature dhaap 27/11/2026 SM3 color grading pass (first Shader Model 3 effect).
// c0 = (saturation, contrast, exposure, vignette strength)
// c1 = (lift r, lift g, lift b, unused)   c2 = (gain r, gain g, gain b, unused)
// GeneralsX @feature dhaap 30/11/2026 ModernTonemap: c3 = (on, knee, white point, unused). The lighting shaders
// already rolled the highlights off, so the grade must not clip them again: when on, the result goes through a soft
// shoulder (identity below the knee, reaches 1 at the white point) instead of the hard saturate.
// GeneralsX @feature dhaap 30/11/2026 ModernBloom: c4 = (intensity, on, 0, 0), s1 = bloom (half res RGBA16F, HDR), added
// (screen blend) before the vignette and the soft shoulder. c4.y = 0 is exactly the old path.
sampler2D Scene : register(s0);
sampler2D Bloom : register(s1);
float4 Params : register(c0);
float4 Lift   : register(c1);
float4 Gain   : register(c2);
float4 Soft   : register(c3);
float4 BloomP : register(c4);

float4 main(float2 uv : TEXCOORD0) : COLOR
{
	float3 c = tex2D(Scene, uv).rgb;
	if (BloomP.z > 0.5)	// GX_BLOOM_DEBUG: 1 = bloom only, 2 = emissive mask (scene alpha)
		return (BloomP.z > 1.5) ? float4(tex2D(Scene, uv).aaa, 1.0) : float4(saturate(tex2D(Bloom, uv).rgb * BloomP.x), 1.0);

	// Exposure, then lift/gain (shadows/highlights tint)
	c *= Params.z;
	c = c * Gain.rgb + Lift.rgb * (1.0 - c);

	// Contrast around mid-grey
	c = (c - 0.5) * Params.y + 0.5;

	// Saturation (Rec.709 luma)
	float luma = dot(c, float3(0.2126, 0.7152, 0.0722));
	c = lerp(float3(luma, luma, luma), c, Params.x);

	// screen-style add: the glow lands around the effect, the already bright core keeps its detail instead of going white
	if (BloomP.y > 0.5)
		c += saturate(tex2D(Bloom, uv).rgb * BloomP.x) * saturate(1.0 - c);

	// Smooth vignette
	float2 d = uv - 0.5;
	float v = saturate(1.0 - dot(d, d) * Params.w * 2.0);
	c *= v;

	if (Soft.x > 0.5)
	{
		float s = 1.0 - Soft.y;
		float uw = (Soft.z - Soft.y) / s;
		float3 u = max(c - Soft.y, 0.0) / s;
		c = min(c, Soft.y) + s * (u * (1.0 + u / (uw * uw)) / (1.0 + u));
	}
	return float4(saturate(c), 1.0);
}
