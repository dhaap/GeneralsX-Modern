// GeneralsX @feature dhaap 30/11/2026 ModernMaterials (MeshLitMatPS / MeshLitMatShadowPS): MeshLit pixel stage with
// material presence, so surfaces read as shaped and made of something instead of flat boxes. Same inputs as MeshLitPS
// (MeshLitVS, same light/material/fog constants, see MeshLitPS.ps_3_0.hlsl) plus:
//  - Material estimate per pixel from the albedo: metal-ish (desaturated mid/bright greys, scaled per category: high on
//    vehicles, low on buildings where greys are mostly concrete), painted (saturated, incl. house colour, which is
//    only read, never changed) and matte (dark, or high local contrast: stone, sand, wood, fabric). Gloss follows.
//  - Lighting: wrap diffuse + view-grazing sheen on matte surfaces (soft terminator), normalized Blinn-Phong with
//    Schlick Fresnel, sky/ground hemisphere reflection by the reflected vector (blurred by roughness) with a
//    roughness-limited Fresnel rim (rounded silhouettes); metals reflect it tinted by the albedo.
//  - Parallax (2 step, offset limited) from the high-passed albedo luminance, only on static meshes (c41.y > 0), faded
//    when minified and at grazing angles.
//  - Ambient ground gradient on static meshes: ambient darkens towards the object's base (ground bounce occlusion).
// The detail normal (procedural bump / _nrm sidecar) of NORMAL_MAPS is reused; c23.z = 0 turns the bump off when
// ModernNormalMaps is off.
//
// Constants (besides MeshLitPS c0/c1/c16-c39, ShadowCommon c2-c9):
//   c23  x/y = albedo texel size, z = procedural bump strength, w = 1 sidecar normal map bound on s1
//   c41  x = metal scale, y = parallax depth in texels (0 = off), z = 1 / ground gradient height (0 = off), w = object base z
//   c42  rgb = sky colour for reflections, w = dielectric rim strength
//   c43  rgb = ground colour for reflections, w = metal reflection strength
//   c44  x = matte wrap, y = matte sheen, z = specular strength, w = debug (1 = material classes)
// GeneralsX @feature dhaap 30/11/2026 ModernFacadeLighting (static meshes, c45.x = 0 = off: the old path, unchanged):
//   c45  x = light darkening at the object's base, y = 1 / gradient height, z = 1 / ground bounce height, w = convex edge lift
//   c46  rgb = ground bounce light (sun x sunlit ground albedo), w = light lift at the top of the gradient
//   c47  x = contact darkening at the very base, y = 1 / contact height
// GeneralsX @feature dhaap 30/11/2026 ModernTeamColor (painted house colour, c48.x = 0 = off: the old path, unchanged):
//   c48  x = value modulation from the albedo high-pass, y = desaturation, z = value reduction, w = clearcoat specular
//   c49  x = cavity / edge wear towards the grey under the tint, y = clearcoat env rim, z = clearcoat Blinn power
// GeneralsX @feature dhaap 30/11/2026 ModernUnitContact (unit textures only, c50.x = 0 = off: the old path, unchanged):
//   c50  x = sky rim at grazing view (fr^3), y = + metal reflection fraction, z = + metal specular fraction,
//        w = 1: unit mask (GeneralsX @feature dhaap 08/12/2026 ModernUnitReveal): G-buffer class + 4 (GBUF_UNIT_FLAG)
// GeneralsX @feature dhaap 07/12/2026 ModernReflections (environment cube on s4, c51.x = 0 = off: the old path, unchanged):
//   c51  x = on, y = cube mip of the roughest lobe, z = cube share of the reflection (rest: old sky/ground gradient),
//        w = + metal reflection fraction
//   c52  x = glass reflection strength (dark smooth static texels: windows), y = 1 write the SSR weight into the G-buffer
//        class (0.7 + 0.3 x weight instead of 0.7 + 0.3 x metal), z = diffuse energy taken by the dielectric reflection,
//        w = vehicle lacquer (unit textures, c50.x > 0: painted steel under a thin coat, sharp cube reflection, F0 0.06)
//   s4   environment cube (cube space, EnvCommon.hlsli), gamma-encoded, roughness mips
sampler2D BaseTex   : register(s0);
sampler2D NormalTex : register(s1);
#ifdef SUN_SHADOWS
#include "ShadowCommon.hlsli"
#endif
// GeneralsX @feature dhaap 30/11/2026 ModernTonemap: highlight shoulder instead of the two hard clamps (c15)
#include "Tonemap.hlsli"
// GeneralsX @feature dhaap 30/11/2026 ModernFoliageAA: alpha-to-coverage sharpening (c14)
#include "AlphaCoverage.hlsli"
#include "GBufCommon.hlsli"	// GeneralsX @feature dhaap 07/12/2026 ModernGBuffer

float4 GlobalAmbient : register(c0);
float4 FogColor      : register(c1);
float4 MatDiffuse    : register(c16);
float4 MatAmbient    : register(c17);
float4 MatEmissive   : register(c18);
float4 Flags         : register(c19);
float4 EyePos        : register(c20);
float4 SkyTint       : register(c21);
float4 GroundTint    : register(c22);
float4 Detail        : register(c23);
float4 Lights[16]    : register(c24);
float4 MatClass      : register(c41);
float4 EnvSky        : register(c42);
float4 EnvGround     : register(c43);
float4 MatTune       : register(c44);
float4 Facade       : register(c45);
float4 FacadeBounce : register(c46);
float4 FacadeContact : register(c47);
float4 TeamParams    : register(c48);
float4 TeamParams2   : register(c49);
float4 UnitParams    : register(c50);
// GeneralsX @feature dhaap 07/12/2026 ModernReflections
#include "EnvCommon.hlsli"
samplerCUBE EnvCube  : register(s4);
float4 EnvParams     : register(c51);
float4 EnvParams2    : register(c52);
// GeneralsX @feature dhaap 07/12/2026 ModernSpecularAA (c53.x = 0 = off: the old path, unchanged):
//   c53  x = screen-space normal variance scale (Kaplanyan 2016: 2 x sigma^2), y = variance clamp (kappa),
//        z = share of the variance applied to the environment reflection blur
float4 SpecAA        : register(c53);
// GeneralsX @feature dhaap 08/12/2026 ModernPBRMaps ("<name>_rma.dds" sidecar on s2, c54.x = 0 = off: the albedo estimate, unchanged):
//   c54  x = sidecar weight, y = roughness strength, z = metal strength, w = AO strength
//   s2   R = roughness, G = metalness, B = ambient / specular occlusion (linear, hdassets.py rma)
sampler2D RmaTex     : register(s2);
float4 PbrParams     : register(c54);
// GeneralsX @feature dhaap 08/12/2026 ModernTimeOfDay: night window glow. A building's night texture ("<day name>n" / "_n") is a
// pre-darkened copy whose lit windows / lamps are the only bright texels; those become emissive (not scaled by the dim
// night light) so windows glow warm at night. c55 x = strength (0 = off), y / z = brightness smoothstep, w = 1: day texture
// of a static mesh (colour heuristic: only very bright, pale warm texels glow).
float4 NightWin      : register(c55);
// GeneralsX @feature dhaap 08/12/2026 ModernBattleDamage (c56.x = c56.y = 0 = off: the old path, unchanged): damage-state weathering of the
// whole object (W3DModelDraw -> RenderObjClass::Set_Battle_Damage). Char and soot follow world-space value noise (large
// blotches, finer breakup, vertical smoke streaks) plus the texture's dark creases; the threshold drops with the amount, so
// light damage leaves a few sooty patches and rubble is charred almost everywhere. Charred areas lose gloss / reflection.
// Embers: thin glowing lines (texture creases and noise cracks) inside the char, flickering, HDR emissive.
//   c56  x = char / soot amount, y = ember amount, z = time (s, frozen with the game), w = 1 static (building) texture
float4 Battle        : register(c56);
// GeneralsX @feature dhaap 10/12/2026 ModernPropVariation: per-instance albedo multiplier (palms, shrubs, rocks; 1,1,1 = off)
// GeneralsX @feature dhaap 12/12/2026 ModernPBRMaps: c57.w = 1 -> GGX / Smith microfacet specular instead of normalized Blinn-Phong
// (same roughness: alpha^2 = 2 / (power + 2); same peak level, longer physically based tail). 0 = the old lobe, unchanged.
float4 Variation     : register(c57);
// GeneralsX @feature dhaap 22/12/2026 ModernBuildingDamage (c110.x = 0 = off: the old path, unchanged): impact holes where weapons
// hit this object (W3DBuildingDamage -> RenderObjClass::Set_Holes), world space. Inside a hole the wall is gone: a dark bowl of broken
// concrete lit from the sun's side, rebar ends across it, a pale chipped lip; outside, a scorched / dusty halo. The edge is torn
// by noise. c111+i = centre xyz + radius, c119+i = outward normal xyz + scorch (0 bullets .. 1 explosives).
static const float3 TWO_PASS_SURFACE = float3(0.52, 0.52, 0.55);	// mean of the reflection such walls had
float4 HoleInfo      : register(c110);
float4 HoleP[8]      : register(c111);
float4 HoleN[8]      : register(c119);
// 24/12/2026: four marks per register set (x, y, z, 1 / radius^2), so one pixel tests four at once without indexing constants
float4 ChipG[24]     : register(c127);	// bullet chips, 6 sets (count in c110.z; unused = far away)
float4 HoleG[8]      : register(c151);	// the holes again, 2 sets: a pixel far from all of them skips the hole loop
#ifdef HOLE_CUT
// GeneralsX @feature dhaap 27/12/2026 ModernVoxelDestruction (c170.w = 0: nothing carved): the building's carved-away volume as a
// density grid (W3DVoxelDestruction), slices laid side by side in one texture. r = carve density (0.5 = the broken surface),
// g = soot / dust around it. The wall's pixels inside the carved volume are clipped; what is behind is drawn by VoxelCapPS.
sampler2D VoxTex     : register(s6);
float4 VoxRow0       : register(c166);	// world -> grid cells
float4 VoxRow1       : register(c167);
float4 VoxRow2       : register(c168);
float4 VoxTiles      : register(c169);	// tiles across, tiles down, slices, edge noise
float4 VoxGrid       : register(c170);	// cells x, cells y, cell size (world units), 0 = off, else the sign of VFACE on front faces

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
#include "ShroudObject.hlsli"

