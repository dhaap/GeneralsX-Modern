// GeneralsX @feature dhaap 27/11/2026 SM3 per-pixel lit WW3D mesh, pixel stage (Phase 2 task 2b).
// Reproduces the D3D fixed-function lighting equation per pixel (same lights, material and ambient that
// DX8Wrapper::Set_Light_Environment / VertexMaterialClass feed to D3D):
//   color = Me + Ma * (Ga * hemi + sum(La_i * att_i)) + Md * sum(Ld_i * saturate(N.L_i) * att_i)
// then stage 0 MODULATE with the base texture, plus a subtle Blinn-Phong highlight, then linear fog
// (ps_3_0 gets no fixed-function fog). Alpha = Md.a * texture alpha; alpha test stays a render state.
// "hemi" is a sky/ground ambient tint whose average is ~1, so the brightness range matches the original.
//
// Constants:
//   c0      global ambient (D3DRS_AMBIENT) rgb
//   c1      fog color rgb, w = fog enabled
//   c16     material diffuse rgba     c17 material ambient rgb     c18 material emissive rgb
//   c19     x/y/z = diffuse/ambient/emissive taken from vertex color 0 (D3DMCS_COLOR1), w = use texture
//   c20     eye position (world) xyz, w = specular strength
//   c21     sky tint rgb, w = specular power
//   c22     ground tint rgb
//   c24-39  4 lights x 4 registers:
//           a: xyz = position (point) / direction to light (directional), w = 1 point, 0 directional
//           b: rgb = diffuse, w = range
//           c: rgb = ambient, w = attenuation0
//           d: x = attenuation1, y = attenuation2, z = specular weight, w = sun shadow weight (SUN_SHADOWS)
// GeneralsX @feature dhaap 27/11/2026 SUN_SHADOWS (MeshLitShadowPS): the light whose d.w = 1 (the sun) loses
// its diffuse and specular where the sun shadow map says it is occluded; c2-c7 / s7 see ShadowCommon.hlsli.
// GeneralsX @feature dhaap 29/11/2026 NORMAL_MAPS (MeshLitNrmPS / MeshLitNrmShadowPS, option ModernNormalMaps, Phase 5):
// the shading normal is perturbed in a per-pixel cotangent frame built from ddx/ddy of the world position and uv
// (no vertex tangents needed). Source: a "<base>_nrm.dds" sidecar on s1 when one exists (tangent space, RGB:
// R = +u, G = +v (image down, D3D convention), B = out of the surface; DXT1), else a procedural bump that treats the
// albedo luminance as a height field (one-footprint finite differences on the mip-filtered albedo, faded when a
// pixel covers many texels). The highlight is scaled by a specular mask derived from the albedo (bright and
// desaturated = metal-ish, high and tight; dark or saturated, e.g. house colour = low and broad).
//   c23     x/y = albedo texel size (1/w, 1/h), z = procedural bump strength, w = 1 sidecar bound on s1
//   c40     x/y = specular mask min/max, z/w = specular power min/max
sampler2D BaseTex : register(s0);
#ifdef NORMAL_MAPS
sampler2D NormalTex : register(s1);
float4 Detail       : register(c23);
float4 SpecMask     : register(c40);
#endif
// GeneralsX @feature dhaap 30/11/2026 ModernTonemap: highlight shoulder instead of the hard clamps (c15)
#include "Tonemap.hlsli"
// GeneralsX @feature dhaap 30/11/2026 ModernFoliageAA: alpha-to-coverage sharpening (c14)
#include "AlphaCoverage.hlsli"
#include "GBufCommon.hlsli"	// GeneralsX @feature dhaap 07/12/2026 ModernGBuffer
#ifdef SUN_SHADOWS
#include "ShadowCommon.hlsli"
#define SUN_ARG sunVis,
#else
#define SUN_ARG
#endif
#ifdef NORMAL_MAPS
#define NGEO_ARG Ngeo,
#else
#define NGEO_ARG
#endif

