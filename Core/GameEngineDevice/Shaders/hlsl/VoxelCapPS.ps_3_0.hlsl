// GeneralsX @feature dhaap 27/12/2026 ModernVoxelDestruction: what a carved building shows where its wall is gone, and its debris
// (W3DVoxelDestruction; vertex stage MeshLitVS, world = the building, or the world itself for debris). Real geometry made from
// the voxel grid: the broken edges of the walls, storey slabs, partitions, rubble and rebar; the inner side of the walls is
// the back face of the building's own skin (MeshLitMatCut). Light is baked per face on the CPU (a march through the grid
// towards the sun and the sky). The material is the building's own: its main texture (s0), read a few mips up at the place
// the broken wall has on it, gives the colour; the broken inside is that colour paler and dustier with aggregate in it.
//
// COLOR0 r = tone / 2, g b = place on the building's texture, a = sky seen from the face (0..1)
// TEXCOORD0 x = sun reaches the face (0..1), y = kind:
//   0 partition (plaster)   0.12 the wall's skin (on debris)   0.25 broken section   0.5 slab (cast concrete)   0.75 rubble   1 rebar (rust)
// c16 sun direction   c17 sun colour   c18 eye   c19 sky ambient, debug   c20 x = cell size, y = 1: texture on s0
#include "Tonemap.hlsli"
#include "GBufCommon.hlsli"

sampler2D BaseTex : register(s0);
float4 FogColor : register(c1);
float4 SunDir   : register(c16);
float4 SunCol   : register(c17);
float4 EyePos   : register(c18);
float4 Ambient  : register(c19);
float4 Cell     : register(c20);

struct PSIn
{
	float2 uv          : TEXCOORD0;
	float4 worldPosFog : TEXCOORD1;
	float3 normal      : TEXCOORD2;
	float4 color       : COLOR0;
};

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

