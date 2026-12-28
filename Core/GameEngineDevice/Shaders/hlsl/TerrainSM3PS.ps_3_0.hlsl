// GeneralsX @feature dhaap 27/11/2026 SM3 terrain base pass pixel shader (ST_TERRAIN_SM3, ModernTerrainShader).
//
// One pass replaces the base terrain pass (terrain.pso / terrainnoise*.pso or the 2/3-pass fixed-function
// fallback):  colour = lerp(base tile, blend tile, vertex alpha) * lighting * cloud * light map, then fog.
//
// Lighting: the CPU still bakes the full vertex lighting into the vertex colour (ambient + global sun
// lights + dynamic lights, clamped, darkened under water). We re-evaluate the static global lighting per
// pixel from a smooth normal (bilinear interpolation of the per-vertex normals stored in a normal map
// that W3DShaderManager builds from the height map) and rescale the vertex colour by
//     ratio = L(pixel normal) / bilerp(L(vertex normals))
// so dynamic lights, the underwater fade and debug tints in the vertex colour are kept, while the
// Gouraud triangle/diamond pattern of the static lighting disappears. Ambient gets a gentle hemispheric
// term (slopes receive a bit less sky light) and the albedo a gentle local-contrast micro detail.
//
// Samplers: s0/s1 terrain atlas (base/blend uv), s2 cloud map, s3 light/noise map, s4 normal map
// (point sampled, one texel per height map vertex, rgb = normal * 0.5 + 0.5).
//
// Registers (see ShaderProgramPSRegisters):
//   c0      terrain ambient (global light 0 ambient, as doTheLight)
//   c1      fog colour
//   c16     x = cloud on, y = light map on, z = micro detail strength, w = hemispheric ambient strength
//   c17-c19 light ray of global light 0..2 (= -m_terrainLightPos, not normalized, as doTheLight)
//   c20-c22 diffuse of global light 0..2 (0 for unused lights)
//   c23     x = 1/MAP_XY_FACTOR, y = height map border, z = 1/normal map width, w = 1/normal map height
//   c24     x = cloud/noise uv scale, y/z = cloud scroll offset, w = per-pixel lighting strength (0..1)
//   c25-c26 ModernTerrainSlopes (TerrainSlopes.hlsli), c27-c30 ModernTerrainVariation (TerrainVariation.hlsli)
//   c31     ModernFoliageAA (magnification fade of the detail relief)
//   c32     x/y = atlas u/v per world unit (one tile per height map cell), z = largest uv footprint (2^max LOD texels / atlas width), w = 1: seam-safe atlas lookups
sampler2D AtlasBase  : register(s0);
sampler2D AtlasBlend : register(s1);
sampler2D CloudMap   : register(s2);
sampler2D LightMap   : register(s3);
sampler2D NormalMap  : register(s4);

float4 Ambient      : register(c0);
float4 FogColor     : register(c1);
float4 Flags        : register(c16);
float4 LightRay0    : register(c17);
float4 LightRay1    : register(c18);
float4 LightRay2    : register(c19);
float4 LightDiff0   : register(c20);
float4 LightDiff1   : register(c21);
float4 LightDiff2   : register(c22);
float4 NormalParams : register(c23);
float4 CloudParams  : register(c24);
// GeneralsX @feature dhaap 30/11/2026 ModernFoliageAA: x = on, y = atlas width, z/w = relief fade texels-per-pixel range
float4 FoliageAA    : register(c31);
// GeneralsX @bugfix dhaap 30/11/2026 Seam-safe atlas sampling (always written by TerrainSM3Shader): see AtlasGrad.
float4 AtlasParams  : register(c32);
#ifdef TERRAIN_SLOPES
#include "TerrainSlopes.hlsli"
#endif
// GeneralsX @feature dhaap 27/11/2026 SUN_SHADOWS (TerrainSM3ShadowPS): global light 0 (the sun) loses its
// diffuse share where the sun shadow map says it is occluded; c2-c7 / s7 see ShadowCommon.hlsli.
#ifdef SUN_SHADOWS
#include "ShadowCommon.hlsli"
#endif
// GeneralsX @feature dhaap 30/11/2026 ModernTonemap: same highlight shoulder as the meshes (c15)
#include "Tonemap.hlsli"
// GeneralsX @feature dhaap 30/11/2026 ModernTerrainVariation: macro albedo variation + soft cloud shade (c27-c30)
#include "TerrainVariation.hlsli"
#include "GBufCommon.hlsli"	// GeneralsX @feature dhaap 07/12/2026 ModernGBuffer
// GeneralsX @feature dhaap 08/12/2026 ModernTerrainMaterials: PBR material sets (c33-c39, s9-s15)
#include "TerrainMaterials.hlsli"
#include "TerrainTransitions.hlsli"	// GeneralsX @feature dhaap 10/12/2026 ModernTerrainTransitions
#include "TerrainBorders.hlsli"	// GeneralsX @feature dhaap 28/12/2026 ModernTerrainBorders (c46-c48, s5)