float4 GlobalAmbient : register(c0);
float4 FogColor      : register(c1);
float4 MatDiffuse    : register(c16);
float4 MatAmbient    : register(c17);
float4 MatEmissive   : register(c18);
float4 Flags         : register(c19);
float4 EyePos        : register(c20);
float4 SkyTint       : register(c21);
float4 GroundTint    : register(c22);
float4 Lights[16]    : register(c24);

struct PSIn
{
	float2 uv          : TEXCOORD0;
	float4 worldPosFog : TEXCOORD1;
	float3 normal      : TEXCOORD2;
	float4 color       : COLOR0;
#ifdef SUN_SHADOWS
	float2 vpos        : VPOS;	// GeneralsX @feature dhaap 11/12/2026 ModernShadowSoftness (kernel rotation)
#endif
};

void EvalLight(float4 a, float4 b, float4 c, float4 d, float3 P, float3 N, float3 V, float power,
#ifdef SUN_SHADOWS
	float sunVis,
#endif
#ifdef NORMAL_MAPS
	float3 Ngeo,
#endif
	inout float3 diffSum, inout float3 ambSum, inout float3 specSum)
{
	float3 delta = a.xyz - P;
	float dist2 = max(dot(delta, delta), 1e-8);
	float dist = sqrt(dist2);
	float3 L = lerp(a.xyz, delta * rsqrt(dist2), a.w);

	// D3D point attenuation 1/(a0 + a1 d + a2 d^2), zero beyond range; directional = 1
	float attPoint = 1.0 / max(c.w + dist * (d.x + dist * d.y), 1e-6);
	// GeneralsX @bugfix dhaap 26/12/2026 the D3D curve still has a tenth of its light at the range, and the
	// cut drew a sharp circle on walls:
	// fade it to zero with no kink either (tone mapping lifts the dark end: a plain square still showed an arc)
	float q = dist2 / max(b.w * b.w, 1e-6);
	float win = saturate(1.0 - q);
	attPoint *= win * win * win * (win * (win * 6.0 - 15.0) + 10.0);
	float att = lerp(1.0, attPoint, a.w);

	float ndl = saturate(dot(N, L));
#ifdef SUN_SHADOWS
	ndl *= lerp(1.0, sunVis, d.w);
#endif
	diffSum += GXLIN(b.rgb) * (ndl * att);
	ambSum += GXLIN(c.rgb) * att;

	float3 H = normalize(L + V);
	float ndh = max(saturate(dot(N, H)), 1e-4);
#ifdef NORMAL_MAPS
	// GeneralsX @bugfix dhaap 29/11/2026 a detail normal can face the light while the surface itself is at a
	// grazing angle or turned away: keep the highlight under the geometric horizon (no sparkle on the dark side).
	float horizon = saturate(dot(Ngeo, L) * 4.0);
#else
	float horizon = 1.0;
#endif
	specSum += GXLIN(b.rgb) * (pow(ndh, power) * att * saturate(ndl * 4.0) * horizon * d.z);
}

#ifdef VOXEL_CLIP
// GeneralsX @bugfix dhaap 28/12/2026 ModernVoxelDestruction: the MeshLitVox* twins clip the carved volume of a building
// (density atlas and constants as MeshLitMatCommon.hlsli HOLE_CUT), for what is lit by this plain program: untextured
// team-colour panels. Without it such a panel stayed whole in a crater (USA Command Center) or alone in the air.
sampler2D VoxTex     : register(s6);
float4 VoxRow0       : register(c166);
float4 VoxRow1       : register(c167);
float4 VoxRow2       : register(c168);
float4 VoxTiles      : register(c169);
float4 VoxGrid       : register(c170);

