// GeneralsX @feature dhaap 28/12/2026 ModernParticleCannon: short electric arcs jumping from the strike to the ground.
// Ribbons built on the CPU in clip space: uv.x = across (-1..1), uv.y = view depth / zfar. Blended (ONE, ONE).
#include "SceneAOCommon.hlsli"
sampler2D DepthTex : register(s0);
float4 Tint   : register(c0);	// rgb, w = zfar
float4 Screen : register(c1);	// 1 / width, 1 / height

float4 main(float2 uv : TEXCOORD0, float2 vpos : VPOS) : COLOR
{
	float s = SceneDepthAt(DepthTex, (vpos + 0.5) * Screen.xy);
	float seen = saturate((s - uv.y) * Tint.w * 0.5 + 1.0);
	float x = abs(uv.x);
	float hot = exp(-x * x * 40.0);
	float glow = exp(-x * 4.5) * (1.0 - x);
	float3 c = (float3(1.0, 1.0, 1.0) * hot * 1.6 + Tint.rgb * glow * 0.55) * seen;
	return float4(c * (Tint.r + Tint.g + Tint.b > 0.0 ? 1.0 : 0.0), saturate(hot * seen * 0.4));
}
