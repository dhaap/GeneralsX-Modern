// GeneralsX @feature dhaap 28/12/2026 ModernCoverGrounding: pixel stage of the contact shade under the ground scatter
// (GroundCoverShadeVS). Output = a factor for the terrain colour already in the target (blend: dest x source).
// Cast shadow discs take c16.x of the light away, times the sun visibility where the sun shadow map is on (SUN_SHADOWS
// variant, GroundCoverShadeShadowPS: a stone in a building's shadow casts none); contact occlusion discs take c16.y.
// Registers: c16 x = cast shadow strength, y = contact occlusion strength, z = output exponent (1 for linear-light
// targets, 1 / 2.2 for gamma targets), c2-c9 sun shadow receiver (ShadowCommon.hlsli)
float4 ShadeParams : register(c16);

#ifdef SUN_SHADOWS
#include "ShadowCommon.hlsli"

// One bilinear 2x2 PCF, as GroundCoverPS
float ShadeSunVisibility(float3 P)
{
	float3 N = float3(0.0, 0.0, 1.0);
	float ndl = saturate(dot(N, SunShadowLight.xyz));
	float4 p = float4(P + N * SunShadowLight.w, 1.0);
	float3 sp = float3(dot(SunShadowRowU, p), dot(SunShadowRowV, p), dot(SunShadowRowZ, p));
	float z = sp.z - (SunShadowParams.y + SunShadowParams.z * (1.0 - ndl));
	float2 t = sp.xy * SunShadowFade.y - 0.5;
	float2 b = floor(t);
	float2 f = t - b;
	float d = SunShadowParams.x;
	float2 uv = (b + 0.5) * d;
	float s0 = lerp(SunShadowTap(uv, z), SunShadowTap(uv + float2(d, 0.0), z), f.x);
	float s1 = lerp(SunShadowTap(uv + float2(0.0, d), z), SunShadowTap(uv + float2(d, d), z), f.x);
	float s = lerp(s0, s1, f.y);
	float2 e = min(sp.xy, 1.0 - sp.xy);
	float fade = saturate(min(e.x, e.y) * SunShadowFade.x) * step(sp.z, 1.0);
	return (1.0 - fade * (1.0 - s)) * CloudShade(P);
}
#endif

struct PSIn
{
	float4 worldPosFog : TEXCOORD0;
	float2 shade       : TEXCOORD1;
};

float4 main(PSIn i) : COLOR0
{
	float a = saturate(i.shade.x);
	a = a * a * (3.0 - 2.0 * a);
#ifdef SUN_SHADOWS
	float vis = ShadeSunVisibility(i.worldPosFog.xyz);
#else
	float vis = 1.0;
#endif
	float f = 1.0 - a * lerp(ShadeParams.y, ShadeParams.x * vis, step(0.5, i.shade.y)) * i.worldPosFog.w;
	f = pow(max(f, 0.0), ShadeParams.z);
	return float4(f, f, f, 1.0);
}