struct PSIn
{
	float4 diffuse : COLOR0;
	float4 uv      : TEXCOORD0;
	float4 world   : TEXCOORD1;
#ifdef SUN_SHADOWS
	float2 vpos        : VPOS;	// GeneralsX @feature dhaap 11/12/2026 ModernShadowSoftness (kernel rotation)
#endif
};

#ifdef HDR_LINEAR
// GeneralsX @feature dhaap 07/12/2026 ModernHDR (HDR_LINEAR): the same global lights in linear light
float3 sunDiffuseLin(float3 n)
{
	float3 l = GXLIN(LightDiff0.rgb) * saturate(dot(LightRay0.xyz, n));
	l += GXLIN(LightDiff1.rgb) * saturate(dot(LightRay1.xyz, n));
	l += GXLIN(LightDiff2.rgb) * saturate(dot(LightRay2.xyz, n));
	return l;
}
#endif

float3 sunDiffuse(float3 n)
{
	float3 l = LightDiff0.rgb * saturate(dot(LightRay0.xyz, n));
	l += LightDiff1.rgb * saturate(dot(LightRay1.xyz, n));
	l += LightDiff2.rgb * saturate(dot(LightRay2.xyz, n));
	return l;
}

// Same formula as BaseHeightMapRenderObjClass::doTheLight for the global lights.
float3 vertexLight(float3 n)
{
	return saturate(Ambient.rgb + sunDiffuse(n));
}

float3 decodeNormal(float2 uv)
{
	return tex2Dlod(NormalMap, float4(uv, 0.0, 0.0)).rgb * 2.0 - 1.0;
}

// GeneralsX @feature dhaap 28/12/2026 ModernTerrainBorders: xyz = normal, w = border warp permission of the vertex
float4 decodeNormalPerm(float2 uv)
{
	float4 t = tex2Dlod(NormalMap, float4(uv, 0.0, 0.0));
	return float4(t.rgb * 2.0 - 1.0, t.a);
}

// GeneralsX @bugfix dhaap 30/11/2026 Terrain tile grid. Neighbouring height map cells sample unrelated atlas tiles,
// so the implicit uv derivatives of a 2x2 pixel quad that straddles a cell edge jump by a whole tile: the sampler then
// picks the coarsest mips (an average of the whole atlas page) and the fwidth-based relief taps / magnification fade
// see the same spike, drawing a thin light/dark line along every tile edge. The expected derivative follows from the
// world position (one tile per cell); a derivative far larger than that is a seam and is replaced by the world one.
// The LOD is also capped (AtlasParams.z, mip 1: with mip 2 a faint dark line remained on every other cell row).
float2 AtlasGrad(float2 g, float3 dw)
{
	float2 gw = float2(dw.x * AtlasParams.x, dw.y * AtlasParams.y);
	float expect = length(dw) * max(AtlasParams.x, AtlasParams.y);
	return (dot(g, g) > 16.0 * expect * expect) ? gw : g;
}

struct AtlasGrads
{
	float4 gx;	// ddx of base uv (xy) and blend uv (zw)
	float4 gy;
};