float MarkSetDist2(float3 p, float4 gx, float4 gy, float4 gz, float4 gi)
{
	float4 dx = p.x - gx, dy = p.y - gy, dz = p.z - gz;
	float4 q = (dx * dx + dy * dy + dz * dz) * gi;
	q.xy = min(q.xy, q.zw);
	return min(q.x, q.y);
}

struct PSIn
{
	float2 uv          : TEXCOORD0;
	float4 worldPosFog : TEXCOORD1;
	float3 normal      : TEXCOORD2;
	float4 color       : COLOR0;
	float4 ao          : COLOR1;	// GeneralsX @feature dhaap 27/12/2026 ModernMeshAO: x = per-vertex occlusion baked at load (1 = open / off)
#ifdef SUN_SHADOWS
	float2 vpos        : VPOS;	// GeneralsX @feature dhaap 11/12/2026 ModernShadowSoftness (kernel rotation)
#endif
#ifdef HOLE_CUT
	float face         : VFACE;	// GeneralsX @feature dhaap 27/12/2026 ModernVoxelDestruction: < 0 = back face (drawn only for carved buildings)
#endif
};

struct Surf
{
	float3 N;
	float3 Ngeo;
	float3 V;
	float3 F0;
	float power;
	float wrap;
	float sheen;	// sheen strength x (1 - N.V)^3, view dependent part precomputed
	float norm;		// Blinn-Phong normalization
	float3 Nc;		// ModernTeamColor clearcoat normal (smooth, follows the mesh curvature)
	float coatPower;
	float coatNorm;
	float ggx;		// 1 = GGX / Smith lobe (c57.w)
	float a2;		// GGX alpha^2 from the (specular AA widened) Blinn power
	float ndv;
};

void EvalLight(float4 a, float4 b, float4 c, float4 d, float3 P, Surf s,
#ifdef SUN_SHADOWS
	float sunVis,
#endif
	inout float3 diffSum, inout float3 ambSum, inout float3 specSum, inout float3 coatSum)
{
	float3 delta = a.xyz - P;
	float dist2 = max(dot(delta, delta), 1e-8);
	float dist = sqrt(dist2);
	float3 L = lerp(a.xyz, delta * rsqrt(dist2), a.w);

	// GeneralsX @feature dhaap 30/11/2026 ModernExplosionPunch: point lights marked with d.x < 0 (never negative in D3D
	// attenuation) are point sources: inverse-square falloff 1 / (1 + d.y d^2), d.y = K / r^2, and plain N.L below, so faces
	// turned to the blast flare and faces turned away stay dark.
	float punch = (d.x < 0.0) ? 1.0 : 0.0;
	// GeneralsX @bugfix dhaap 26/12/2026 sharp circles and arcs of explosion light on walls. (1) The D3D curve still has a tenth of
	// its light at the range and was cut there: fade every point light to zero, with no kink. (2) The unused curve of a punch
	// light ran into 1e6, and blending it away in 32 bits left the light in steps of 0.06: one curve for both now.
	float win = saturate(1.0 - dist2 / max(b.w * b.w, 1e-6));
	win = win * win * win * (win * (win * 6.0 - 15.0) + 10.0);
	float attPoint = win / max(c.w + dist * (max(d.x, 0.0) + dist * d.y), 1e-6);
	float att = lerp(1.0, attPoint, a.w);

	float nl = dot(s.N, L);
	// wrap diffuse: the terminator moves past 90 degrees and softens (matte only, wrap = 0 is Lambert)
	float diff = saturate((nl + s.wrap) / (1.0 + s.wrap));
	// sheen: light grazing the surface towards the viewer (fabric, dust, sand), fades on the unlit side
	diff += s.sheen * saturate(nl * 0.5 + 0.5);
	diff = lerp(diff, saturate(nl), punch);
	float vis = 1.0;
#ifdef SUN_SHADOWS
	vis = lerp(1.0, sunVis, d.w);
#endif
	float3 lightCol = GXLIN(b.rgb);	// GeneralsX @feature dhaap 07/12/2026 ModernHDR: linear light colours (identity otherwise)
	diffSum += lightCol * (diff * att * vis);
	ambSum += GXLIN(c.rgb) * att;

	float3 H = normalize(L + s.V);
	float ndh = max(saturate(dot(s.N, H)), 1e-4);
	float vdh = saturate(dot(s.V, H));
	float fw = 1.0 - vdh;
	float fw2 = fw * fw;
	float3 F = s.F0 + (1.0 - s.F0) * (fw2 * fw2 * fw);
	float horizon = saturate(dot(s.Ngeo, L) * 4.0);
	float ndl = saturate(nl);
	float lobe = pow(ndh, s.power) * s.norm;
	[branch] if (s.ggx > 0.0)
	{
		// GeneralsX @feature dhaap 12/12/2026 GGX distribution x height-correlated Smith visibility (same 1/pi convention as
		// the normalized Blinn-Phong it replaces, so the peak matches and only the falloff changes), capped like the old lobe
		float t = ndh * ndh * (s.a2 - 1.0) + 1.0;
		float D = s.a2 / (3.14159265 * t * t);
		float nlv = max(ndl, 1e-3);
		float Vis = 0.5 / (nlv * sqrt(s.ndv * s.ndv * (1.0 - s.a2) + s.a2) + s.ndv * sqrt(nlv * nlv * (1.0 - s.a2) + s.a2));
		lobe = min(D * Vis, 6.0);	// at N = V = L: (p + 2) / (8 pi), the old (p + 8) / (8 pi) peak
	}
	specSum += lightCol * F * (lobe * ndl * horizon * att * vis * d.z);
	// GeneralsX @feature dhaap 30/11/2026 ModernTeamColor clearcoat: tight white dielectric lobe (F0 0.04) on the smooth normal
	float ndhc = max(saturate(dot(s.Nc, H)), 1e-4);
	float ncl = saturate(dot(s.Nc, L));
	float Fc = 0.04 + 0.96 * (fw2 * fw2 * fw);
	coatSum += lightCol * (Fc * pow(ndhc, s.coatPower) * s.coatNorm * ncl * horizon * att * vis * d.z);
}

float Luma(float3 c)
{
	return dot(c, float3(0.299, 0.587, 0.114));
}

// GeneralsX @feature dhaap 30/11/2026 ModernTeamColor: smooth 3D value noise in [0, 1] (untextured paint variation)
float Hash3(float3 p)
{
	p = frac(p * 0.1031);
	p += dot(p, p.yzx + 33.33);
	return frac((p.x + p.y) * p.z);
}

