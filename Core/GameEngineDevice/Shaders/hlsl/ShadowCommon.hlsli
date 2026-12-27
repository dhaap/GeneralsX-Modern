// GeneralsX @feature dhaap 27/11/2026 Sun shadow map lookup shared by the SM3 receivers (Phase 2d).
// Included by MeshLitShadowPS / TerrainSM3ShadowPS (through MeshLitPS / TerrainSM3PS with SUN_SHADOWS defined).
// .hlsli so compile_shaders.sh (which compiles *.hlsl) does not compile it on its own.
//
// The map (SunShadowMapClass, sunshadowmap.cpp) is an R32F colour target holding the linear light-space depth
// in [0,1] (0 = towards the sun, cleared to 1), rendered with an orthographic light camera. Receivers project
// their world position in the pixel shader, so no vertex shader changes are needed.
//
// Registers (ShaderProgramPSRegisters / SM3_SAMPLER_SUN_SHADOW):
//   s7      sun shadow map (point sampled, clamp)
//   c2      x = 1/N (texel size), y = constant depth bias, z = slope depth bias, w = strength
//   c3      xyz = direction to the sun (normalized), w = normal offset in world units
//   c4-c6   shadow texture matrix rows: world -> u, v, light depth (texel centre offset included)
//   c7      x = edge fade scale (1 / fade width in uv), y = N, z = debug tint (GX_SUNSHADOW_DEBUG, 0 = off)
//   c8      rgb = sun (light 0) multiplier, c9 rgb = ambient / fill light multiplier (SunStrength balance)
// GeneralsX @feature dhaap 29/11/2026 c8/c9 sun/ambient balance: stronger, warmer sun and a cooler, dimmer sky
// fill while the shadow map is active, so the sun reads as the main light. SunShadowMapClass::Set_Sun_Strength
// fills them; (1,1,1) = original balance. MeshLit gets the same scales on the CPU (dx8renderer.cpp).
sampler2D SunShadowMap   : register(s7);
float4 SunShadowParams   : register(c2);
float4 SunShadowLight    : register(c3);
float4 SunShadowRowU     : register(c4);
float4 SunShadowRowV     : register(c5);
float4 SunShadowRowZ     : register(c6);
float4 SunShadowFade     : register(c7);
float4 SunBalanceSun     : register(c8);
float4 SunBalanceAmb     : register(c9);
#include "CloudShadow.hlsli"	// GeneralsX @feature dhaap 08/12/2026 ModernCloudShadows (s8, c60-c62)

float SunShadowTap(float2 uv, float z)
{
	return step(z, tex2Dlod(SunShadowMap, float4(uv, 0.0, 0.0)).r);
}

// Four point taps of one texel row with bilinear edge weights (1-f, 1, 1, f).
float SunShadowRow(float2 uv, float z, float fx)
{
	float d = SunShadowParams.x;
	return SunShadowTap(uv - float2(d, 0.0), z) * (1.0 - fx)
		+ SunShadowTap(uv, z)
		+ SunShadowTap(uv + float2(d, 0.0), z)
		+ SunShadowTap(uv + float2(2.0 * d, 0.0), z) * fx;
}

// Sun visibility at world position P with (normalized) surface normal N: 1 = lit, 1 - strength = fully shadowed.
// 4x4 point taps with bilinear weights = a 3x3 bilinear PCF kernel (smooth, no hardware comparison sampler).
float SunShadow(float3 P, float3 N)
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
	float s = SunShadowRow(uv - float2(0.0, d), z, f.x) * (1.0 - f.y)
		+ SunShadowRow(uv, z, f.x)
		+ SunShadowRow(uv + float2(0.0, d), z, f.x)
		+ SunShadowRow(uv + float2(0.0, 2.0 * d), z, f.x) * f.y;
	s *= (1.0 / 9.0);

	// Fade out towards the border of the shadow box and beyond its far end.
	float2 e = min(sp.xy, 1.0 - sp.xy);
	float fade = saturate(min(e.x, e.y) * SunShadowFade.x) * step(sp.z, 1.0);
	// GeneralsX @feature dhaap 08/12/2026 ModernCloudShadows: the moving cloud shade is part of the sun visibility
	return (1.0 - SunShadowParams.w * fade * (1.0 - s)) * CloudShade(P);
}

// GeneralsX @feature dhaap 11/12/2026 ModernShadowSoftness: PCSS-style contact-hardening sun shadows for the main
// receivers (terrain, MeshLit). Sharp where the caster touches the receiver, softer the farther the shadow falls from
// it. 1) blocker search: centre tap + 8 rotated disk taps over the widest radius give the mean blocker depth;
// 2) penumbra radius = (receiver - blocker depth) x c8.w texels, capped at c9.w; 3) below 1.5 texels the original 3x3
// bilinear kernel is used (contact: identical edge), above it 16 rotated disk taps. The kernel rotation is per pixel
// and per frame (interleaved gradient noise + c7.w), resolved by ModernTAA. c9.w = 0: plain SunShadow().
//   c7.w = frame noise offset, c8.w = radius texels per unit of normalized depth difference, c9.w = max radius (texels)
static const float2 SoftBlockerDisk[8] = {
	float2(0.354, 0.000), float2(-0.452, 0.414), float2(0.059, -0.789), float2(0.618, 0.649),
	float2(-0.981, -0.153), float2(0.793, -0.610), float2(-0.249, 0.968), float2(-0.555, -0.825) };