AtlasGrads AtlasGradients(PSIn i)
{
	AtlasGrads r;
	float3 dwx = ddx(i.world.xyz);
	float3 dwy = ddy(i.world.xyz);
	float4 gx = ddx(i.uv);
	float4 gy = ddy(i.uv);
	r.gx = float4(AtlasGrad(gx.xy, dwx), AtlasGrad(gx.zw, dwx));
	r.gy = float4(AtlasGrad(gy.xy, dwy), AtlasGrad(gy.zw, dwy));
	// LOD cap: shrink both gradients together so the larger one is at most AtlasParams.z (2^maxLod texels, in uv).
	float m = max(max(length(r.gx.xy), length(r.gy.xy)), max(length(r.gx.zw), length(r.gy.zw)));
	float cap = AtlasParams.z;
	float s = m > cap ? cap / m : 1.0;
	r.gx *= s;
	r.gy *= s;
	return r;
}

GX_PS_MAIN	// GeneralsX @feature dhaap 07/12/2026 ModernGBuffer (GBufCommon.hlsli)
{
	const float3 lumaW = float3(0.299, 0.587, 0.114);
	bool seamSafe = AtlasParams.w > 0.5;
	AtlasGrads ag = AtlasGradients(i);
	float3 dwxB = ddx(i.world.xyz);
	float3 dwyB = ddy(i.world.xyz);

	// GeneralsX @feature dhaap 08/12/2026 ModernTerrainMaterials: the smooth normal is needed before the albedo now
	// Per-vertex normals around this pixel (texel centre = height map vertex).
	float2 f = i.world.xy * NormalParams.x + NormalParams.y;
	float2 fr = frac(f);
	float2 uvA = (f - fr + 0.5) * NormalParams.zw;
	float4 np00 = decodeNormalPerm(uvA);
	float4 np10 = decodeNormalPerm(uvA + float2(NormalParams.z, 0.0));
	float4 np01 = decodeNormalPerm(uvA + float2(0.0, NormalParams.w));
	float4 np11 = decodeNormalPerm(uvA + NormalParams.zw);
	float3 n00 = np00.xyz;
	float3 n10 = np10.xyz;
	float3 n01 = np01.xyz;
	float3 n11 = np11.xyz;

	// GeneralsX @feature dhaap 28/12/2026 ModernTerrainBorders: the two tile layers and the blend mask of a world-space
	// warped cell (c46 x = 0 or permission 0: the interpolated uvs and the vertex alpha, unchanged)
	float4 uv = i.uv;
	float blendV = i.diffuse.a;
	bool borderOn = false;
	{
		float perm = lerp(lerp(np00.w, np10.w, fr.x), lerp(np01.w, np11.w, fr.x), fr.y);
		TBorderResult tb = TerrainBorder(f, i.world.xy, perm, max(length(dwxB.xy), length(dwyB.xy)));
		if (tb.on > 0.5)
		{
			borderOn = true;
			uv = tb.uv;
			blendV = lerp(blendV, tb.alpha, saturate(perm * 8.0));
			// gradients from the world position (the computed uvs jump at cell and class-block edges): half a tile per cell
			float2 uvw = TBorderA.zw * (0.5 * NormalParams.x);
			float2 gx = float2(dwxB.x, -dwxB.y) * uvw;
			float2 gy = float2(dwyB.x, -dwyB.y) * uvw;
			float m = max(length(gx), length(gy));
			float sc = m > AtlasParams.z ? AtlasParams.z / m : 1.0;
			ag.gx = float4(gx, gx) * sc;
			ag.gy = float4(gy, gy) * sc;
		}
	}
	// The warp stretches the one-cell alpha ramp where its gradient runs against the ramp (up to several cells wide:
	// a smeared border). Rescale around 0.5 by the ramp's slope on screen so the band is never wider than one cell; where the warp squeezed the ramp it is left alone.
	{
		float pxW = max(length(dwxB.xy), length(dwyB.xy));
		float slope = length(float2(ddx(blendV), ddy(blendV))) / max(pxW, 1e-4);	// alpha per world unit
		if (borderOn)
			blendV = saturate(0.5 + (blendV - 0.5) / clamp(slope / NormalParams.x, 0.04, 1.0));
	}
	// The edge frays (coverage noise, TerrainTransitions.hlsli) only between two different materials (grass into sand,
	// sand into rock). A blend inside one material (two grass tiles, two sands) is a soft tonal patch: fraying it into
	// hard-edged pieces showed the cell shape (blind critics, 0 of 3), so it keeps the stock noise.
	float fray = 0.0;
	[branch] if (borderOn && TMatParams.x > 0.5)
	{
		TMatLayer fl0 = TMatReadId(uv.xy);
		TMatLayer fl1 = TMatReadId(uv.zw);
		if (abs(fl0.slot - fl1.slot) > 0.5)
			fray = TBorderP.x;
	}
	float blend = TerrainTransition(blendV, i.world.xy, fray);	// GeneralsX @feature dhaap 10/12/2026 ModernTerrainTransitions (c45 x = 0: unchanged)

	// What the CPU baked (interpolated across the cell) ...
	float3 lv = lerp(lerp(vertexLight(n00), vertexLight(n10), fr.x),
		lerp(vertexLight(n01), vertexLight(n11), fr.x), fr.y);

	// ... and the same lights evaluated with a smooth per-pixel normal.
	float3 n = normalize(lerp(lerp(n00, n10, fr.x), lerp(n01, n11, fr.x), fr.y));
	float smoothNz = n.z;

	// Tile atlas + blend edge exactly as terrain.pso: lrp r0, v0.a, t1, t0
	float3 baseC, blendC;
	if (seamSafe)
	{
		baseC = tex2Dgrad(AtlasBase, uv.xy, ag.gx.xy, ag.gy.xy).rgb;
		blendC = tex2Dgrad(AtlasBlend, uv.zw, ag.gx.zw, ag.gy.zw).rgb;
	}
	else
	{
		baseC = tex2D(AtlasBase, uv.xy).rgb;
		blendC = tex2D(AtlasBlend, uv.zw).rgb;
	}
	// GeneralsX @feature dhaap 08/12/2026 ModernTerrainMaterials: material detail on each layer + height-based layer blend
	TMatResult tmat = TMatNone(blend);
	if (TMatParams.x > 0.5)
		tmat = TerrainMaterials(uv.xy, uv.zw, blend, i.world.xyz, n, baseC, blendC, LightRay0.xyz);
	float3 albedo = lerp(baseC, blendC, tmat.weight);
	// GeneralsX @feature dhaap 07/12/2026 ModernHDR: the atlas is read with sRGB decode (filtered in linear); the albedo
	// logic below (relief, slopes, macro variation) keeps working on gamma values, decoded again before the lighting
#ifdef HDR_LINEAR
	albedo = GXGAM(albedo);
#endif

	// Micro detail: gentle local contrast against a one-mip-blurrier lookup of the same blend (the atlas
	// tiles have a 4 texel border, so one mip of bias does not bleed neighbouring tiles in).
	// GeneralsX @bugfix dhaap 27/11/2026 Removed blurred-mip micro contrast: the biased sample bled
	// neighbouring atlas tiles at tile borders and drew a visible grid on the ground.
	float l = dot(albedo, lumaW);

	// GeneralsX @feature dhaap 27/11/2026 Detail relief: treat albedo luminance as a height field and
	// derive a per-pixel bump from one-screen-pixel finite differences (clamped to stay inside tile borders).
	float2 fwRaw = seamSafe ? abs(ag.gx.xy) + abs(ag.gy.xy) : fwidth(uv.xy);
	float2 fw = min(fwRaw, float2(0.0005, 0.0005));
	float2 du = float2(fw.x, 0.0);
	float2 dv = float2(0.0, fw.y);
	float hU, hV;
	if (seamSafe)
	{
		hU = dot(GXGAM(lerp(tex2Dgrad(AtlasBase, uv.xy + du, ag.gx.xy, ag.gy.xy).rgb, tex2Dgrad(AtlasBlend, uv.zw + du, ag.gx.zw, ag.gy.zw).rgb, blend)), lumaW);
		hV = dot(GXGAM(lerp(tex2Dgrad(AtlasBase, uv.xy + dv, ag.gx.xy, ag.gy.xy).rgb, tex2Dgrad(AtlasBlend, uv.zw + dv, ag.gx.zw, ag.gy.zw).rgb, blend)), lumaW);
	}
	else
	{
		hU = dot(GXGAM(lerp(tex2D(AtlasBase, uv.xy + du).rgb, tex2D(AtlasBlend, uv.zw + du).rgb, blend)), lumaW);
		hV = dot(GXGAM(lerp(tex2D(AtlasBase, uv.xy + dv).rgb, tex2D(AtlasBlend, uv.zw + dv).rgb, blend)), lumaW);
	}
	float2 bump = float2(l - hU, l - hV) * (4.0 * Flags.z);
	bump *= 1.0 - tmat.cover;	// GeneralsX @feature dhaap 08/12/2026 ModernTerrainMaterials: the set's normals replace it
	if (FoliageAA.x > 0.5)
	{
		// Atlas texels per screen pixel: below ~1 the atlas is magnified and the one-pixel differences only
		// reproduce the bilinear texel grid, so the relief fades out instead of tiling the ground in facets.
		float2 tpp = fwRaw * FoliageAA.y;
		bump *= smoothstep(FoliageAA.z, FoliageAA.w, max(tpp.x, tpp.y));
	}

#ifdef GBUF_OUT
	float3 gbufN = n;	// GeneralsX @feature dhaap 07/12/2026 ModernGBuffer: the smooth height-map normal
#endif
#ifdef SUN_SHADOWS
	float sunVis = SunShadowSoft(i.world.xyz, n, i.vpos);	// GeneralsX @feature dhaap 11/12/2026 ModernShadowSoftness
	sunVis *= tmat.duneShadow;	// GeneralsX @feature dhaap 08/12/2026 ModernDunes: dune self-shadow joins the sun shadow map
#endif
#ifdef TERRAIN_SLOPES
	// GeneralsX @feature dhaap 30/11/2026 ModernTerrainSlopes: rock strata + grain on steep faces (albedo tone and
	// relief normal) and a height-map curvature term, see TerrainSlopes.hlsli.
	SlopeResult rock = TerrainSlope(i.world.xyz, n, f);
	albedo = RockAlbedo(albedo, l, rock);
	bump *= 1.0 - 0.75 * rock.weight;	// the atlas luminance bump only repeats the stretched streaks on cliffs
	n = rock.normal;
#endif
	if (TerrainVarParams.x > 0.5)
		albedo = TerrainMacroAlbedo(albedo, i.world.xyz, smoothNz);
	n = normalize(n + float3(bump, 0.0));
	n = normalize(n + tmat.dn);	// GeneralsX @feature dhaap 08/12/2026 ModernTerrainMaterials
	float hemi = 1.0 - Flags.w * (1.0 - saturate(n.z));
	float3 lp = saturate(Ambient.rgb * hemi + sunDiffuse(n));
#ifndef SUN_SHADOWS
	// GeneralsX @feature dhaap 08/12/2026 ModernDunes: without the sun shadow map the dune self-shadow takes the sun's share directly
	lp = saturate(lp - LightDiff0.rgb * saturate(dot(LightRay0.xyz, n)) * (1.0 - tmat.duneShadow));
#endif

	float3 ratio = clamp((lp + 0.02) / (lv + 0.02), 0.25, 4.0);
	ratio = lerp(float3(1.0, 1.0, 1.0), ratio, CloudParams.w);
#ifdef SUN_SHADOWS
	// Shadowed / unshadowed per-pixel static light, applied on top of the baked vertex colour.
	// GeneralsX @feature dhaap 29/11/2026 Sun/ambient balance (c8/c9) applied together with the shadow, through the
	// shared SunBalancedLight so roads/bridges (ShadowModulatePS) get exactly the same light.
	float3 sun0 = LightDiff0.rgb * saturate(dot(LightRay0.xyz, n));
	float3 fill = LightDiff1.rgb * saturate(dot(LightRay1.xyz, n)) + LightDiff2.rgb * saturate(dot(LightRay2.xyz, n));
	float3 lpShadow = SunBalancedLight(Ambient.rgb * hemi, sun0, fill, sunVis);
	ratio *= (lpShadow + 0.02) / (lp + 0.02);
#endif
#ifdef HDR_LINEAR
	// GeneralsX @feature dhaap 07/12/2026 ModernHDR: the same correction in linear light. The baked vertex colour is decoded
	// and rescaled by (linear per-pixel light) / (decoded baked static light), so for the static lights the result is the
	// linear sum ambient + sun x N.L (no clamp at 1), while dynamic lights / the underwater fade in the vertex colour stay.
	{
		float3 lpL = GXLIN(Ambient.rgb) * hemi + sunDiffuseLin(n);
#ifndef SUN_SHADOWS
		lpL -= GXLIN(LightDiff0.rgb) * saturate(dot(LightRay0.xyz, n)) * (1.0 - tmat.duneShadow);	// GeneralsX @feature dhaap 08/12/2026 ModernDunes
#endif
#ifdef SUN_SHADOWS
		float3 sun0L = GXLIN(LightDiff0.rgb) * saturate(dot(LightRay0.xyz, n));
		float3 fillL = GXLIN(LightDiff1.rgb) * saturate(dot(LightRay1.xyz, n)) + GXLIN(LightDiff2.rgb) * saturate(dot(LightRay2.xyz, n));
		lpL = (GXLIN(Ambient.rgb) * hemi + fillL) * SunBalanceAmb.rgb + sun0L * (SunBalanceSun.rgb * sunVis);
#endif
		float3 ratioL = clamp((lpL + 0.002) / (GXLIN(lv) + 0.002), 0.05, 20.0);
		ratioL = lerp(float3(1.0, 1.0, 1.0), ratioL, CloudParams.w);
		ratio = ratioL;
	}
	float3 light = clamp(GXLIN(i.diffuse.rgb) * ratio, 0.0, 16.0);
#ifdef TERRAIN_SLOPES
	light *= GXLIN(rock.curvature);
#endif
	float3 c = GXLIN(albedo) * light;
#else
	float3 light = saturate(i.diffuse.rgb * ratio);
#ifdef TERRAIN_SLOPES
	light *= rock.curvature;
#endif

	float3 c = albedo * light;
#endif

	// GeneralsX @feature dhaap 08/12/2026 ModernDunes: cooler sky light on lee faces / in dune shadow, faint warm rim on crests at low sun
	{
#ifdef SUN_SHADOWS
		float rimVis = sunVis;
#else
		float rimVis = 1.0;
#endif
		c = c * tmat.duneTint + GXLIN(albedo) * GXLIN(LightDiff0.rgb) * tmat.duneRim * rimVis;
	}

	// GeneralsX @feature dhaap 08/12/2026 ModernTerrainMaterials: roughness-driven sun specular + sand sheen (shadowed)
	if (tmat.cover > 0.0)
	{
#ifdef SUN_SHADOWS
		float specVis = sunVis;
#else
		float specVis = 1.0;
#endif
		c += TerrainMaterialSpecular(tmat, n, i.world.xyz, LightRay0.xyz, GXLIN(LightDiff0.rgb)) * specVis;
	}

	// Cloud shadows (scrolling) and the static light/noise map, as terrainnoise*.pso
	float2 noiseUV = i.world.xy * CloudParams.x;
	float3 cloud;
	float3 lmap;
	if (TerrainVarParams.x > 0.5)
	{
		// Softer, wider cloud shade (blurrier mip, partial strength) and a partial static light map.
		cloud = TerrainSoftShade(tex2Dbias(CloudMap, float4(noiseUV + CloudParams.yz, 0.0, TerrainVarShade.y)).rgb,
			TerrainVarParams.y);
		lmap = TerrainSoftShade(tex2D(LightMap, noiseUV).rgb, TerrainVarShade.x);
	}
	else
	{
		cloud = tex2D(CloudMap, noiseUV + CloudParams.yz).rgb;
		lmap = tex2D(LightMap, noiseUV).rgb;
	}
	c *= GXLIN(lerp(float3(1.0, 1.0, 1.0), cloud, Flags.x));
	c *= GXLIN(lerp(float3(1.0, 1.0, 1.0), lmap, Flags.y));

	c = TonemapOptional(c);

	// ps_3_0 gets no fixed-function fog
	c = lerp(FogColor.rgb, c, i.world.w);
#ifdef SUN_SHADOWS
	c = SunShadowDebug(c, sunVis);
#endif

	GX_PS_RETURN(float4(c, 1.0), gbufN, i.world.xyz, 0.4)
}
