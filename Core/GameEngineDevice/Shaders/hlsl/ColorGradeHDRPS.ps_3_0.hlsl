// GeneralsX @feature dhaap 07/12/2026 ModernHDR tonemap + grade: RGBA16F scene (sRGB-encoded HDR) -> 8-bit grade target.
//   linear = decode(scene) + bloom x intensity       (bloom: real HDR values, half res RGBA16F)
//   linear x= base exposure x 2^auto                 (auto: 1x1 adapted log2 exposure, ExposureAdaptPS)
//   ACES fit (Narkowicz) normalised to a white point, with a toe gamma that keeps the shadows of the original art,
//   per channel (filmic highlight desaturation) blended with the max-channel curve (hue kept), then the sRGB encode,
//   then the existing grade (lift/gain, contrast, saturation, vignette) in display space as ColorGrade.ps_3_0.
// c0 = (saturation, contrast, unused, vignette)  c1 = lift  c2 = gain
// c4 = (bloom intensity, bloom on, debug (1 bloom, 2 mask, 3 exposure heat), 0)
// c5 = (base exposure, white point (linear), toe gamma, hue keep)
// c6 = (auto exposure on, 0, 0, 0)
// c7 = ModernTimeOfDay night look (strength (0 = off), luminance low / high of the fade-out, 0), c8 rgb = night tint (luma 1)
// s0 scene, s1 bloom, s2 1x1 exposure (r = log2 multiplier)
#include "HDRCommon.hlsli"
sampler2D Scene    : register(s0);
sampler2D Bloom    : register(s1);
sampler2D Exposure : register(s2);
float4 Params : register(c0);
float4 Lift   : register(c1);
float4 Gain   : register(c2);
float4 BloomP : register(c4);
float4 Tone   : register(c5);
float4 Auto   : register(c6);
float4 NightP : register(c7);
float4 NightTint : register(c8);

float3 ACESFit(float3 x)
{
	return x * (2.51 * x + 0.03) / (x * (2.43 * x + 0.59) + 0.14);
}

float ACESFit1(float x)
{
	return x * (2.51 * x + 0.03) / (x * (2.43 * x + 0.59) + 0.14);
}

float4 main(float2 uv : TEXCOORD0) : COLOR
{
	float4 s = tex2D(Scene, uv);
	if (BloomP.z > 0.5)	// GX_BLOOM_DEBUG / GX_HDR_DEBUG
	{
		if (BloomP.z > 2.5)
			return float4(saturate(tex2D(Exposure, float2(0.5, 0.5)).r * 0.5 + 0.5).xxx, 1.0);
		return (BloomP.z > 1.5) ? float4(s.aaa, 1.0) : float4(LinearToSRGB(saturate(tex2D(Bloom, uv).rgb * BloomP.x)), 1.0);
	}
	float3 c = SceneToLinear(s.rgb);
	if (BloomP.y > 0.5)
		c += tex2D(Bloom, uv).rgb * BloomP.x;

	float ev = (Auto.x > 0.5) ? tex2D(Exposure, float2(0.5, 0.5)).r : 0.0;
	c *= Tone.x * exp2(ev);
	// GeneralsX @feature dhaap 08/12/2026 ModernTimeOfDay: night vision look. Dim colours shift toward a cool, less
	// saturated tint at their own luminance (no brightness change); bright pixels (window / head lights, fire, explosions)
	// keep their colour, so lights read warm against the moonlit scene
	[branch] if (NightP.x > 0.0)
	{
		float L = dot(c, float3(0.2126, 0.7152, 0.0722));
		float k = NightP.x * (1.0 - smoothstep(NightP.y, NightP.z, L));
		c = lerp(c, L * NightTint.rgb, k);
	}

	// ACES fit, normalised so that the white point maps to 1; the toe gamma (< 1) lifts the ACES toe back towards the
	// original shadow levels, the shoulder stays
	float invW = 1.0 / ACESFit1(Tone.x * Tone.y);
	float3 perChannel = pow(saturate(ACESFit(c) * invW), Tone.z);
	float m = max(c.r, max(c.g, c.b));
	float3 maxChannel = c * (pow(saturate(ACESFit1(m) * invW), Tone.z) / max(m, 1e-5));
	float3 t = lerp(perChannel, saturate(maxChannel), Tone.w);
	// display-referred from here on (same order as ColorGrade.ps_3_0, without its exposure / soft shoulder)
	c = LinearToSRGB(t);

	c = c * Gain.rgb + Lift.rgb * (1.0 - c);
	c = (c - 0.5) * Params.y + 0.5;
	float luma = dot(c, float3(0.2126, 0.7152, 0.0722));
	c = lerp(float3(luma, luma, luma), c, Params.x);

	float2 d = uv - 0.5;
	float v = saturate(1.0 - dot(d, d) * Params.w * 2.0);
	c *= v;
	return float4(saturate(c), 1.0);
}
