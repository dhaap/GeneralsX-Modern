// GeneralsX @feature dhaap 24/12/2026 ModernWallBreach: the generated room behind a hole cut through a building's wall
// (W3DWallBreach; vertex stage MeshLitVS with an identity world matrix). Real geometry: back wall, floor slabs, rubble, bent rebar.
// A pixel is kept only if its view ray passes the opening, so the room never shows outside the building. Lit by the sky through
// the opening (form factor) and by the sun patch the hole lets in.
//
// COLOR0 rgb = albedo, a = 1 room / 0 rebar (may stick out of the hole)
// c16 hole centre, radius   c17 outward normal, wall thickness   c18 sun direction   c19 sun colour   c20 eye   c21 sky ambient, debug
#include "Tonemap.hlsli"
#include "GBufCommon.hlsli"

float4 FogColor : register(c1);
float4 Hole     : register(c16);
float4 HoleNrm  : register(c17);
float4 SunDir   : register(c18);
float4 SunCol   : register(c19);
float4 EyePos   : register(c20);
float4 Ambient  : register(c21);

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
	float3 n = HoleNrm.xyz;
	float3 toEye = EyePos.xyz - P;
	float3 V = normalize(toEye);
	float3 N = normalize(i.normal);
	N = (dot(N, V) < 0.0) ? -N : N;
	float3 toHole = Hole.xyz - P;
	float behind = dot(toHole, n);	// distance behind the wall's face
	float room = step(0.5, i.color.a);
	// where the view ray crosses the wall
	float3 q = toHole - toEye * (behind / max(dot(toEye, n), 0.01));
	clip((room > 0.5 && (dot(q, q) > 1.21 * Hole.w * Hole.w || behind < 0.0)) ? -1.0 : 1.0);

	// sun through the opening: a ragged patch on the floor or a side wall
	float ln = dot(SunDir.xyz, n);
	float3 qs = toHole - SunDir.xyz * (behind / max(ln, 0.05));
	float rs = length(qs) / Hole.w * (0.72 + 0.6 * ValueNoise((Hole.xyz - qs) * (1.8 / Hole.w)));
	float sun = (1.0 - smoothstep(0.88, 1.04, rs)) * smoothstep(0.05, 0.15, ln);
	sun = (behind < 0.3) ? smoothstep(0.0, 0.1, ln) : sun;	// rebar out in the open
	float nl = saturate(dot(N, SunDir.xyz));
	// sky seen through the opening
	float d2 = dot(toHole, toHole);
	float3 H = toHole * rsqrt(max(d2, 1e-4));
	float area = Hole.w * Hole.w;
	float sky = area * saturate(dot(N, H) * 0.7 + 0.3) * saturate(dot(H, n) * 0.8 + 0.2) / (d2 + area);
	sky = (room < 0.5) ? max(sky, 0.25) : sky;
	float grain = ValueNoise(P * 1.1) * 0.5 + ValueNoise(P * 3.7) * 0.5;
	float3 albedo = GXLIN(i.color.rgb) * (0.4 + 1.2 * grain);
	// bare block walls: mortar courses, big damp / soot stains, dust-streaked; faded out where they get too fine
	float2 bl = (abs(N.z) > 0.6) ? P.xy * 0.45 : float2((abs(N.x) > abs(N.y) ? P.y : P.x) * 0.5, P.z * 0.95);
	bl.x += 0.5 * step(0.5, frac(bl.y * 0.5));
	float2 e = abs(frac(bl) - 0.5);
	float2 fw = max(fwidth(P.xy).x + fwidth(P.xy).y, fwidth(P.z)) * float2(0.5, 0.95);
	float mortar = max(smoothstep(0.42 - fw.x, 0.47, e.x), smoothstep(0.4 - fw.y, 0.46, e.y)) * saturate(1.0 - fw.y * 1.6);
	albedo *= 1.0 - 0.45 * mortar * room;
	albedo *= lerp(0.55, 1.1, smoothstep(0.3, 0.65, ValueNoise(P * 0.33 + 9.0)));
	albedo *= lerp(1.0, 0.6, saturate(behind * room / 13.0));	// the depth of the room goes dark
	// daylight entering: sky plus sunlight bounced off the ground outside; strong at the opening, falling off into the room
	float3 day = GXLIN(Ambient.rgb) + GXLIN(SunCol.rgb) * 0.4;
	float3 light = GXLIN(SunCol.rgb) * (nl * sun * 0.75) + day * (sky * 2.0 + 0.1 + 0.6 * exp(-max(behind, 0.0) * 0.2));
	float3 c = TonemapFinal(albedo * light);
	c = (Ambient.w > 0.5) ? float3(1.0, 0.0, 1.0) : c;
	c = lerp(FogColor.rgb, c, lerp(1.0, i.worldPosFog.w, FogColor.w));
	GX_PS_RETURN(float4(c, 1.0), N, P, 0.7)
}