float ValueNoise(float3 p)
{
	float3 i = floor(p);
	float3 f = frac(p);
	f = f * f * (3.0 - 2.0 * f);
	float a = lerp(Hash3(i), Hash3(i + float3(1, 0, 0)), f.x);
	float b = lerp(Hash3(i + float3(0, 1, 0)), Hash3(i + float3(1, 1, 0)), f.x);
	float c = lerp(Hash3(i + float3(0, 0, 1)), Hash3(i + float3(1, 0, 1)), f.x);
	float d = lerp(Hash3(i + float3(0, 1, 1)), Hash3(i + float3(1, 1, 1)), f.x);
	return lerp(lerp(a, b, f.y), lerp(c, d, f.y), f.z);
}

// GeneralsX @feature dhaap 24/12/2026 torn edge of a hole: noise on the radius (the scale follows the hole size)
// (a macro: the shaders without HOLE_CUT keep their exact bytecode)
#define HoleJag(p, rad, h) (0.72 + 0.6 * (ValueNoise((p) * (1.8 / rad) + (float)h * 7.3) * 0.45 + ValueNoise((p) * (5.5 / rad) + (float)h * 3.1) * 0.35 + ValueNoise((p) * (14.0 / rad) + (float)h * 1.7) * 0.2))

GX_PS_MAIN	// GeneralsX @feature dhaap 07/12/2026 ModernGBuffer (GBufCommon.hlsli)
{
	float3 Ngeo = i.normal * rsqrt(max(dot(i.normal, i.normal), 1e-8));
#ifdef HOLE_CUT
	// GeneralsX @feature dhaap 27/12/2026 ModernVoxelDestruction: the back faces of a carved building are the inner side of its
	// walls and roof (the old models are skins without thickness), so an opening shows a closed inside, not the ground behind
	float inner = (i.face * VoxGrid.w < -0.5 && abs(VoxGrid.w) < 1.5) ? 1.0 : 0.0;	// c170.w = the sign VFACE has on this draw's front faces; +-2: a two-sided mesh (fence, flag), both sides are outside
	Ngeo = (inner > 0.5) ? -Ngeo : Ngeo;
#endif
	float3 P = i.worldPosFog.xyz;
	float3 V = normalize(EyePos.xyz - P);

	// Per-pixel cotangent frame (see MeshLitPS NORMAL_MAPS): Tf/Bf follow +u/+v.
	float3 dp1 = ddx(P);
	float3 dp2 = ddy(P);
	float2 duv1 = ddx(i.uv);
	float2 duv2 = ddy(i.uv);
	float3 dp2perp = cross(dp2, Ngeo);
	float3 dp1perp = cross(Ngeo, dp1);
	float3 Tf = dp2perp * duv1.x + dp1perp * duv2.x;
	float3 Bf = dp2perp * duv1.y + dp1perp * duv2.y;
	float frameSign = (dot(cross(dp1, dp2), Ngeo) < 0.0) ? -1.0 : 1.0;
	float invmax = frameSign * rsqrt(max(max(dot(Tf, Tf), dot(Bf, Bf)), 1e-20));
	Tf *= invmax;
	Bf *= invmax;

	float2 fwv = fwidth(i.uv);
	float texelsPerPixel = max(fwv.x / Detail.x, fwv.y / Detail.y);

	// Low-frequency albedo (a few mips up): local mean for the height high-pass and the roughness estimate.
	float lumBlur = Luma(GXGAM(tex2Dbias(BaseTex, float4(i.uv, 0.0, 3.0)).rgb));

	// --- Parallax (static meshes only): high-passed luminance as height, so the mean offset is 0 (no texture
	// sliding with the camera), two offset-limited steps, at most ~depth/2 texels.
	float ndvGeo = dot(Ngeo, V);
	float pfade = MatClass.y * (1.0 - smoothstep(0.8, 2.5, texelsPerPixel)) * smoothstep(0.12, 0.35, ndvGeo);
	float2 uv = i.uv;
	float alpha;
	{
		float3 Tn = Tf * rsqrt(max(dot(Tf, Tf), 1e-20));
		float3 Bn = Bf * rsqrt(max(dot(Bf, Bf), 1e-20));
		float2 vts = float2(dot(V, Tn), dot(V, Bn)) / max(ndvGeo, 0.35);
		float2 step1 = vts * Detail.xy * pfade;
		float4 t0 = tex2Dgrad(BaseTex, uv, duv1, duv2);
		alpha = t0.a;	// coverage (alpha test) stays on the unshifted uv: cut-out edges must not move with the view
		float h1 = Luma(GXGAM(t0.rgb)) - lumBlur;
		float2 uv1 = uv + step1 * clamp(h1, -0.5, 0.5);
		float h2 = Luma(GXGAM(tex2Dgrad(BaseTex, uv1, duv1, duv2).rgb)) - lumBlur;
		uv = uv + step1 * clamp((h1 + h2) * 0.5, -0.5, 0.5);
	}

	float4 tex = tex2Dgrad(BaseTex, uv, duv1, duv2);
	// GeneralsX @feature dhaap 07/12/2026 ModernHDR: tex is linear (sRGB decode); the estimates below keep using the gamma texel
	// GeneralsX @bugfix dhaap 26/12/2026 a marked two-pass wall (reflection under an alpha blended texture) is drawn opaque: the
	// texture's alpha still says how much of the pale reflecting surface shows. Without it the raw texture came out, far more
	// saturated: a hotel's lilac columns turned violet and its brown walls orange at the first hit.
	[branch] if (HoleInfo.w > 0.5)
		tex.rgb = GXLIN(lerp(TWO_PASS_SURFACE, GXGAM(tex.rgb), saturate(tex.a)));
	float3 texG = GXGAM(tex.rgb);
	float h0 = Luma(texG);

	// --- Detail normal (procedural bump from albedo luminance or the sidecar), as MeshLitPS NORMAL_MAPS
	float2 offs = max(fwv, Detail.xy);
	float hU = Luma(GXGAM(tex2Dgrad(BaseTex, uv + float2(offs.x, 0.0), duv1, duv2).rgb));
	float hV = Luma(GXGAM(tex2Dgrad(BaseTex, uv + float2(0.0, offs.y), duv1, duv2).rgb));
	float bfade = lerp(1.0, 0.35, smoothstep(1.5, 6.0, texelsPerPixel));
	float2 bump = float2(h0 - hU, h0 - hV) * (Detail.z * bfade);
	float3 nProc = Ngeo + Tf * bump.x + Bf * bump.y;
	float3 nts = tex2Dgrad(NormalTex, uv, duv1, duv2).rgb * 2.0 - 1.0;
	float3 nSide = Tf * nts.x + Bf * nts.y + Ngeo * max(nts.z, 0.05);
	float3 Nb = lerp(nProc, nSide, Detail.w);
	float3 N = Nb * rsqrt(max(dot(Nb, Nb), 1e-8));

	float4 vc = i.color;
	float4 md = lerp(MatDiffuse, vc, Flags.x);
	float3 ma = lerp(MatAmbient.rgb, vc.rgb, Flags.y);
	float3 me = lerp(MatEmissive.rgb, vc.rgb, Flags.z);

	// --- Material estimate from the surface colour: albedo x material/vertex diffuse colour, so house colour that
	// comes from the material or vertex colour on a grey "housecolor" texture is seen as saturated paint, not metal
	// GeneralsX @feature dhaap 30/11/2026 ModernTeamColor: untextured house-colour meshes (Flags.w = 0, only routed here with
	// the option on) take their albedo from the material colour alone
	float3 alb = ((Flags.w > 0.5) ? texG : float3(1.0, 1.0, 1.0)) * (md.rgb / max(max(md.r, max(md.g, md.b)), 1e-3));
	float maxc = max(alb.r, max(alb.g, alb.b));
	float minc = min(alb.r, min(alb.g, alb.b));
	float sat = (maxc - minc) / max(maxc, 1e-3);
	float hAlb = Luma(alb);
	float rough = saturate(abs(h0 - lumBlur) * 5.0);					// local contrast: stone, sand, fabric, wood grain
	float metal = saturate((hAlb - 0.16) * 2.6) * (1.0 - saturate(sat * 2.4));
	metal = saturate(metal * MatClass.x) * (1.0 - 0.6 * rough);
	// earthy hues (r > g > b, moderate saturation: sand, plaster, wood, terracotta, tan) are matte, not paint;
	// strongly saturated colours (house colour, signs) and greens/olive drab stay paint
	float earthy = saturate((alb.r - alb.g + 0.03) * 10.0) * saturate(((alb.g - alb.b) - 0.2 * (alb.r - alb.b)) * 8.0) *
		(1.0 - smoothstep(0.55, 0.8, sat));
	float paint = saturate(sat * 2.2 - 0.25) * saturate(h0 * 4.0) * (1.0 - metal) * (1.0 - earthy) * saturate(MatClass.x * 1.5);
	paint = max(paint, smoothstep(0.6, 0.9, sat) * (1.0 - metal));	// house colour stays paint on buildings too
	float matte = saturate(1.0 - metal - paint);
	float gloss = (0.14 + 0.34 * paint + 0.56 * metal) * (1.0 - 0.55 * rough);
	// GeneralsX @feature dhaap 08/12/2026 ModernPBRMaps: the generated per-texel roughness / metal / cavity replace the guess. House colour (strongly saturated after
	// recolouring, which the offline generator never sees) stays paint. AO darkens ambient and reflections only.
	float pbrAO = 1.0;
	[branch] if (PbrParams.x > 0.0)
	{
		float3 rma = tex2Dgrad(RmaTex, uv, duv1, duv2).rgb;
		float teamPaint = smoothstep(0.6, 0.9, sat);
		float metalS = rma.g * (1.0 - teamPaint);
		metal = lerp(metal, metalS, PbrParams.x * PbrParams.z);
		paint = min(paint, 1.0 - metal);
		matte = saturate(1.0 - metal - paint);
		float glossS = 1.0 - rma.r;
		glossS = lerp(glossS, max(glossS, 0.14 + 0.34 * paint), teamPaint);
		gloss = lerp(gloss, glossS, PbrParams.x * PbrParams.y);
		pbrAO = lerp(1.0, rma.b, PbrParams.x * PbrParams.w);
	}
	// GeneralsX @feature dhaap 27/12/2026 ModernMeshAO: occlusion of the model's own shape (traced per vertex at load). Like the map's cavity it takes
	// ambient light and reflections; direct light loses a part of it, so parts sit on each other in full sun too.
	float meshAO = saturate(i.ao.x);
	meshAO = meshAO * (0.35 + 0.65 * meshAO);	// deeper in the closed corners, open faces unchanged
	pbrAO *= meshAO;
	float meshDirect = lerp(1.0, meshAO, 0.7);
	float flags = Flags.w;	// untextured: plain base, no material
	// GeneralsX @feature dhaap 30/11/2026 ModernTeamColor: material terms on for untextured house colour (= flags when off)
	float matOn = (TeamParams.x > 0.0) ? 1.0 : flags;

	Surf s;
	s.N = N;
	s.Ngeo = Ngeo;
	s.V = V;
	s.F0 = lerp(float3(0.04, 0.04, 0.04), GXLIN(saturate(alb * 1.25)), metal);
	s.power = exp2(3.0 + 7.0 * gloss);
	s.wrap = MatTune.x * matte;
	float ndv = saturate(dot(N, V));
	float fr = 1.0 - ndv;
	float fr2 = fr * fr;
	s.sheen = MatTune.y * matte * fr2 * fr;
	// normalized Blinn-Phong, (n + 8) / (8 pi), capped so a tight lobe does not blow out in LDR
	s.norm = min((s.power + 8.0) * 0.0398, 6.0);
	// GeneralsX @feature dhaap 30/11/2026 ModernTeamColor: painted house colour (strongly saturated paint) is a coated layer.
	// teamW = 0 (option off, c48 = 0) leaves every term below as before.
	float teamW = (TeamParams.x > 0.0) ? smoothstep(0.6, 0.72, sat) * smoothstep(0.5, 0.7, paint) : 0.0;
	float3 Ncb = normalize(lerp(Ngeo, N, 0.35));
	s.Nc = Ncb;
	s.coatPower = max(TeamParams2.z, 1.0);
	s.coatNorm = min((s.coatPower + 8.0) * 0.0398, 6.0);
	// GeneralsX @feature dhaap 07/12/2026 ModernSpecularAA: a pixel covers a spread of normals (procedural bump, sidecar normal
	// maps, curved low-poly parts at distance). Their screen-space variance widens the lobe (Blinn-Phong power -> alpha^2 =
	// 2 / (p + 2), + variance, back to a power), so a highlight narrower than a pixel turns into a dimmer, wider one instead
	// of flickering on and off between frames. The clearcoat uses the variance of its own (smoother) normal.
	float glossEnv = gloss;
	[branch] if (SpecAA.x > 0.0)
	{
		float3 dnx = ddx(N);
		float3 dny = ddy(N);
		float var = min(SpecAA.x * (dot(dnx, dnx) + dot(dny, dny)), SpecAA.y);
		s.power = max(2.0 / (2.0 / (s.power + 2.0) + var) - 2.0, 1.0);
		s.norm = min((s.power + 8.0) * 0.0398, 6.0);
		float3 dcx = ddx(Ncb);
		float3 dcy = ddy(Ncb);
		float varC = min(SpecAA.x * (dot(dcx, dcx) + dot(dcy, dcy)), SpecAA.y);
		s.coatPower = max(2.0 / (2.0 / (s.coatPower + 2.0) + varC) - 2.0, 1.0);
		s.coatNorm = min((s.coatPower + 8.0) * 0.0398, 6.0);
		// reflection blur: roughness r = 1 - gloss, alpha = r^2, alpha' = sqrt(alpha^2 + variance)
		float r = 1.0 - gloss;
		glossEnv = 1.0 - sqrt(sqrt(r * r * r * r + var * SpecAA.z));
	}

	s.ggx = Variation.w;
	s.a2 = 2.0 / (s.power + 2.0);
	s.ndv = max(ndv, 1e-3);

	float3 diffSum = float3(0.0, 0.0, 0.0);
	float3 ambSum = float3(0.0, 0.0, 0.0);
	float3 specSum = float3(0.0, 0.0, 0.0);
	float3 coatSum = float3(0.0, 0.0, 0.0);
	float4 shroud = float4(0.0, 0.0, 0.0, 1.0);	// fog of war (ShroudObject.hlsli)
	float shroudClear = 1.0;
	[branch] if (ObjShroud[0].x > 0.0)
		shroud = ObjectShroud(P, shroudClear);
#ifdef SUN_SHADOWS
	float sunVis = SunShadowSoft(P, Ngeo, i.vpos);	// GeneralsX @feature dhaap 11/12/2026 ModernShadowSoftness
	[branch] if (ObjShroud[0].x > 0.0)
		sunVis = lerp(sunVis / max(CloudShade(P), 0.2), sunVis, shroudClear);
	EvalLight(Lights[0],  Lights[1],  Lights[2],  Lights[3],  P, s, sunVis, diffSum, ambSum, specSum, coatSum);
	EvalLight(Lights[4],  Lights[5],  Lights[6],  Lights[7],  P, s, sunVis, diffSum, ambSum, specSum, coatSum);
	EvalLight(Lights[8],  Lights[9],  Lights[10], Lights[11], P, s, sunVis, diffSum, ambSum, specSum, coatSum);
	EvalLight(Lights[12], Lights[13], Lights[14], Lights[15], P, s, sunVis, diffSum, ambSum, specSum, coatSum);
#else
	float sunVis = 1.0;
	EvalLight(Lights[0],  Lights[1],  Lights[2],  Lights[3],  P, s, diffSum, ambSum, specSum, coatSum);
	EvalLight(Lights[4],  Lights[5],  Lights[6],  Lights[7],  P, s, diffSum, ambSum, specSum, coatSum);
	EvalLight(Lights[8],  Lights[9],  Lights[10], Lights[11], P, s, diffSum, ambSum, specSum, coatSum);
	EvalLight(Lights[12], Lights[13], Lights[14], Lights[15], P, s, diffSum, ambSum, specSum, coatSum);
#endif

	// ambient: sky/ground hemisphere, darker towards the object's base on static meshes
	float baseT = saturate((P.z - MatClass.w) * MatClass.z);
	float baseOcc = 1.0 - 0.42 * (1.0 - baseT * baseT * (3.0 - 2.0 * baseT)) * step(1e-6, MatClass.z);
	// grime / bounce occlusion near the base also takes a little off the direct light
	float baseDirect = GXLIN1(lerp(1.0, baseOcc, 0.35));
	float3 hemi = GXLIN(lerp(GroundTint.rgb, SkyTint.rgb, N.z * 0.5 + 0.5)) * GXLIN1(baseOcc);
	// estimated metals keep part of their diffuse (the estimate is a guess; pure black metals look wrong in LDR)
	float kd = 1.0 - 0.55 * metal * matOn;
	// GeneralsX @feature dhaap 07/12/2026 ModernHDR: colour inputs in linear light (GXLIN is the identity otherwise)
	float3 meL = GXLIN(me);
	float3 litIn = meL + GXLIN(ma) * (GXLIN(GlobalAmbient.rgb) * hemi + ambSum * GXLIN1(baseOcc)) * GXLIN1(pbrAO) + GXLIN(md.rgb) * diffSum * (baseDirect * GXLIN1(meshDirect));	// GeneralsX @feature dhaap 08/12/2026 ModernPBRMaps AO
	// GeneralsX @feature dhaap 30/11/2026 ModernFacadeLighting: a facade is not one even value from top to bottom.
	//  - height gradient over the whole object (direct + ambient): darker towards the ground, a touch brighter at the top
	//  - warm sunlight bounced off the ground onto side faces near the base (fades with height and on up-facing faces)
	//  - smooth-shaded convex edges (curvature of the interpolated normal) catch a little more light
	[branch] if (Facade.x > 0.0)
	{
		float h = max(P.z - MatClass.w, 0.0);
		// ease-out: most of the change happens in the lower part, the upper storeys and roof stay near full light
		float gt = 1.0 - saturate(h * Facade.y);
		gt = 1.0 - gt * gt;
		// contact: the last few units above the ground see little sky and little sun
		float ct = 1.0 - saturate(h * FacadeContact.y);
		float darken = (1.0 - gt) * Facade.x + ct * ct * FacadeContact.x;
		// up-facing parts near the ground (aprons, pads, steps) still see the open sky: mostly spared
		darken *= 1.0 - 0.8 * smoothstep(0.35, 0.85, Ngeo.z);
		float facadeMul = (1.0 + FacadeBounce.w * gt) * (1.0 - darken);
		float side = saturate(1.0 - abs(Ngeo.z) * 1.15);
		float bt = 1.0 - saturate(h * Facade.z);
		float3 bounce = GXLIN(FacadeBounce.rgb) * (bt * side * saturate(0.75 - 0.5 * N.z));
		// curvature (1 / radius) of the vertex normal: dN = dP / r on a sphere; > 0 convex
		float curv = dot(ddx(Ngeo), dp1) / max(dot(dp1, dp1), 1e-6) + dot(ddy(Ngeo), dp2) / max(dot(dp2, dp2), 1e-6);
		float edge = 1.0 + Facade.w * saturate(curv * 0.5);
		litIn = ((litIn - meL) * GXLIN1(edge) + bounce * GXLIN(md.rgb)) * GXLIN1(facadeMul) + meL;
	}
	float3 lit = TonemapHeadroom(litIn);

	float4 base = lerp(float4(1.0, 1.0, 1.0, 1.0), float4(tex.rgb, alpha), flags);
	// GeneralsX @feature dhaap 30/11/2026 ModernTeamColor albedo: the base texture's high-pass luminance comes back as a value
	// change (panel lines, rivets, cloth folds), cavities / worn edges go towards the grey under the tint, and the colour is
	// pulled a little into the scene's tonal range (less saturation and value) instead of a flat neon fill.
	[branch] if (teamW > 0.0)
	{
		float hp = h0 - lumBlur;
		[branch] if (flags < 0.5)
		{
			// untextured: no albedo detail, so world-space value noise stands in: vertical grime streaks + fine mottling
			hp = (ValueNoise(P * float3(0.3, 0.3, 0.05)) - 0.5) * 0.45 + (ValueNoise(P * 1.1) - 0.5) * 0.2;
		}
		float grey = Luma(GXLIN(md.rgb) * base.rgb);
		float vmod = 1.0 + clamp(hp * 3.0, -1.0, 1.0) * TeamParams.x;
		float wear = smoothstep(0.03, 0.14, abs(hp)) * TeamParams2.x;
		// work on the surface colour (texture x material diffuse) and fold the change back into the base factor
		float3 surf = GXLIN(md.rgb) * base.rgb;
		float3 painted = lerp(grey.xxx, surf, 1.0 - TeamParams.y) * (1.0 - TeamParams.z) * vmod;
		painted = lerp(painted, grey.xxx * (hp < 0.0 ? 0.7 : 1.05), wear);
		base.rgb *= lerp(float3(1.0, 1.0, 1.0), painted / max(surf, 1e-3), teamW);
	}
	base.rgb *= Variation.rgb;	// GeneralsX @feature dhaap 10/12/2026 ModernPropVariation
	// GeneralsX @feature dhaap 08/12/2026 ModernBattleDamage: char / soot on the albedo, embers (emissive) in the char's creases
	float bdDull = 0.0;
	float3 bdDbg = float3(-1.0, 0.0, 0.0);
	float3 bdEmber = float3(0.0, 0.0, 0.0);
	[branch] if (Battle.x + Battle.y > 0.0)
	{
		float nBig = ValueNoise(P * 0.03);
		float nMid = ValueNoise(P * 0.11 + 17.0);
		float nFine = ValueNoise(P * 0.4 + 41.0);
		float nStreak = ValueNoise(P * float3(0.16, 0.16, 0.025) + 7.0);	// soot runs up the walls
		float crease = saturate((lumBlur - h0) * 5.0) * flags;			// dark texels below the local mean: seams, cracks, openings
		float field = nBig * 0.55 + nMid * 0.3 + nFine * 0.15;
		float amt = Battle.x;
		float sootT = 0.95 - amt * 0.9;
		float soot = smoothstep(sootT - 0.2, sootT + 0.2, field + 0.35 * (nStreak - 0.5) + 0.15 * crease) * saturate(amt * 3.0);
		float charT = 1.05 - amt * 0.75;
		float charM = smoothstep(charT - 0.06, charT + 0.12, field + 0.2 * crease + 0.08 * (nFine - 0.5)) * saturate(amt * 2.0 - 0.2);
		// house colour keeps more of itself (who owns the ruin must stay readable)
		float keep = 1.0 - 0.6 * teamW;
		soot *= keep;
		charM *= keep;
		// soot: darker, a little desaturated and brown; char: near-black with a trace of the texture
		float3 surfB = base.rgb;
		float lumB = Luma(surfB);
		float3 sooted = lerp(surfB, lumB * GXLIN(float3(0.95, 0.88, 0.8)), 0.5) * 0.45;
		surfB = lerp(surfB, sooted, soot);
		float3 charred = surfB * 0.2 + GXLIN(float3(0.06, 0.053, 0.047));
		surfB = lerp(surfB, charred, charM * 0.9);
		base.rgb = surfB;
		bdDull = saturate(max(charM, soot * 0.6));

		// embers: in the texture's creases and along thin noise cracks, only deep inside the char and in sparse clusters,
		// anti-aliased by the noise footprint (lines thinner than a pixel get dimmer, not wider)
		float nCrack = ValueNoise(P * 0.5 + 63.0);
		float cw0 = 0.012;
		float cw = max(fwidth(nCrack) * 0.75, cw0);
		float crack = saturate(1.0 - abs(nCrack - 0.5) / cw) * (cw0 / cw);
		// texture creases glow only in spots (else long dark texture lines turn into orange stripes)
		float sites = max(smoothstep(0.5, 0.9, crease) * smoothstep(0.62, 0.8, nFine), crack);
		float cluster = smoothstep(0.45, 0.7, ValueNoise(P * 0.07 + 91.0));
		float hot = sites * cluster * smoothstep(0.6, 0.95, charM) * Battle.y;
		// flicker: slow drifting hot spots plus a faster shimmer
		float fl = ValueNoise(float3(P.xy * 0.09, Battle.z * 0.9)) * 0.7 + ValueNoise(float3(P.yx * 0.31, Battle.z * 3.1)) * 0.3;
		fl = saturate(fl * 1.6 - 0.35);
		bdDbg = float3(charM, soot, hot);
		// colour: deep orange, towards yellow where it flares
		bdEmber = lerp(float3(1.0, 0.2, 0.03), float3(1.0, 0.5, 0.14), fl) * (hot * (0.3 + 1.7 * fl * fl) * 1.2);
	}
	// GeneralsX @feature dhaap 22/12/2026 ModernBuildingDamage impact holes (see c110)
	float holeDbg = 0.0;
	float holeNear = 100.0;
	[branch] if (HoleInfo.x > 0.5)
		holeNear = min(MarkSetDist2(P, HoleG[0], HoleG[1], HoleG[2], HoleG[3]), MarkSetDist2(P, HoleG[4], HoleG[5], HoleG[6], HoleG[7]));
	[branch] if (holeNear < 9.8)	// 2.8 radii along the wall, 1.4 off it
	{
		float inside = 0.0, sootH = 0.0, dustH = 0.0, lip = 0.0, spall = 0.0, cracks = 0.0, bestR = 2.0;
		float3 bestN = float3(0.0, 0.0, 1.0), bestLat = float3(0.0, 0.0, 0.0);
		float bestRad = 1.0, bestJag = 1.0;
#ifdef HOLE_CUT
		float inRim = 0.0, through = 0.0, rimDepth = 0.0;
		float3 rimP = P, rimN = Ngeo;
#endif
		[loop] for (int h = 0; h < 8; ++h)
		{
			if (h >= (int)HoleInfo.x)
				break;
			float4 hp = HoleP[h];
			float4 hn = HoleN[h];
			float3 d = P - hp.xyz;
			float dn = dot(d, hn.xyz);
			float3 lat = d - dn * hn.xyz;
			// cheap reject first: almost every pixel of the building is far from every hole (no noise evaluated there)
			float rl = length(lat) / hp.w;
			[branch] if (rl < 2.8 && abs(dn) < 1.4 * hp.w)
			{
			// only surfaces near the hit wall: not the far side of the building
			float slab = 1.0 - smoothstep(0.7, 1.4, abs(dn) / hp.w);
			// torn edge: two octaves of noise on the radius (the scale follows the hole size)
			float jag = HoleJag(P, hp.w, h);
			float r = rl * jag;
#ifdef HOLE_CUT
			r = max(r, rl * 0.93);	// never past the 1.1 radii where the wall was probed (W3DBuildingDamage wallAround)
#endif
#ifdef HOLE_CUT
			// ModernWallBreach (scorch + 2 = cut): the wall is gone inside the edge. Walk the view ray through the wall's thickness: it
			// either meets the broken edge (drawn below) or gets through (clipped, W3DWallBreach drew the room behind)
			bool cut = hn.w > 1.5;
			hn.w = cut ? hn.w - 2.0 : hn.w;
			[branch] if (cut && r < 1.0 && dot(Ngeo, hn.xyz) > 0.35 && slab > 0.5)
			{
				float thick = 1.1 + 0.3 * hp.w;
				float3 stepV = -V * (thick / 6.0 / max(dot(V, hn.xyz), 0.12));
				float met = 0.0;
				[loop] for (int k = 1; k <= 6; ++k)
				{
					float3 qd = P + stepV * (float)k - hp.xyz;
					float3 ql = qd - dot(qd, hn.xyz) * hn.xyz;
					float rq = length(ql) / hp.w;
					rq *= max(HoleJag(P + stepV * (float)k, hp.w, h), 0.93);
					if (rq >= 1.0)
					{
						met = (float)k / 6.0;
						rimP = P + stepV * (float)k;
						rimN = -ql;
						break;
					}
				}
				rimDepth = met;
				inRim = max(inRim, met > 0.0 ? 1.0 : 0.0);
				through = max(through, met > 0.0 ? 0.0 : 1.0);
			}
			inside = max(inside, cut ? 0.0 : (1.0 - smoothstep(0.94, 1.0, r)) * slab);
#else
			inside = max(inside, (1.0 - smoothstep(0.94, 1.0, r)) * slab);
#endif
			sootH = max(sootH, (1.0 - smoothstep(1.0, 1.5, rl * (0.85 + 0.3 * jag))) * slab * hn.w);	// narrow burn ring
			dustH = max(dustH, (1.0 - smoothstep(1.0, 2.6, rl * (0.8 + 0.4 * jag))) * slab);	// pale pulverised-concrete halo
			lip = max(lip, smoothstep(0.78, 0.96, r) * (1.0 - smoothstep(1.04, 1.22, r)) * slab);
			// spalled ring: patches of the outer skin knocked off around the hole
			float sp = (1.0 - smoothstep(1.1, 1.7, r)) * step(1.0, r) * smoothstep(0.36, 0.48, ValueNoise(P * (2.6 / hp.w) + (float)h * 5.7));
			spall = max(spall, sp * slab);
			// radial cracks out of bigger holes: thin dark lines along the angle, fading out by ~2.2 r
			float3 t1h = normalize(abs(hn.z) < 0.9 ? cross(hn.xyz, float3(0.0, 0.0, 1.0)) : float3(1.0, 0.0, 0.0));
			float ang = atan2(dot(lat, cross(hn.xyz, t1h)), dot(lat, t1h));
			float cn = ValueNoise(float3(ang * 2.2 + rl * 0.5, (float)h * 9.1, 0.0));
			float cw = max(fwidth(cn) * 0.8, 0.02);
			float cl = saturate(1.0 - abs(cn - 0.5) / cw) * smoothstep(1.0, 1.1, r) * (1.0 - smoothstep(1.4, 2.3, rl));
			cracks = max(cracks, cl * slab * smoothstep(1.5, 3.0, hp.w));
			if (r < bestR && slab > 0.5)
			{
				bestR = r; bestN = hn.xyz; bestLat = lat; bestRad = hp.w; bestJag = jag;
			}
			}
		}
		float lumH = Luma(base.rgb);
		// scorch / dust halo around the hole, cracks, then the chipped lip and spalls showing pale fresh concrete
		base.rgb = lerp(base.rgb, lerp(lumH.xxx, GXLIN(float3(0.74, 0.72, 0.68)), 0.7), dustH * 0.75);
		base.rgb = lerp(base.rgb, lerp(base.rgb, lumH.xxx * GXLIN(float3(0.9, 0.84, 0.78)), 0.7) * 0.4, sootH * 0.55);
		base.rgb *= 1.0 - 0.75 * cracks;
		float3 concrete = GXLIN(float3(0.78, 0.75, 0.69)) * (0.82 + 0.36 * ValueNoise(P * 2.3));
		base.rgb = lerp(base.rgb, concrete, saturate(lip + spall * 0.75) * (1.0 - inside));
		[branch] if (inside > 0.001)
		{
			// in the wall plane, in hole radii: u across, v up the wall
			float3 t1 = normalize(abs(bestN.z) < 0.9 ? cross(bestN, float3(0.0, 0.0, 1.0)) : float3(1.0, 0.0, 0.0));
			float3 t2 = cross(bestN, t1);
			float2 q = float2(dot(bestLat, t1), dot(bestLat, t2)) / bestRad;
			float rr = saturate(bestR);
			// the bowl is about half a radius deep (deeper in the middle); the lip shades it where the sun comes in at a slant:
			// walk from the point towards the sun across the bowl, in shadow if that leaves the hole before rising out of it
			float3 L0 = Lights[0].xyz;
			float ln = max(dot(bestN, L0), 0.12);
			float2 lq = float2(dot(L0, t1), dot(L0, t2)) / ln;
			lq *= min(1.0, 1.6 / max(length(lq), 1e-3));	// grazing sun: the shadow reaches at most across the bowl
			float depth = 0.42 * (1.0 - rr * rr);
			float2 qs = q + lq * depth;
			float shadow = smoothstep(0.9, 1.05, length(qs) * bestJag);
			// the bowl walls face the centre: the side opposite the sun catches light, the middle is dark rubble
			float3 latDir = normalize(float3(q, 0.0) + 1e-4);
			float3 nbl = normalize(float3(-q * 1.4, 1.0));
			float3 Lp = float3(lq * ln, ln);
			float bowl = saturate(dot(nbl, normalize(Lp))) / max(ln, 0.25);
			float grain = ValueNoise(P * (3.0 / bestRad) + 11.0) * 0.6 + ValueNoise(P * 9.0 + 5.0) * 0.4;
			float3 interior = GXLIN(float3(0.62, 0.6, 0.56)) * (0.55 + 0.75 * grain);	// fresh broken concrete, paler than the weathered skin
			float light = lerp(0.07, 0.8, (1.0 - shadow)) * lerp(0.4, 1.0, bowl) * lerp(0.12, 1.0, smoothstep(0.0, 0.75, rr));	// sky-lit shadow, occluded core
			light *= lerp(1.0, 0.3, saturate(bestN.z * 2.0 - 0.6));	// a hole in a roof looks into the dark building, not at a sunlit floor
			// rebar: bars across the hole (two directions), rusty, broken off in places, lit like the bowl but not shadowed as hard
			// bent, torn bars (mostly vertical, a few horizontal), not a clean grid
			float bend = (ValueNoise(P * 0.35 + 31.0) - 0.5) * 1.2;
			float bu = frac(dot(P, t1) / 1.7 + bend), bv = frac(dot(P, t2) / 2.3 - bend * 0.7);
			float bwu = max(fwidth(bu) * 0.8, 0.035), bwv = max(fwidth(bv) * 0.8, 0.035);
			float bar = max(saturate(1.0 - abs(bu - 0.5) / bwu), saturate(1.0 - abs(bv - 0.5) / bwv) * step(0.6, ValueNoise(P * 0.5 + 77.0)));
			bar *= smoothstep(2.5, 4.0, bestRad) * smoothstep(0.35, 0.6, rr);
			bar *= step(0.5, ValueNoise(P * 0.7 + 23.0));
			float3 rebar = GXLIN(float3(0.34, 0.2, 0.12)) * lerp(0.3, 1.0, 1.0 - shadow * 0.7);
			interior = lerp(interior * light, rebar, bar * 0.9);
			base.rgb = lerp(base.rgb, interior, inside);
			bdDull = max(bdDull, inside);
			holeDbg = inside;
		}
#ifdef HOLE_CUT
		clip(0.5 - through);
		[branch] if (inRim > 0.5)
		{
			// the broken section of the wall: a skin of plaster, then coarse concrete, darker towards the room
			float3 Nr = normalize(rimN + 1e-4 + (float3(ValueNoise(rimP * 2.1), ValueNoise(rimP * 2.1 + 17.0), ValueNoise(rimP * 2.1 + 41.0)) - 0.5) * length(rimN) * 1.3);
			float grainR = ValueNoise(rimP * 2.7) * 0.6 + ValueNoise(rimP * 7.0) * 0.4;
			float3 sect = GXLIN(float3(0.74, 0.71, 0.65)) * (0.45 + 0.95 * grainR);
			sect = lerp(base.rgb, sect, smoothstep(0.1, 0.25, rimDepth));
			float sunR = saturate(dot(Nr, Lights[0].xyz)) * smoothstep(0.0, 0.2, dot(bestN, Lights[0].xyz));
			base.rgb = sect * lerp(0.75, 1.5, sunR) * lerp(0.3, 1.6, saturate(Nr.z * 0.7 + 0.45)) * (1.0 - 0.4 * rimDepth);	// the lower edge catches the sky, the upper one is in shade
			bdDull = 1.0;
			holeDbg = 1.0;
		}
#endif
		bdDull = max(bdDull, max(max(sootH, dustH) * 0.6, spall * 0.5));
	}
#ifdef HOLE_CUT
	// GeneralsX @feature dhaap 27/12/2026 ModernVoxelDestruction: clip the carved volume; ragged edge, pale broken lip, soot around it
	[branch] if (abs(VoxGrid.w) > 0.5)
	{
		// the inner side: bare plaster / sheet in the wall's own colour (its texture a few mips up, so no windows or
		// signs show through), in the shade of the room
		[branch] if (inner > 0.5)
		{
			float3 wc = GXLIN(tex2Dlod(BaseTex, float4(i.uv, 0.0, 5.5)).rgb);
			float wl = dot(wc, float3(0.3, 0.55, 0.15));
			// GeneralsX @bugfix dhaap 29/12/2026 the team's paint is on the outside only: a shallow hole in a painted roof showed a blue sheet
			float3 painted = wc * md.rgb;
			float pm = max(painted.r, max(painted.g, painted.b));
			float team = smoothstep(0.35, 0.65, (pm - min(painted.r, min(painted.g, painted.b))) / max(pm, 1e-3));
			wc = lerp(wc, max(wl, GXLIN1(0.42)).xxx * float3(1.0, 0.97, 0.91), team);
			lit = lerp(lit, dot(lit, float3(0.3, 0.55, 0.15)).xxx, team);
			base.rgb = lerp(float3(wl, wl * 0.98, wl * 0.93), wc, 0.5) * (0.75 + 0.4 * (ValueNoise(P * 2.7) * 0.6 + ValueNoise(P * 7.0) * 0.4));
			// (0.45: the pale inside of a roof in full sun read as a bright disc lying on the roof, USA Command Center)
			lit = lit * 0.45 + GXLIN(float3(0.07, 0.068, 0.064));	// a room is never black: light comes in through what is open
			bdDull = 1.0;
		}
		float3 vg = float3(dot(VoxRow0, float4(P, 1.0)), dot(VoxRow1, float4(P, 1.0)), dot(VoxRow2, float4(P, 1.0)));
		float2 vd = VoxSample(vg);
		[branch] if (vd.x + vd.y > 0.015)
		{
			float vs = 1.0 / VoxGrid.z;
			// fine raggedness only: the shape of the break is in the density, and the walls' broken edges (W3DVoxelDestruction
// Mesher::edges) follow its half-way line
float jag = ValueNoise(P * (2.3 * vs)) * 0.4 + ValueNoise(P * (6.5 * vs)) * 0.6;
			float dj = vd.x + (jag - 0.5) * VoxTiles.w * smoothstep(0.02, 0.3, vd.x);
			clip(0.5 - dj);
			float grainV = ValueNoise(P * 2.7) * 0.6 + ValueNoise(P * 7.0) * 0.4;
			// soot and dust thrown over the wall around the break, in streaks
			float sootV = saturate(vd.y * 1.3) * (0.35 + 0.65 * ValueNoise(P * 0.45 + 3.0));
			base.rgb = lerp(base.rgb, base.rgb * 0.32 + GXLIN(float3(0.05, 0.045, 0.04)), sootV * 0.75);
			// cracked, spalled skin next to the break, then the pale broken edge
			// GeneralsX @bugfix dhaap 28/12/2026 ... but only near the break, measured along the surface: a wall or roof that
			// runs beside the carved volume has this density all over and turned into one pale sheet (China Bunker roof)
			float edgeW = (0.5 - dj) / max(abs(ddx(vd.x)) + abs(ddy(vd.x)), 1e-5) * length(dp1);
			float spallV = smoothstep(0.12, 0.3, dj) * step(0.45, ValueNoise(P * (3.1 * vs) + 11.0)) * (1.0 - smoothstep(1.0, 2.6, edgeW));
			float lipV = smoothstep(0.3, 0.47, dj) * (1.0 - smoothstep(0.35, 1.0, edgeW));
			float3 paleV = GXLIN(float3(0.72, 0.69, 0.63)) * (0.55 + 0.75 * grainV);
			base.rgb = lerp(base.rgb, paleV, max(lipV, spallV * 0.7));
			bdDull = max(bdDull, max(sootV, lipV));
			holeDbg = max(holeDbg, lipV);
		}
	}
#endif
	// GeneralsX @feature dhaap 24/12/2026 ModernBuildingDamage bullet chips: small torn pits with a pale crushed rim
	[branch] if (HoleInfo.z > 0.5)
	{
		float c2 = min(min(MarkSetDist2(P, ChipG[0], ChipG[1], ChipG[2], ChipG[3]), MarkSetDist2(P, ChipG[4], ChipG[5], ChipG[6], ChipG[7])),
			min(MarkSetDist2(P, ChipG[8], ChipG[9], ChipG[10], ChipG[11]), MarkSetDist2(P, ChipG[12], ChipG[13], ChipG[14], ChipG[15])));
		c2 = min(c2, min(MarkSetDist2(P, ChipG[16], ChipG[17], ChipG[18], ChipG[19]), MarkSetDist2(P, ChipG[20], ChipG[21], ChipG[22], ChipG[23])));
		[branch] if (c2 < 6.8)
		{
			float rj = sqrt(c2) * (0.7 + 0.6 * ValueNoise(P * 3.0));
			float pit = 1.0 - smoothstep(0.75, 1.0, rj);
			float rim = (1.0 - smoothstep(1.2, 2.1, rj)) * (1.0 - pit);
			float3 pale = GXLIN(float3(0.74, 0.71, 0.66)) * (0.8 + 0.4 * ValueNoise(P * 3.1));
			base.rgb = lerp(base.rgb, pale, rim * 0.7);
			base.rgb = lerp(base.rgb, GXLIN(float3(0.2, 0.18, 0.165)) * (0.5 + 0.8 * saturate(rj)), pit * 0.92);
			bdDull = max(bdDull, max(pit, rim * 0.6));
			holeDbg = max(holeDbg, pit);
		}
	}
	float3 color = lit * base.rgb * kd;

	// environment: sky above / ground below the reflected vector, blurred by roughness; roughness-limited Fresnel
	float3 R = reflect(-V, N);
	float blur = 1.0 - glossEnv;	// GeneralsX @feature dhaap 07/12/2026 ModernSpecularAA (= gloss when off)
	float envT = saturate(R.z / (0.12 + 0.7 * blur) * 0.5 + 0.5);
	float3 env = GXLIN(lerp(EnvGround.rgb, EnvSky.rgb, envT));
	float3 Fenv = s.F0 + (max(gloss, s.F0) - s.F0) * (fr2 * fr2 * fr);
	// strongly saturated dielectrics (house colour stripes, signs) get less of the white sky rim so they stay readable
	float rimKeep = 1.0 - 0.85 * smoothstep(0.5, 0.9, sat) * (1.0 - metal);
	float envScale = lerp(EnvSky.w * rimKeep, EnvGround.w, metal) * baseOcc * lerp(0.6, 1.0, sunVis) * matOn * pbrAO;	// GeneralsX @feature dhaap 08/12/2026 ModernPBRMaps specular occlusion
	// fully saturated paint (house colour) keeps less specular: highlights must not wash out the team colour
	float specKeep = rimKeep;
	float3 added;
	// GeneralsX @feature dhaap 07/12/2026 ModernReflections: the reflected vector looks the per-map environment cube up (sky,
	// horizon, terrain, nearby buildings) at the mip of the surface roughness instead of the two-colour gradient; metals reflect
	// a little more, dark smooth texels on static meshes (windows) get a glass Fresnel reflection, the dielectric reflection
	// takes its energy from the diffuse, and the reflection weight goes into the G-buffer for the SSR pass.
	float gcls = 0.7 + 0.3 * saturate(metal);
	[branch] if (EnvParams.x > 0.0)
	{
		float mip = EnvParams.y * saturate(blur * blur * 1.3);
		float3 cube = GXLIN(EnvCubeLod(EnvCube, EnvCubeDir(R), mip).rgb);
		env = lerp(env, cube, EnvParams.z);
		envScale *= 1.0 + EnvParams.w * metal;
		float dielectric = saturate(Luma(Fenv) * min(envScale, 1.0)) * (1.0 - metal) * EnvParams2.z;
		color *= 1.0 - dielectric;
		// glass: dark, smooth, not earthy texels of static meshes (window panes); a sharp Fresnel reflection
		float glass = (1.0 - smoothstep(0.07, 0.2, hAlb)) * (1.0 - saturate(rough * 4.0)) * (1.0 - earthy) *
			step(1e-6, MatClass.y) * flags * EnvParams2.x;
		float Fg = 0.04 + 0.96 * (fr2 * fr2 * fr);
		float3 cubeG = GXLIN(EnvCubeLod(EnvCube, EnvCubeDir(R), 0.6).rgb);
		float gw = glass * Fg * baseOcc * lerp(0.6, 1.0, sunVis);
		color *= 1.0 - gw;
		float3 envAdd = env * Fenv * envScale;
		added = envAdd + cubeG * gw;	// (specular added below)
		// vehicle lacquer: units (not metal, not house colour, less on matte texels) reflect sky and ground on a smooth coat
		float lac = (UnitParams.x > 0.0) ? EnvParams2.w * (1.0 - metal) * (1.0 - 0.7 * matte) * (1.0 - teamW) * flags : 0.0;
		float fl = 1.0 - saturate(dot(Ncb, V));
		float Fl = 0.06 + 0.94 * (fl * fl) * (fl * fl) * fl;
		float3 cubeL = GXLIN(EnvCubeLod(EnvCube, EnvCubeDir(reflect(-V, Ncb)), 1.5).rgb);
		float lw = lac * Fl * baseOcc * lerp(0.6, 1.0, sunVis);
		color *= 1.0 - lw;
		added += cubeL * lw;
		float ssrW = saturate(Luma(Fenv) * envScale) * smoothstep(0.3, 0.6, gloss) * matOn + gw * 1.5 + lw * 1.5;
		gcls = (EnvParams2.y > 0.5) ? 0.7 + 0.3 * saturate(ssrW) : gcls;
	}
	else
	{
		added = env * Fenv * envScale;
	}
	added += specSum * (MatTune.z * specKeep * matOn);
	// GeneralsX @feature dhaap 30/11/2026 ModernUnitContact: units separate from the sand. Metal hulls reflect and highlight a little more, and
	// every unit surface gets a soft sky-coloured lift towards its silhouette (view-grazing), so the outline reads
	// against ground of the same value. House colour keeps half of the rim (its clearcoat already has one).
	[branch] if (UnitParams.x > 0.0)
	{
		added += env * Fenv * (EnvGround.w * UnitParams.y * metal * baseOcc * lerp(0.6, 1.0, sunVis) * matOn) +
			specSum * (MatTune.z * UnitParams.z * metal * matOn);
		added += GXLIN(EnvSky.rgb) * (fr2 * fr * UnitParams.x * lerp(0.6, 1.0, sunVis) * (1.0 - 0.5 * teamW));
	}
	// GeneralsX @feature dhaap 30/11/2026 ModernTeamColor clearcoat: instead of only suppressing the rim and the specular of
	// house colour, a thin white coat on the smooth normal adds a tight highlight and a modest Fresnel sky rim, so highlights
	// follow the roof / hull curvature without washing out the hue
	[branch] if (teamW > 0.0)
	{
		float3 Rc = reflect(-V, Ncb);
		float ncv = saturate(dot(Ncb, V));
		float fc = 1.0 - ncv;
		float Fcv = 0.04 + 0.96 * (fc * fc) * (fc * fc) * fc;
		float3 envC = GXLIN(lerp(EnvGround.rgb, EnvSky.rgb, saturate(Rc.z / 0.2 * 0.5 + 0.5)));
		// GeneralsX @feature dhaap 07/12/2026 ModernReflections: the coat reflects the environment cube (sharp mip)
		[branch] if (EnvParams.x > 0.0)
			envC = lerp(envC, GXLIN(EnvCubeLod(EnvCube, EnvCubeDir(Rc), 1.0).rgb), EnvParams.z);
		added += teamW * (coatSum * TeamParams.w + envC * (Fcv * TeamParams2.y * baseOcc * lerp(0.6, 1.0, sunVis)));
	}
	// GeneralsX @feature dhaap 08/12/2026 ModernBattleDamage: charred surfaces are matte (no gloss, no sky reflection); embers glow (not lit, HDR)
	added = added * (1.0 - 0.85 * bdDull) + bdEmber;
	// GeneralsX @feature dhaap 08/12/2026 ModernTimeOfDay night windows (see c55)
	[branch] if (NightWin.x > 0.0)
	{
		float wl = Luma(texG);
		float warm = saturate((texG.r - texG.b) * 3.0 + 0.4);
		float wm = smoothstep(NightWin.y, NightWin.z, wl) * lerp(0.3, 1.0, warm);
		[branch] if (NightWin.w > 0.5)
		{
			// day texture: only very bright, pale warm texels (lamp / lit window paint); saturated paint (hazard yellow,
			// team colour) and sand / concrete stay unlit
			float wmx = max(texG.r, max(texG.g, texG.b));
			float wsat = (wmx - min(texG.r, min(texG.g, texG.b))) / max(wmx, 1e-3);
			float order = step(texG.g, texG.r) * step(texG.b, texG.g);
			wm = smoothstep(NightWin.y, NightWin.z, wmx) * smoothstep(0.2, 0.35, wsat) * (1.0 - smoothstep(0.65, 0.8, wsat)) * order;
		}
		added += GXLIN(texG) * (wm * NightWin.x);
	}
	color = TonemapFinal(color + added);

	// debug (GX_MAT_DEBUG): 1 = material classes (R metal, G painted, B matte, brightness = gloss),
	// 2 = reflection + specular terms x2, 3 = base occlusion (R), parallax weight, N.V,
	// 4 = ModernTeamColor painted weight (R), c48.x, c49.z
	float3 dbg = float3(metal, paint, matte) * (0.35 + gloss);
	dbg = (MatTune.w > 1.5) ? saturate(added * 2.0) : dbg;
	dbg = (MatTune.w > 2.5) ? float3(baseOcc, pfade / max(MatClass.y, 1e-3), ndv) : dbg;
	dbg = (MatTune.w > 3.5) ? float3(teamW, saturate(TeamParams.x * 5.0), saturate(TeamParams2.z / 256.0)) : dbg;	// 4 = ModernTeamColor weight
	color = (MatTune.w > 0.5) ? dbg : color;
	color = (HoleInfo.y > 0.5 && holeDbg > 0.5) ? float3(1.0, 0.0, 1.0) : color;	// GX_HOLE_DEBUG=1: holes in magenta
	color = (HoleInfo.y > 1.5) ? float3(1.0, 0.0, 1.0) : color;	// GX_HOLE_DEBUG=2: every object with holes
#ifdef BATTLE_DEBUG
	color = (bdDbg.x >= 0.0) ? bdDbg : color;
#endif

	float fog = lerp(1.0, i.worldPosFog.w, FogColor.w);
	color = lerp(FogColor.rgb, color, fog);
	color = color * shroud.a + shroud.rgb;	// 1 and 0 without the shroud
#ifdef SUN_SHADOWS
	color = SunShadowDebug(color, sunVis);
#endif
	gcls = lerp(gcls, 0.7, bdDull);	// GeneralsX @feature dhaap 08/12/2026 ModernBattleDamage: no SSR on char
	gcls += (UnitParams.w > 0.5) ? 4.0 : 0.0;	// GeneralsX @feature dhaap 08/12/2026 ModernUnitReveal unit mask
	GX_PS_RETURN(float4(color, CoverageAlpha(md.a * base.a)), Ngeo, P, gcls)
}
