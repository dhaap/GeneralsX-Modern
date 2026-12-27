// GeneralsX @feature dhaap 27/11/2026 SM3 water, pixel stage (ModernWater option, see W3DWater.cpp).
//
//   normal      = flat water + two scrolling layers of the water noise texture used as a height field
//                 (one-texel finite differences) + two slow procedural swells
//   water       = water texture * baked vertex shade (as the fixed-function path), tinted from a shallow to
//                 a deep colour by the water depth, lightly shaded by the waves
//   reflection  = the sky of the current time of day (reflected ray hits a virtual cloud plane), or the
//                 rendered reflection texture when one is available, distorted by the normal
//   colour      = lerp(water, reflection, Fresnel) + sun specular glints, then fog
//   alpha       = exactly the fixed-function alpha (vertex alpha + water texture alpha for map water), so
//                 the alpha blend and the destination-alpha soft shore edge behave as before.
//
// Samplers: s0 water texture (white for the sea), s1 water noise, s2 sky texture, s3 reflection texture
// (white when none). s1/s2 wrap, s3 clamps.
//
// Registers (see ShaderProgramPSRegisters):
//   c1      fog colour
//   c16     xyz = eye position (world)
//   c17     xyz = direction to the sun (normalized, 0 when there is no sun light), w = specular strength
//   c18     rgb = sun colour (terrain light 0 diffuse), w = specular exponent
//   c19     rgb = sky colour (time-of-day sky plane vertex colours), w = sky texture uv per world unit
//   c20     x = height of the virtual cloud plane above the water, yz = sky uv scroll, w = sky texture weight
//   c21     x/y = noise layer A/B uv per world unit, z = noise slope strength, w = reflection distortion
//   c22     xy = noise layer A uv scroll, zw = noise layer B uv scroll
//   c23     rgb = deep water tint (multiplies the water colour), w = 1 / depth of full tint (world units)
//   c24     x = Fresnel F0, y = reflection strength, z = reflection texture replaces the sky (0|1),
//           w = reflection texture modulates the sky (0|1, the map water target is cleared to white)
//   c25     xy = NDC lower left of the screen area held by the reflection texture, zw = 1 / its NDC size
//   c26/c27 procedural swell: xy = wave vector (radians per world unit, never zero), z = phase, w = slope
//   c28     x = river depth profile (1: depth * sin(pi * uv.z)), y = noise finite difference step (uv),
//           z = specular alpha compensation (1 for alpha blending), w = water texture uv distortion
//   c29     rgb = shallow water tint, w = water texture alpha weight (1: vertex alpha + texture alpha)
// GeneralsX @feature dhaap 30/11/2026 ModernWaterDepth (WaterDepth.hlsli, c30-c37, s6 camera depth): written on every
// map water draw, c30.x = 0 keeps the code above unchanged.
// GeneralsX @feature dhaap 29/11/2026 WaterSM3ShadowPS (SUN_SHADOWS): the sun shadow map darkens the water body a
// little and removes the sun glints in shadow (ShadowCommon.hlsli: c2-c9, s7).
#ifdef SUN_SHADOWS
#include "ShadowCommon.hlsli"
#endif
// GeneralsX @feature dhaap 30/11/2026 ModernTonemap: same highlight shoulder as the meshes (c15)
#include "Tonemap.hlsli"
#include "SkyCommon.hlsli"	// GeneralsX @feature dhaap 08/12/2026 ModernSky (c63-c70, s8)

sampler2D WaterTex   : register(s0);
sampler2D NoiseTex   : register(s1);
sampler2D SkyTex     : register(s2);
sampler2D ReflectTex : register(s3);

float4 FogColor     : register(c1);
float4 EyePos       : register(c16);
float4 SunDir       : register(c17);
float4 SunColor     : register(c18);
float4 SkyColor     : register(c19);
float4 SkyParams    : register(c20);
float4 NormalParams : register(c21);
float4 NoiseScroll  : register(c22);
float4 DeepTint     : register(c23);
float4 ReflParams   : register(c24);
float4 ReflArea     : register(c25);
float4 Wave0        : register(c26);
float4 Wave1        : register(c27);
float4 Misc         : register(c28);
float4 ShallowTint  : register(c29);
float4 WaterSpecAA  : register(c49);	// GeneralsX @feature dhaap 07/12/2026 ModernSpecularAA: x = variance scale (0 = off), y = clamp
#include "WaterDepth.hlsli"	// GeneralsX @feature dhaap 30/11/2026 ModernWaterDepth (c30-c37, s6; uses NoiseTex)
#include "WaterSSR.hlsli"	// GeneralsX @feature dhaap 30/11/2026 ModernSSR (c39-c43, s4; needs the ModernWaterDepth path)
#include "Water2.hlsli"	// GeneralsX @feature dhaap 09/12/2026 ModernWater2 (c71-c107; needs ModernWaterDepth + ModernSSR)