float2 VoxSample(float3 g)
{
	float zf = clamp(g.z - 0.5, 0.0, VoxTiles.z - 1.0);
	float k0 = floor(zf);
	float k1 = min(k0 + 1.0, VoxTiles.z - 1.0);
	float2 xy = clamp(g.xy, 0.5, VoxGrid.xy - 0.5);
	float2 inv = 1.0 / (VoxTiles.xy * VoxGrid.xy);
	float r0 = floor((k0 + 0.5) / VoxTiles.x), r1 = floor((k1 + 0.5) / VoxTiles.x);
	float2 t0 = float2(k0 - r0 * VoxTiles.x, r0), t1 = float2(k1 - r1 * VoxTiles.x, r1);
	float2 a = tex2Dlod(VoxTex, float4((t0 * VoxGrid.xy + xy) * inv, 0.0, 0.0)).rg;
	float2 b = tex2Dlod(VoxTex, float4((t1 * VoxGrid.xy + xy) * inv, 0.0, 0.0)).rg;
	return lerp(a, b, zf - k0);
}
#endif

GX_PS_MAIN	// GeneralsX @feature dhaap 07/12/2026 ModernGBuffer (GBufCommon.hlsli)
{
	// Guarded normalize: degenerate (zero) normals must not produce NaN (fixed function just lights them black)
	float3 N = i.normal * rsqrt(max(dot(i.normal, i.normal), 1e-8));
	float3 P = i.worldPosFog.xyz;
	float3 V = normalize(EyePos.xyz - P);
#ifdef VOXEL_CLIP
	float3 vg = float3(dot(VoxRow0, float4(P, 1.0)), dot(VoxRow1, float4(P, 1.0)), dot(VoxRow2, float4(P, 1.0)));
	float2 vd = VoxSample(vg);
	clip(0.5 - vd.x);
#endif
#ifdef NORMAL_MAPS
	float4 tex = tex2D(BaseTex, i.uv);
	float3 texG = GXGAM(tex.rgb);	// GeneralsX @feature dhaap 07/12/2026 ModernHDR: heuristics on the gamma texel
	float power = SkyTint.w;
	float specScale = 1.0;
	// shadow lookup (normal offset, slope bias) keeps the geometric normal
	float3 Ngeo = N;
	// GeneralsX @feature dhaap 29/11/2026 per-pixel cotangent frame (Schueler): T/B follow +u/+v on the surface,
	// also correct for mirrored or sheared UVs, no vertex tangents needed.
	float3 dp1 = ddx(P);
	float3 dp2 = ddy(P);
	float2 duv1 = ddx(i.uv);
	float2 duv2 = ddy(i.uv);
	float3 dp2perp = cross(dp2, N);
	float3 dp1perp = cross(N, dp1);
	float3 Tf = dp2perp * duv1.x + dp1perp * duv2.x;
	float3 Bf = dp2perp * duv1.y + dp1perp * duv2.y;
	// GeneralsX @bugfix dhaap 29/11/2026 Tf/Bf above are grad(u)/grad(v) times det(dp1, dp2, N). Schueler's GL
	// derivation assumes det > 0, but with D3D's downward ddy and Westwood's right-handed world it is negative on
	// front faces, which inverted the relief (bumps read as dents). Multiply by the sign so T/B always follow +u/+v.
	float frameSign = (dot(cross(dp1, dp2), N) < 0.0) ? -1.0 : 1.0;
	float invmax = frameSign * rsqrt(max(max(dot(Tf, Tf), dot(Bf, Bf)), 1e-20));
	Tf *= invmax;
	Bf *= invmax;

	const float3 lumaW = float3(0.299, 0.587, 0.114);
	float h0 = dot(texG, lumaW);

	// Procedural relief: albedo luminance as height, finite differences one pixel footprint (at least one texel)
	// apart, so the mip chain prefilters the height and the bump does not shimmer when minified.
	float2 fw = fwidth(i.uv);
	float2 offs = max(fw, Detail.xy);
	float hU = dot(GXGAM(tex2D(BaseTex, i.uv + float2(offs.x, 0.0)).rgb), lumaW);
	float hV = dot(GXGAM(tex2D(BaseTex, i.uv + float2(0.0, offs.y)).rgb), lumaW);
	// texels per pixel: fade towards a weak bump when the surface is far / tiny on screen
	float texelsPerPixel = max(fw.x / Detail.x, fw.y / Detail.y);
	float fade = lerp(1.0, 0.35, smoothstep(1.5, 6.0, texelsPerPixel));
	float2 bump = float2(h0 - hU, h0 - hV) * (Detail.z * fade);
	float3 nProc = N + Tf * bump.x + Bf * bump.y;

	// Sidecar tangent-space normal map
	float3 nts = tex2D(NormalTex, i.uv).rgb * 2.0 - 1.0;
	float3 nSide = Tf * nts.x + Bf * nts.y + N * max(nts.z, 0.05);

	float3 Nb = lerp(nProc, nSide, Detail.w);
	N = Nb * rsqrt(max(dot(Nb, Nb), 1e-8));

	// Specular mask from the albedo: bright + desaturated reads as metal/glass, dark or saturated as paint/cloth.
	float maxc = max(texG.r, max(texG.g, texG.b));
	float minc = min(texG.r, min(texG.g, texG.b));
	float sat = (maxc - minc) / max(maxc, 1e-3);
	float metal = saturate((h0 - 0.18) * 2.2) * (1.0 - saturate(sat * 1.8));
	specScale = lerp(SpecMask.x, SpecMask.y, metal);
	power = lerp(SpecMask.z, SpecMask.w, metal);
#else
	// without NORMAL_MAPS this compiles to exactly the pre-Phase-5 program
#define power SkyTint.w
#define Ngeo N
#endif


	float3 diffSum = float3(0.0, 0.0, 0.0);
	float3 ambSum = float3(0.0, 0.0, 0.0);
	float3 specSum = float3(0.0, 0.0, 0.0);
#ifdef SUN_SHADOWS
	float sunVis = SunShadowSoft(P, Ngeo, i.vpos);	// GeneralsX @feature dhaap 11/12/2026 ModernShadowSoftness
#endif
	EvalLight(Lights[0],  Lights[1],  Lights[2],  Lights[3],  P, N, V, power, SUN_ARG NGEO_ARG diffSum, ambSum, specSum);
	EvalLight(Lights[4],  Lights[5],  Lights[6],  Lights[7],  P, N, V, power, SUN_ARG NGEO_ARG diffSum, ambSum, specSum);
	EvalLight(Lights[8],  Lights[9],  Lights[10], Lights[11], P, N, V, power, SUN_ARG NGEO_ARG diffSum, ambSum, specSum);
	EvalLight(Lights[12], Lights[13], Lights[14], Lights[15], P, N, V, power, SUN_ARG NGEO_ARG diffSum, ambSum, specSum);

	float4 vc = i.color;
	float4 md = lerp(MatDiffuse, vc, Flags.x);
	float3 ma = GXLIN(lerp(MatAmbient.rgb, vc.rgb, Flags.y));
	float3 me = GXLIN(lerp(MatEmissive.rgb, vc.rgb, Flags.z));

	float3 hemi = GXLIN(lerp(GroundTint.rgb, SkyTint.rgb, N.z * 0.5 + 0.5));
	float3 lit = TonemapHeadroom(me + ma * (GXLIN(GlobalAmbient.rgb) * hemi + ambSum) + GXLIN(md.rgb) * diffSum);

#ifndef NORMAL_MAPS
	float4 tex = tex2D(BaseTex, i.uv);
#endif
	float4 base = lerp(float4(1.0, 1.0, 1.0, 1.0), tex, Flags.w);

	float3 color = lit * base.rgb;
	float lum = dot(GXGAM(base.rgb), float3(0.299, 0.587, 0.114));
	#ifdef NORMAL_MAPS
	color = TonemapFinal(color + specSum * (EyePos.w * specScale * (0.5 + 0.5 * lum)));
#else
	color = TonemapFinal(color + specSum * (EyePos.w * (0.5 + 0.5 * lum)));
#endif

	float fog = lerp(1.0, i.worldPosFog.w, FogColor.w);
	color = lerp(FogColor.rgb, color, fog);
#ifdef SUN_SHADOWS
	color = SunShadowDebug(color, sunVis);
#endif

#ifdef VOXEL_CLIP
	color *= 1.0 - 0.6 * saturate(vd.y * 1.3);	// soot around the break
#endif
	GX_PS_RETURN(float4(color, CoverageAlpha(md.a * base.a)), Ngeo, P, 0.7)
}
