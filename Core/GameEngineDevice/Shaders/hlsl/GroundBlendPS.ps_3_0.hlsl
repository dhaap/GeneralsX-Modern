// GeneralsX @feature dhaap 10/12/2026 ModernGroundBlend (roadmap G2): objects sit in the terrain instead of on it.
// Runs in the scene at the AO split (after the opaque copy, before the weather passes, TAA, water and particles),
// blended onto the scene target (ONE, SRCALPHA): out = scene x a + rgb.
// For every mesh pixel (buildings, props, trees, units; not the terrain and not the ground cover scatter) the height
// above the terrain is read from a per-map terrain texture (a = vertex height byte, rgb = ground colour):
// - the base of the object takes the ground colour, lit here like the snow cover (map sun x N.L x sun visibility +
//   ambient), fading out over a band whose top edge is broken up by world-space noise (dust / dirt rising from the
//   ground, Frostbite-style terrain blending done in screen space); the surface structure of the object stays visible
//   through the local contrast of the opaque copy
// - a contact darkening in the lowest part of the band (the ground occludes the sky there)
//
// s0 = camera depth (point), s1 = opaque scene copy (linear), s2 = G-buffer (point), s3 = terrain map (linear, clamp),
// s7 = sun shadow map, s8 = cloud shade
// c0 = reconstruction, c1 = (zfar, HDR scene encoding (0|1), debug, shadow map active (0|1))
// c2-c9 = sun shadow receiver constants (ShadowCommon.hlsli), c10-c12 = camera -> world rows, c13 = G-buffer params
// c14 = map sun diffuse rgb, c15 = map ambient rgb
// c16 = world xy -> terrain map uv (scale xy, offset xy)
// c17 = (height byte -> world, band height props / buildings, band height units, noise scale (world))
// c18 = (blend strength, contact darkening, unit factor, 0)
#include "SceneAOCommon.hlsli"
#include "HDRCommon.hlsli"
#include "ShadowCommon.hlsli"

sampler2D DepthTex : register(s0);
sampler2D SceneTex : register(s1);
sampler2D GBufTex  : register(s2);
sampler2D TerrMap  : register(s3);
sampler2D WaterTex : register(s4);	// water mask (A = water surface height byte, 0 = dry; W3DPostProcess_WaterMask)
float4 Recon  : register(c0);
float4 Params : register(c1);
float4 GCamX  : register(c10);
float4 GCamY  : register(c11);
float4 GCamZ  : register(c12);
float4 GBufParams : register(c13);
float4 SunCol : register(c14);
float4 AmbCol : register(c15);
float4 MapUV  : register(c16);
float4 Band   : register(c17);
float4 Blend  : register(c18);
float4 WaterUV : register(c19);	// world xy -> water mask uv (0 = no mask)

float Hash21(float2 p)
{
	p = frac(p * float2(123.34, 456.21));
	p += dot(p, p + 45.32);
	return frac(p.x * p.y);
}

float ValueNoise(float2 p)
{
	float2 i = floor(p);
	float2 f = frac(p);
	f = f * f * (3.0 - 2.0 * f);
	float a = Hash21(i);
	float b = Hash21(i + float2(1.0, 0.0));
	float c = Hash21(i + float2(0.0, 1.0));
	float d = Hash21(i + float2(1.0, 1.0));
	return lerp(lerp(a, b, f.x), lerp(c, d, f.x), f.y);
}

float Luma(float3 c)
{
	return dot(c, float3(0.3, 0.59, 0.11));
}