struct PSIn
{
	float4 color  : COLOR0;
	float4 uv     : TEXCOORD0;
	float4 world  : TEXCOORD1;
	float4 screen : TEXCOORD2;
	float4 extra  : TEXCOORD3;
};

// Height gradient of one noise layer (texel differences, bilinear filtered)
float2 noiseSlope(float2 uv)
{
	float h = tex2D(NoiseTex, uv).r;
	float hx = tex2D(NoiseTex, uv + float2(Misc.y, 0.0)).r;
	float hy = tex2D(NoiseTex, uv + float2(0.0, Misc.y)).r;
	return float2(hx - h, hy - h);
}

float2 swellSlope(float4 wave, float2 xy)
{
	return normalize(wave.xy) * (wave.w * cos(dot(wave.xy, xy) + wave.z));
}

#include "WaterSurface.hlsli"	// GeneralsX @feature dhaap 30/11/2026 ModernWaterSurface (c44-c47; uses NoiseTex, NoiseScroll)

float4 main(PSIn i) : COLOR
{
	float3 worldPos = i.world.xyz;

	// ---- surface normal ----
	float2 slope = noiseSlope(worldPos.xy * NormalParams.x + NoiseScroll.xy);
	slope += noiseSlope(worldPos.xy * NormalParams.y + NoiseScroll.zw);
	slope *= NormalParams.z;
	slope += swellSlope(Wave0, worldPos.xy);
	slope += swellSlope(Wave1, worldPos.xy);

	// GeneralsX @feature dhaap 30/11/2026 ModernWaterDepth: thickness of the water column under this pixel and a
	// distance fade of the wave slopes (cuts the repeating ripple pattern towards the horizon).
	WaterDepthInfo wd = WaterDepthSample(i.screen, worldPos, EyePos.xyz);
	slope *= wd.waveScale;
	// GeneralsX @feature dhaap 30/11/2026 ModernWaterSurface: small drifting procedural ripples
	float2 ripple = float2(0.0, 0.0);
	[branch] if (SurfOn.x > 0.5)
	{
		ripple = WaterSurfRipples(worldPos.xy) * wd.waveScale;
		slope += ripple;
	}
	// GeneralsX @feature dhaap 09/12/2026 ModernWater2: ring waves and foam of the wake / splash points
	float wakeFoam = 0.0;
	[branch] if (W2On.x > 0.5 && W2Wake.x > 0.5)
	{
		float3 wk = Water2Wakes(worldPos.xy);
		slope += wk.xy;
		ripple += wk.xy;
		wakeFoam = wk.z;
	}
	float3 n = normalize(float3(-slope, 1.0));

	float3 v = normalize(EyePos.xyz - worldPos);
	float ndv = saturate(dot(n, v));

	// ---- water body colour ----
	float4 albedo = tex2D(WaterTex, i.uv.xy + n.xy * Misc.w);
	// GeneralsX @feature dhaap 27/11/2026 Soften the legacy whitecap texture (it tiles visibly and looks busy):
	// blend towards a blurred mip; lighting/normals now carry the surface detail.
	albedo.rgb = lerp(albedo.rgb, tex2Dbias(WaterTex, float4(i.uv.xy, 0.0, 3.0)).rgb, 0.65);
	float3 water = albedo.rgb * i.color.rgb;
	float depth = i.extra.x * lerp(1.0, sin(saturate(i.uv.z) * 3.14159265), Misc.x);
	float deep = saturate(depth * DeepTint.w);
	deep = deep * (2.0 - deep);
	if (WaterDepthOn.x > 0.5)
		water *= WaterAbsorbTint(wd.thickness);
	else
		water *= lerp(ShallowTint.rgb, DeepTint.rgb, deep);
	// GeneralsX @feature dhaap 25/12/2026 the depth tint greyed the map's water colour; c49.z gives it back (0 = unchanged)
	water = max(lerp(dot(water, float3(0.2126, 0.7152, 0.0722)).xxx, water, 1.0 + WaterSpecAA.z), 0.0);
	// gentle wave shading relative to a flat surface
	water *= 1.0 + 0.35 * (dot(n, SunDir.xyz) - SunDir.z);

	// ---- reflection ----
	float3 r = reflect(-v, n);
	float rz = max(r.z, 0.1);
	float2 skyUV = (worldPos.xy + r.xy * (SkyParams.x / rz)) * SkyColor.w + SkyParams.yz;
	float3 cloud = tex2D(SkyTex, skyUV).rgb;
	float3 sky = SkyColor.rgb * lerp(float3(1.0, 1.0, 1.0), cloud, SkyParams.w * saturate(r.z * 3.0));
	if (SurfOn.x > 0.5)
		sky = WaterSurfSky(sky, FogColor.rgb, r.z);	// GeneralsX @feature dhaap 30/11/2026 ModernWaterSurface
	// GeneralsX @feature dhaap 08/12/2026 ModernSky: the same gradient sky + cloud layer as the sky behind the world, seen
	// along a calmer reflection (a third of the ripple tilt: soft mirrored clouds, no sparkling cloud edges; the ripples
	// still modulate the reflection below)
	[branch] if (SkyZenith.w > 0.5)
	{
		float3 rs = lerp(float3(-v.xy, v.z), r, 0.35);
		sky = ModernSkyColor(worldPos, normalize(float3(rs.xy, max(rs.z, 0.02))));
	}

	float2 ndc = i.screen.xy / i.screen.z;
	float2 reflUV = (ndc - ReflArea.xy) * ReflArea.zw;
	reflUV.y = 1.0 - reflUV.y;
	float3 reflTex = tex2D(ReflectTex, reflUV + n.xy * NormalParams.w).rgb;
	float3 refl = lerp(sky, reflTex, ReflParams.z) * lerp(float3(1.0, 1.0, 1.0), reflTex, ReflParams.w);

	// GeneralsX @feature dhaap 30/11/2026 ModernSSR: screen-space reflection of the opaque scene over the sky term
	[branch] if (WaterDepthOn.x > 0.5 && WaterSSROn.x > 0.5)
	{
		// GeneralsX @feature dhaap 30/11/2026 ModernWaterSurface: the ray ignores the ripples and follows a calmer large
		// wave normal (a coherent mirrored bank instead of blobs); the ripples distort the lookup instead and lower the
		// confidence where they are strong (no shimmering hits)
		float3 ns = normalize(float3(-(slope - ripple) * lerp(0.35, 0.12, SurfOn.x), 1.0));
		float3 rd = reflect(-v, ns);
		rd.z = max(rd.z, 0.02);
		float4 ssr = WaterSSR(worldPos, normalize(rd), i.screen.xy / max(i.screen.z, 1.0) * 1000.0, EyePos.xyz,
			ripple * SurfSky.w);
		ssr.a *= 1.0 - 0.6 * saturate(length(ripple) * 8.0) * SurfOn.x;
		refl = lerp(refl, ssr.rgb, ssr.a * saturate(WaterSSROn.w));
		if (WaterSSROn.w > 1.5)
			return float4(lerp(float3(0.0, 0.0, 0.3), ssr.rgb, ssr.a), 1.0);	// GX_SSR_DEBUG: hits only (blue = miss)
	}

	if (SurfOn.x > 0.5)
	{	// GeneralsX @feature dhaap 30/11/2026 ModernWaterSurface: ripple facets tilted towards the horizon reflect a
		// brighter part of the sky (and of the mirrored bank), facets tilted up a darker part
		float3 rc = reflect(-v, normalize(float3(-(slope - ripple), 1.0)));
		refl *= clamp(1.0 + (rc.z - r.z) * SurfSky.z, 0.55, 1.6);
	}
	float m = 1.0 - ndv;
	float fresnel = saturate((ReflParams.x + (1.0 - ReflParams.x) * m * m * m) * ReflParams.y);
	if (SurfOn.x > 0.5)
		fresnel = WaterSurfFresnel(ndv);	// GeneralsX @feature dhaap 30/11/2026 ModernWaterSurface (Schlick)

	// ---- sun glints ----
	float3 h = normalize(SunDir.xyz + v);
	float spec = pow(saturate(dot(n, h)), SunColor.w) * SunDir.w;
	if (SurfOn.x > 0.5)
	{	// GeneralsX @feature dhaap 30/11/2026 ModernWaterSurface: sharp clamped glint + weak broad sheen
		float nh = saturate(dot(n, h));
		spec = (min(pow(nh, SurfSun.x) * SurfSun.y, 3.0) + 0.05 * pow(nh, 24.0)) * saturate(SunDir.w * 10.0);
	}
	// GeneralsX @feature dhaap 07/12/2026 ModernSpecularAA (c49.x = 0 = off: the glint above, unchanged): the ripple / wave
	// normal varies within a pixel towards the horizon, so the sharp sun glint sparkles on and off between frames. The
	// screen-space normal variance widens the lobe (power -> alpha^2 = 2 / (p + 2) + variance) and the peak drops by the same
	// ratio (energy kept), i.e. distant glints become a steady sheen.
	[branch] if (WaterSpecAA.x > 0.0)
	{
		float3 dnx = ddx(n);
		float3 dny = ddy(n);
		float var = min(WaterSpecAA.x * (dot(dnx, dnx) + dot(dny, dny)), WaterSpecAA.y);
		float nh = saturate(dot(n, h));
		float p0 = (SurfOn.x > 0.5) ? SurfSun.x : SunColor.w;
		float p1 = max(2.0 / (2.0 / (p0 + 2.0) + var) - 2.0, 1.0);
		float k = (p1 + 2.0) / (p0 + 2.0);
		if (SurfOn.x > 0.5)
			spec = (min(pow(nh, p1) * SurfSun.y * k, 3.0) + 0.05 * pow(nh, 24.0)) * saturate(SunDir.w * 10.0);
		else
			spec = pow(nh, p1) * k * SunDir.w;
	}

#ifdef SUN_SHADOWS
	// Flat water normal for the lookup (the waves only perturb shading); 1 = lit, 0.1 = full shadow.
	float sunVis = SunShadow(worldPos, float3(0.0, 0.0, 1.0));
	float shade = 1.0 - sunVis;
	spec *= sunVis;
	water *= 1.0 - 0.45 * shade;
	refl *= 1.0 - 0.2 * shade;
#endif

	// ---- combine (the fixed-function alpha is kept as is) ----
	float shroud = i.extra.y;
	float alpha = saturate(i.color.a + albedo.a * ShallowTint.w);
	// GeneralsX @feature dhaap 30/11/2026 ModernWaterSurface: the reflection is a layer over the (partly transparent)
	// water body with coverage = Fresnel, so it is not thinned out by the water alpha
	bool surf = SurfOn.x > 0.5;
	float4 w2Bottom = float4(0.0, 0.0, 0.0, 0.0);	// GeneralsX @feature dhaap 09/12/2026 ModernWater2 refracted bottom
	float3 c = surf ? water : lerp(water, refl * shroud, fresnel);
	if (WaterDepthOn.x > 0.5)
	{
		// GeneralsX @feature dhaap 30/11/2026 ModernWaterDepth: thickness alpha, then glints, wet band and shore foam
		alpha = WaterDepthAlpha(alpha, wd.thickness);
		// GeneralsX @feature dhaap 09/12/2026 ModernWater2: refracted bottom with caustics under the water body
		[branch] if (W2On.x > 0.5)
			w2Bottom = Water2Refract(i.screen, worldPos, EyePos.xyz, slope, wd.thickness, SunColor.rgb * saturate(SunDir.w * 10.0) * shroud, SunDir.xyz);
		if (surf)
			WaterLayerOver(c, alpha, refl * shroud, fresnel * saturate(wd.thickness * 2.0));
		c += SunColor.rgb * (spec * shroud * lerp(1.0, 1.0 / max(alpha, 0.35), Misc.z)) * saturate(wd.thickness * 2.0);
		WaterDepthShore(c, alpha, wd.thickness, worldPos, shroud);
		// GeneralsX @feature dhaap 09/12/2026 ModernWater2: shoreward foam bands and wake foam (lit like the shore)
		[branch] if (W2On.x > 0.5)
		{
			float foam = max(Water2ShoreFoam(wd.thickness, worldPos.xy, W2On.w), wakeFoam * W2WakeF.x *
				smoothstep(0.3, 0.75, tex2D(NoiseTex, worldPos.xy * (1.0 / 6.0) + W2On.w * 0.02).r + wakeFoam * 0.3));
#ifdef SUN_SHADOWS
			foam *= saturate(wd.thickness * 4.0);
			WaterLayerOver(c, alpha, WaterShoreLight.rgb * shroud * (0.55 + 0.45 * sunVis), foam);
#else
			WaterLayerOver(c, alpha, WaterShoreLight.rgb * shroud, foam * saturate(wd.thickness * 4.0));
#endif
		}
		// GeneralsX @feature dhaap 30/11/2026 ModernWaterSurface: thin animated contact foam at the waterline
		if (SurfOn.x > 0.5 && WaterDepthMisc.y < 0.5)
			WaterLayerOver(c, alpha, WaterShoreLight.rgb * shroud, WaterSurfContactFoam(wd.thickness, worldPos.xy, WaterShoreLight.w));
	}
	else
	{
		if (surf)
			WaterLayerOver(c, alpha, refl * shroud, fresnel);
		c += SunColor.rgb * (spec * shroud * lerp(1.0, 1.0 / max(alpha, 0.35), Misc.z));
	}

#ifdef SUN_SHADOWS
	c = SunShadowDebug(c, sunVis);
#endif
	c = TonemapOptional(c);
	// ps_3_0 gets no fixed-function fog
	c = lerp(FogColor.rgb, c, i.world.w);
	// GeneralsX @feature dhaap 09/12/2026 ModernWater2: the refracted bottom goes under the finished water (after fog
	// and tonemap: the opaque copy has both already)
	if (W2On.x > 0.5)
		Water2Under(c, alpha, w2Bottom);
	return float4(c, alpha);
}
