// GeneralsX @feature dhaap 07/12/2026 ModernHDR bloom bright pass: full-res RGBA16F scene -> half-res RGBA16F, from real
// (linear) HDR values. Two sources of glow:
//  - the ModernBloom emissive mask in the scene alpha (additive effects only: explosions, muzzle flashes, tracers; the
//    ground-aligned / dim additive particles never write it, see ShaderClass::Set_Emissive_Suppressed and SoftParticlePS),
//    masked colour boosted as before;
//  - anything hot enough on its own (stacked additive layers, specular on metal) above c2.x linear: no mask needed.
// Soft knee threshold, 4 bilinear taps with Karis weights as BloomPrefilterPS.
//   c0 = (1 / source width, 1 / source height, 0, 0)
//   c1 = (boost, threshold, knee, mask gain)
//   c2 = (hot threshold, 1 / hot range, 0, 0)
#include "HDRCommon.hlsli"
sampler2D Scene : register(s0);
float4 Texel  : register(c0);
float4 Bright : register(c1);
float4 Hot    : register(c2);

float3 BrightTap(float2 uv, out float w)
{
	float4 s = tex2D(Scene, uv);
	float3 lin = SceneToLinear(s.rgb);
	float l0 = max(lin.r, max(lin.g, lin.b));
	float weight = max(saturate(s.a * Bright.w) * Bright.x, saturate((l0 - Hot.x) * Hot.y));
	float3 e = lin * weight;
	float l = max(e.r, max(e.g, e.b));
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
