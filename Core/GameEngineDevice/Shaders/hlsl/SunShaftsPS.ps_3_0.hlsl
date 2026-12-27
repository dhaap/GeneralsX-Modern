// GeneralsX @feature dhaap 08/12/2026 ModernSunShafts, pass 2 (full res): blur of the half-res scattering mask along the
// screen direction of the sun rays (toward the vanishing point of the sun direction, which also covers a sun behind the
// camera or off screen: parallel shafts converge there), then a subtle composite for a (ONE, SRCALPHA) blend onto the
// post chain's source before the grade / tonemap: rgb = sun colour x phase x air amount x sunlit fraction, alpha = 1 -
// darkening x air amount x shadowed fraction (the contrast between lit and shadowed air is what reads as shafts). Symmetric, tent weighted taps: no direction bias, nothing animated.
//
// s0 = mask (half res, bilinear)
// c0 = reconstruction (SceneAOCommon.hlsli)
// c1 = (direction to the sun in view space xyz, HG g)
// c2 = (sun scatter colour rgb x strength, max add)
// c3 = (darkening of fully shadowed air, blur half length in pixels, target width, target height)
// c4 = (debug: 1 = mask (r sunlit fraction, g air amount), 1 / optical depth of a full air amount, 0, 0)
#include "SceneAOCommon.hlsli"

sampler2D MaskTex : register(s0);
float4 Recon  : register(c0);
float4 SunV   : register(c1);
float4 SunCol : register(c2);
float4 P3     : register(c3);
float4 Dbg    : register(c4);

float4 main(float2 uv : TEXCOORD0) : COLOR
{
	// vanishing point of the sun direction in homogeneous uv (inverse of SceneViewPos at depth w = -v.z)
	float w = -SunV.z;
	float3 vp = float3((SunV.x - Recon.y * w) / Recon.x, (SunV.y - Recon.w * w) / Recon.z, w);
	float2 d = (vp.xy - uv * vp.z) * P3.zw;	// pixels (sign irrelevant: symmetric blur)
	float dl = length(d);
	d = (dl > 1e-4) ? d / dl : float2(1.0, 0.0);
	float2 stepUV = d * (P3.y / 6.0) / P3.zw;

	float2 acc = 0.0;
	float wsum = 0.0;
	[unroll]
	for (int i = -6; i <= 6; ++i)
	{
		float wt = 7.0 - abs((float)i);
		acc += tex2Dlod(MaskTex, float4(uv + stepUV * i, 0.0, 0.0)).rg * wt;
		wsum += wt;
	}
	acc /= wsum;
	// sunlit fraction of the scattering air on this ray and how much air there is (normalised)
	float f = saturate(acc.x / max(acc.y, 1e-4));
	float m = saturate(acc.y * Dbg.y);

	// phase: view ray vs direction to the sun (Henyey-Greenstein relative to isotropic, softened)
	float3 dir = normalize(float3(uv.x * Recon.x + Recon.y, uv.y * Recon.z + Recon.w, -1.0));
	float g = SunV.w;
	float c = dot(dir, SunV.xyz);
	float hg = (1.0 - g * g) / pow(max(1.0 + g * g - 2.0 * g * c, 1e-3), 1.5);
	hg = min(hg, 6.0);

	if (Dbg.x > 0.5)
		return float4(f, m, 0.0, 1.0);
	float3 add = min(SunCol.rgb * (m * f * hg), SunCol.w);
	return float4(add, 1.0 - P3.x * m * (1.0 - f));
}