GX_PS_MAIN
{
	float3 P = i.worldPosFog.xyz;
	float3 V = normalize(EyePos.xyz - P);
	float3 N = normalize(i.normal);
	N = (dot(N, V) < 0.0) ? -N : N;
	float kind = i.uv.y;
	float isWall = 1.0 - smoothstep(0.03, 0.08, kind);
	float isSkin = smoothstep(0.03, 0.08, kind) * (1.0 - smoothstep(0.16, 0.2, kind));
	float isSect = smoothstep(0.16, 0.2, kind) * (1.0 - smoothstep(0.3, 0.4, kind));
	float isSlab = smoothstep(0.4, 0.45, kind) * (1.0 - smoothstep(0.55, 0.6, kind));
	float isRubble = smoothstep(0.6, 0.7, kind) * (1.0 - smoothstep(0.8, 0.9, kind));
	float isRust = smoothstep(0.9, 0.95, kind);
	float rough = saturate(isSect + isRubble);

	// broken faces are not flat: tilt the normal by coarse noise, so the lit / shaded sides of the fracture show
	float3 nv = float3(ValueNoise(P * 1.7), ValueNoise(P * 1.7 + 17.0), ValueNoise(P * 1.7 + 41.0)) - 0.5;
	float3 nf = float3(ValueNoise(P * 5.3 + 5.0), ValueNoise(P * 5.3 + 23.0), ValueNoise(P * 5.3 + 59.0)) - 0.5;
	N = normalize(N + (nv * 1.5 + nf * 0.7) * rough + nf * 0.12);

	// the building's own colour: where the wall is on its texture (blurred: no windows or signs), and the texture's mean
	float3 here = GXLIN(tex2Dlod(BaseTex, float4(i.color.gb, 0.0, 3.0)).rgb);
	float3 mean = GXLIN(tex2Dlod(BaseTex, float4(i.color.gb, 0.0, 7.0)).rgb);
	float3 fallback = GXLIN(float3(0.58, 0.56, 0.52));
	here = lerp(fallback, here, Cell.y);
	mean = lerp(fallback, mean, Cell.y);
	// GeneralsX @bugfix dhaap 29/12/2026 the team's paint does not go through the wall
	float hm = max(here.r, max(here.g, here.b)), mm = max(mean.r, max(mean.g, mean.b));
	float hs = smoothstep(0.4, 0.7, (hm - min(here.r, min(here.g, here.b))) / max(hm, 1e-3)) * (1.0 - isSkin);
	float ms = smoothstep(0.4, 0.7, (mm - min(mean.r, min(mean.g, mean.b))) / max(mm, 1e-3));
	here = lerp(here, fallback * 0.8, hs);
	mean = lerp(mean, fallback * 0.8, ms);
	float lumHere = dot(here, float3(0.3, 0.55, 0.15)), lumMean = dot(mean, float3(0.3, 0.55, 0.15));
	// what is under the paint: the same material, paler and dustier (fresh fracture), never darker than weathered concrete
	float3 core = lerp(here, float3(1.0, 0.97, 0.92) * max(lumHere, lumMean), 0.4) * 0.95 + GXLIN(float3(0.05, 0.047, 0.04));
	float3 plaster = lerp(mean, float3(1.0, 0.98, 0.94) * lumMean, 0.55) * 1.1 + GXLIN(float3(0.08, 0.08, 0.075));
	float3 concrete = lerp(GXLIN(float3(0.5, 0.49, 0.46)), mean, 0.3);
	float3 mat = plaster * isWall + here * isSkin + core * rough + concrete * isSlab;

	float grain = ValueNoise(P * 1.1) * 0.5 + ValueNoise(P * 3.7) * 0.5;
	float3 albedo = mat * (i.color.r * 2.0) * (0.7 + 0.6 * grain);
	// partitions: block courses with mortar, faded out where they get too fine
	float2 bl = (abs(N.z) > 0.6) ? P.xy * 0.45 : float2((abs(N.x) > abs(N.y) ? P.y : P.x) * 0.5, P.z * 0.95);
	bl.x += 0.5 * step(0.5, frac(bl.y * 0.5));
	float2 e = abs(frac(bl) - 0.5);
	float fwp = max(fwidth(P.x) + fwidth(P.y), fwidth(P.z));
	float mortar = max(smoothstep(0.42 - fwp * 0.5, 0.47, e.x), smoothstep(0.4 - fwp, 0.46, e.y)) * saturate(1.0 - fwp * 1.6);
	albedo *= 1.0 - 0.3 * mortar * isWall;
	// damp and soot stains; aggregate and voids in the broken sections
	albedo *= lerp(0.7, 1.08, smoothstep(0.3, 0.65, ValueNoise(P * 0.33 + 9.0)));
	float speck = ValueNoise(P * 9.0);
	float voids = smoothstep(0.62, 0.8, ValueNoise(P * 2.6 + 31.0));
	albedo *= lerp(1.0, (0.6 + 0.8 * speck) * (1.0 - 0.45 * voids), rough);
	albedo = lerp(albedo, GXLIN(float3(0.33, 0.2, 0.13)) * (0.6 + 0.8 * grain), isRust);

	float nl = saturate(dot(N, SunDir.xyz));
	float sun = i.uv.x;
	float sky = i.color.a;
	// daylight: sky plus sunlight bounced off the ground and the lit rubble; what the sky does not reach stays nearly black
	float3 day = GXLIN(Ambient.rgb) + GXLIN(SunCol.rgb) * 0.35;
	float hemi = saturate(N.z * 0.35 + 0.65);
	// sunlight thrown back by the ground onto the sides of what lies or stands in the open
	float bounce = sky * sky * saturate(0.75 - 0.6 * N.z) * 0.3;
	float3 light = GXLIN(SunCol.rgb) * (nl * sun * 0.9 + bounce) + day * (sky * (0.35 + 0.9 * sky) * hemi + 0.13);
	float3 c = TonemapFinal(albedo * light);
	c = (Ambient.w > 0.5) ? float3(0.0, 1.0, 1.0) : c;
	c = lerp(FogColor.rgb, c, lerp(1.0, i.worldPosFog.w, FogColor.w));
	GX_PS_RETURN(float4(c, 1.0), N, P, 0.7)
}
