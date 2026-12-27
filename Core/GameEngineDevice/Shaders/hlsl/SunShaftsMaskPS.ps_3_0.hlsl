// GeneralsX @feature dhaap 08/12/2026 ModernSunShafts, pass 1 (half res): sunlit / total scattering of the low air along each
// view ray. The ray from the camera to the opaque surface of the camera depth prepass (zfar for the sky) is clipped to the
// air layer below "top" (heights relative to the low-ground reference of ModernHeightFog) and marched in 12 steps through
// this frame's sun shadow map; density exp(-h / H). Shadowed air (behind / under tall buildings, cliffs, trees) scatters
// no sunlight, so after the directional blur of pass 2 the lit air reads as shafts and the shadowed air as gaps, whether or
// not the sun is on screen. The step offset is a fixed 4x4 Bayer pattern in screen space (no time noise: stable under TAA).
// Output: r = sunlit optical depth x gain, g = total optical depth x gain (A8R8G8B8, linear values).
//
// s0 = scene depth (full res, point), s1 = sun shadow map (R32F, point)
// c0 = reconstruction (SceneAOCommon.hlsli)
// c1 = (zfar, camera height above the reference, 0, slab height)
// c2-c4 = camera -> world rows (rotation xyz, translation w)
// c5-c7 = world -> shadow u, v, light depth rows (SunShadowMapClass receiver c4-c6)
// c8 = (edge fade scale, depth bias, density per world unit x gain, 0)
// c9 = (half-res target width, height, cloud-gap air shade (0 = off), 0)
// GeneralsX @feature dhaap 11/12/2026 ModernCloudGaps: with c9.z > 0 every march sample is also shaded by the cloud deck
// above it (along the sun ray), so lit air columns stand only under the gaps and drift with them; the surface cloud factor
// below is then skipped (the gaps already set the sunlit fraction).
#include "SceneAOCommon.hlsli"
#include "ShroudView.hlsli"	// GeneralsX @bugfix dhaap 24/12/2026 no bright shafts over the fog of war (s2, c10-c12)
#include "CloudShadow.hlsli"	// GeneralsX @feature dhaap 08/12/2026 ModernCloudShadows (s8, c60-c62)

sampler2D DepthTex  : register(s0);
sampler2D ShadowTex : register(s1);
sampler2D ShroudTex : register(s2);
float4 Recon  : register(c0);
float4 Params : register(c1);
float4 CamX   : register(c2);
float4 CamY   : register(c3);
float4 CamZ   : register(c4);
float4 ShU    : register(c5);
float4 ShV    : register(c6);
float4 ShZ    : register(c7);
float4 ShP    : register(c8);
float4 Size   : register(c9);

float Bayer4(float2 px)
{
	float2 p = fmod(floor(px), 4.0);
	float2 q = fmod(p, 2.0);
	float i2 = q.x * 2.0 + q.y * 3.0 - 4.0 * q.x * q.y;	// (0,0)=0 (1,0)=2 (0,1)=3 (1,1)=1
	float2 r = fmod(floor(p * 0.5), 2.0);
	float j2 = r.x * 2.0 + r.y * 3.0 - 4.0 * r.x * r.y;
	return (i2 * 4.0 + j2 + 0.5) / 16.0;
}

float4 main(float2 uv : TEXCOORD0) : COLOR
{
	float s = min(SceneDepthAt(DepthTex, uv), 1.0);
	float3 Pv = SceneViewPos(Recon, Params.x, uv, s);
	float4 pv = float4(Pv, 1.0);
	float3 C = float3(CamX.w, CamY.w, CamZ.w);
	float3 Pw = float3(dot(CamX, pv), dot(CamY, pv), dot(CamZ, pv));

	// air slab: from the visible surface (the low-ground reference for the sky) up to "slab" above it
	float hc = Params.y;
	float hp = hc + (Pw.z - C.z);
	float base = (s >= 0.9999) ? 0.0 : hp;
	float top = base + Params.w;
	float t0 = 0.0;
	if (hc > top)
	{
		if (hp >= top)
			return float4(0.0, 0.0, 0.0, 0.0);
		t0 = (hc - top) / (hc - hp);
	}
	float len = length(Pw - C) * (1.0 - t0);

	const int N = 12;
	float dither = Bayer4(uv * Size.xy);
	float lit = 0.0;
	float tot = 0.0;
	[unroll]
	for (int i = 0; i < N; ++i)
	{
		float t = lerp(t0, 1.0, (i + dither) / N);
		float3 X = lerp(C, Pw, t);
		float hr = saturate((lerp(hc, hp, t) - base) / Params.w);
		float w = 1.0 - 0.7 * hr;	// denser near the ground
		float4 x4 = float4(X, 1.0);
		float3 sp = float3(dot(ShU, x4), dot(ShV, x4), dot(ShZ, x4));
		float vis = step(sp.z - ShP.y, tex2Dlod(ShadowTex, float4(sp.xy, 0.0, 0.0)).r);
		float2 e = min(sp.xy, 1.0 - sp.xy);
		float fade = saturate(min(e.x, e.y) * ShP.x) * step(sp.z, 1.0);
		vis = lerp(1.0, vis, fade);
		if (Size.z > 0.0)
			vis *= 1.0 - Size.z * CloudCover(X);
		lit += w * vis;
		tot += w;
	}
	float k = ShP.z * len / N;
	// GeneralsX @feature dhaap 08/12/2026 ModernCloudShadows: under a cloud less sunlight reaches the air: lit and total scale
	// together (sunlit fraction kept, so the shadowed-air contrast does not darken the cloud shade a second time)
	if (Size.z <= 0.0)
		k *= CloudShade(Pw);
	return float4(saturate(lit * k), saturate(tot * k), 0.0, 0.0) * ((s >= 0.9999) ? 1.0 : ShroudLevelAt(ShroudTex, Pv));
}