static const float2 SoftFilterDisk[16] = {
	float2(0.177, 0.000), float2(-0.226, 0.207), float2(0.029, -0.394), float2(0.309, 0.324),
	float2(-0.490, -0.077), float2(0.397, -0.305), float2(-0.124, 0.484), float2(-0.278, -0.412),
	float2(0.580, 0.164), float2(-0.501, 0.395), float2(0.164, -0.677), float2(0.464, 0.587),
	float2(-0.793, -0.135), float2(0.721, -0.441), float2(-0.234, 0.906), float2(-0.542, -0.796) };

float SunShadowHard(float2 spxy, float z)
{
	float2 t = spxy * SunShadowFade.y - 0.5;
	float2 b = floor(t);
	float2 f = t - b;
	float d = SunShadowParams.x;
	float2 uv = (b + 0.5) * d;
	float s = SunShadowRow(uv - float2(0.0, d), z, f.x) * (1.0 - f.y)
		+ SunShadowRow(uv, z, f.x)
		+ SunShadowRow(uv + float2(0.0, d), z, f.x)
		+ SunShadowRow(uv + float2(0.0, 2.0 * d), z, f.x) * f.y;
	return s * (1.0 / 9.0);
}

float SunShadowSoft(float3 P, float3 N, float2 vpos)
{
	float maxR = SunBalanceAmb.w;
	[branch] if (maxR <= 0.0)
		return SunShadow(P, N);

	float ndl = saturate(dot(N, SunShadowLight.xyz));
	float4 p = float4(P + N * SunShadowLight.w, 1.0);
	float3 sp = float3(dot(SunShadowRowU, p), dot(SunShadowRowV, p), dot(SunShadowRowZ, p));
	float z = sp.z - (SunShadowParams.y + SunShadowParams.z * (1.0 - ndl));
	float d = SunShadowParams.x;

	float ign = frac(52.9829189 * frac(dot(vpos + SunShadowFade.w, float2(0.06711056, 0.00583715))));
	float2 cs;
	sincos(ign * 6.2831853, cs.y, cs.x);
	float2 ax = float2(cs.x, cs.y);
	float2 ay = float2(-cs.y, cs.x);

	// 1) blocker search (centre tap keeps thin caster shadows)
	float bd = tex2Dlod(SunShadowMap, float4(sp.xy, 0.0, 0.0)).r;
	float blocked = 1.0 - step(z, bd);
	float sum = bd * blocked;
	float cnt = blocked;
	float sr = maxR * d;
	[unroll] for (int k = 0; k < 8; ++k)
	{
		float2 o = (SoftBlockerDisk[k].x * ax + SoftBlockerDisk[k].y * ay) * sr;
		float dk = tex2Dlod(SunShadowMap, float4(sp.xy + o, 0.0, 0.0)).r;
		float bk = 1.0 - step(z, dk);
		sum += dk * bk;
		cnt += bk;
	}

	float s;
	[branch] if (cnt < 0.5)
		s = 1.0;
	else if (cnt > 8.5)
		s = 0.0;
	else
	{
		// 2) penumbra width from the mean blocker depth
		float rad = min((z - sum / cnt) * SunBalanceSun.w, maxR);
		[branch] if (rad < 1.5)
			s = SunShadowHard(sp.xy, z);
		else
		{
			// 3) wide rotated disk
			float fr = rad * d;
			s = 0.0;
			[unroll] for (int j = 0; j < 16; ++j)
			{
				float2 o = (SoftFilterDisk[j].x * ax + SoftFilterDisk[j].y * ay) * fr;
				s += SunShadowTap(sp.xy + o, z);
			}
			s *= (1.0 / 16.0);
		}
	}

	float2 e = min(sp.xy, 1.0 - sp.xy);
	float fade = saturate(min(e.x, e.y) * SunShadowFade.x) * step(sp.z, 1.0);
	return (1.0 - SunShadowParams.w * fade * (1.0 - s)) * CloudShade(P);
}

// Debug view (GX_SUNSHADOW_DEBUG): shadowed areas tinted red.
float3 SunShadowDebug(float3 c, float sunVis)
{
	return lerp(c, float3(1.0, 0.0, 0.0), SunShadowFade.z * (1.0 - sunVis));
}

// GeneralsX @feature dhaap 29/11/2026 Static terrain light with the sun/ambient balance and the sun visibility
// applied (terrain, roads, bridges: the same formula everywhere so a shadow stays continuous across them).
// amb = ambient (hemispheric term included), sun = light 0 diffuse * N.L, fill = lights 1-2 diffuse * N.L.
float3 SunBalancedLight(float3 amb, float3 sun, float3 fill, float sunVis)
{
	return saturate((amb + fill) * SunBalanceAmb.rgb + sun * (SunBalanceSun.rgb * sunVis));
}