float4 main(float2 uv : TEXCOORD0) : COLOR
{
	float s = SceneDepthAt(DepthTex, uv);
	float4 g = tex2Dlod(GBufTex, float4(uv, 0.0, 0.0));
	bool unit = g.w > 2.0;
	float cls = unit ? g.w - 4.0 : g.w;
	// meshes only: terrain (< 0.55) and the ground cover scatter (0.55 .. 0.65) are left alone
	bool valid = s < 0.9999 && GBufValid(g, s, GBufParams) && (unit || cls >= 0.65);
	clip(valid ? 1.0 : -1.0);

	float3 P = SceneViewPos(Recon, Params.x, uv, s);
	float3 Pw = float3(dot(GCamX.xyz, P) + GCamX.w, dot(GCamY.xyz, P) + GCamY.w, dot(GCamZ.xyz, P) + GCamZ.w);
	float3 Nw = GBufOctDecode(g.xy);
	float3 Nv = GBufWorldToView(Nw, GCamX, GCamY, GCamZ);
	if (dot(Nv, normalize(P)) > 0.0) Nw = -Nw;

	// meshes seen through water (pond / river beds): the water surface drawn later would show the tint through it
	if (WaterUV.x > 0.0)
	{
		float wa = tex2Dlod(WaterTex, float4(Pw.xy * WaterUV.xy + WaterUV.zw, 0.0, 0.0)).a;
		clip((wa > 0.002 && Pw.z < wa * Band.x + 0.5) ? -1.0 : 1.0);
	}
	float4 terr = tex2Dlod(TerrMap, float4(Pw.xy * MapUV.xy + MapUV.zw, 0.0, 0.0));
	float h = Pw.z - terr.a * Band.x;

	// ---- blend band: dirt rising from the ground line, ragged top edge ----
	float band = unit ? Band.z : Band.y;
	float2 q = Pw.xy / Band.w;
	float n = 0.6 * ValueNoise(q + Pw.z * 0.07) + 0.4 * ValueNoise(q * 3.1 + 7.7);
	float top = band * (0.55 + 0.9 * n);
	float b = 1.0 - smoothstep(0.0, top, h);
	b *= b;	// most of the colour right at the ground, a thin film higher up
	b *= step(-band, h);	// far below the terrain (pits, holes in the height field): nothing
	// down-facing undersides catch less of it than walls and up-facing ledges
	b *= 0.55 + 0.45 * saturate(Nw.z + 0.6);
	// GeneralsX @bugfix dhaap 11/12/2026 flat up-facing surfaces lying on the ground (foundation pads, aprons, helipads)
	// are not walls rising from it: only a thin dust film and no contact darkening (the sky above them is open).
	// They were taken as the foot of a wall and turned dark brown over their whole area.
	float flatUp = smoothstep(0.6, 0.9, Nw.z);
	b *= 1.0 - 0.8 * flatUp;
	b = saturate(b * Blend.x * (unit ? Blend.z : 1.0));

	// ---- contact darkening ----
	float ao = 1.0 - Blend.y * (unit ? Blend.z : 1.0) * (1.0 - smoothstep(0.0, band * 0.45, h)) * step(-band, h)
		* (1.0 - flatUp);

	// ---- the ground colour, lit like the snow cover ----
	float ndl = saturate(dot(Nw, SunShadowLight.xyz));
	float vis = (Params.w > 0.5) ? SunShadow(Pw, Nw) : 1.0;
	float3 light = AmbCol.rgb * SunBalanceAmb.rgb + SunCol.rgb * SunBalanceSun.rgb * (ndl * vis);
	// what rises onto the object is dust / soil, not grass: the ground colour desaturated toward a warm grey of the same
	// brightness, green ground (vegetation) much more so and a little darker (the soil under it)
	float gl = Luma(terr.rgb);
	float greenness = saturate((terr.g - max(terr.r, terr.b)) * 6.0);
	float3 soil = gl * float3(1.08, 1.0, 0.86);
	float3 dust = lerp(terr.rgb, soil * (1.0 - 0.15 * greenness), 0.45 + 0.45 * greenness);
	float3 alb = (Params.y > 0.5) ? pow(max(dust, 0.0), 2.2) : dust;
	// the object's own surface structure shows through (stone joints, planks, panel lines): local contrast of the copy
	float2 px = float2(abs(ddx(uv.x)), abs(ddy(uv.y)));
	float l0 = Luma(tex2Dlod(SceneTex, float4(uv, 0.0, 0.0)).rgb);
	float lb = 0.25 * (Luma(tex2Dlod(SceneTex, float4(uv + float2(2.5, 0.5) * px, 0.0, 0.0)).rgb)
		+ Luma(tex2Dlod(SceneTex, float4(uv - float2(2.5, 0.5) * px, 0.0, 0.0)).rgb)
		+ Luma(tex2Dlod(SceneTex, float4(uv + float2(0.5, -2.5) * px, 0.0, 0.0)).rgb)
		+ Luma(tex2Dlod(SceneTex, float4(uv - float2(0.5, -2.5) * px, 0.0, 0.0)).rgb));
	float detail = clamp(l0 / max(lb, 0.02), 0.6, 1.3);
	float3 dirt = alb * light * detail;
	dirt = (Params.y > 0.5) ? LinearToSRGB(max(dirt, 0.0)) : saturate(dirt);

	float4 outc = float4(dirt * b * ao, (1.0 - b) * ao);
	if (Params.z > 0.5)
		outc = float4(b, 1.0 - ao, saturate(h / max(band, 1.0)), 0.0);
	return outc;
}
