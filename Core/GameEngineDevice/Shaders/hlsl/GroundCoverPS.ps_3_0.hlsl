// GeneralsX @feature dhaap 10/12/2026 ModernGroundCover (roadmap G1): pixel stage of the instanced ground scatter.
// The terrain lights (same inputs and sun / ambient balance as TerrainSM3PS) are summed per vertex in GroundCoverVS; here:
// the sun shadow map + cloud shade (SUN_SHADOWS, a 2x2 PCF), the tonemap shoulder, fog and the shroud (the terrain's
// shroud pass only covers the terrain triangles). Variants: SUN_SHADOWS, HDR_LINEAR, GBUF_OUT (GroundCover*PS twins).
// Registers:
//   s0      shroud texture (W3DShroud, clamp)
//   c1      fog colour      c2-c9 sun shadow receiver (ShadowCommon.hlsli)   c13 G-buffer depth row   c15 tonemap
//   c16     x = shroud on, y = extra wet darkening (the share WeatherWetPS leaves out for mesh-class pixels)
sampler2D ShroudTex : register(s0);

float4 FogColor  : register(c1);
float4 Flags     : register(c16);

#ifdef SUN_SHADOWS
#include "ShadowCommon.hlsli"
#endif
#include "Tonemap.hlsli"
#include "GBufCommon.hlsli"

struct PSIn
{
	float4 worldPosFog : TEXCOORD0;
	float4 normalHard  : TEXCOORD1;
	float4 shroudAo    : TEXCOORD2;
	float4 albedo      : COLOR0;
	float3 ambFill     : TEXCOORD3;
	float3 sunLight    : TEXCOORD4;
};

#ifdef SUN_SHADOWS
// Cheaper sun visibility for the many small scatter pixels: one bilinear 2x2 PCF (4 taps) instead of the 4x4 kernel of
// SunShadow(); same projection, bias, border fade and cloud shade.
float GroundCoverSunShadow(float3 P, float3 N)
{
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
	return (1.0 - SunShadowParams.w * fade * (1.0 - s)) * CloudShade(P);
}
#endif

GX_PS_MAIN
{
	float3 P = i.worldPosFog.xyz;
	float3 N = normalize(i.normalHard.xyz);
#ifdef SUN_SHADOWS
	float sunVis = GroundCoverSunShadow(P, N.z > 0.0 ? N : float3(0.0, 0.0, 1.0));
	float3 light = i.ambFill * SunBalanceAmb.rgb + i.sunLight * (SunBalanceSun.rgb * sunVis);
#else
	float3 light = i.ambFill + i.sunLight;
#endif
#ifdef HDR_LINEAR
	float3 c = GXLIN(i.albedo.rgb) * light;
#else
	float3 c = i.albedo.rgb * saturate(light);
#endif
	c *= 1.0 - Flags.y * (0.35 + 0.65 * N.z * N.z);	// same up-facing soak profile as WeatherWetPS
	c = TonemapOptional(c);
	c = lerp(FogColor.rgb, c, i.worldPosFog.w);
	if (Flags.x > 0.5)
	{
		float3 shroud = tex2D(ShroudTex, i.shroudAo.xy).rgb;
		clip(max(shroud.r, max(shroud.g, shroud.b)) - 0.12);	// GeneralsX @bugfix dhaap 24/12/2026 no black specks in the unexplored mist
		c *= shroud;
	}
#ifdef SUN_SHADOWS
	c = SunShadowDebug(c, sunVis);
#endif
	GX_PS_RETURN(float4(c, 1.0), N, P, 0.62)	// class 0.62: a mesh for every pass (> 0.55, TAA > 0.6, no metal), skipped by GroundBlendPS
}
