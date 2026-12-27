// GeneralsX @feature dhaap 10/12/2026 ModernWeather: snow cover (W3DWeather).
// Runs in the scene at the AO split (like WeatherWetPS: after the opaque copy / SSR / SSGI, before TAA, water,
// translucent meshes and particles), blended onto the scene target (ONE, SRCALPHA): out = scene x (1 - c) + snow x c.
// Coverage c: up-facing surfaces only (snow slides off slopes steeper than ~50 degrees), broken up by world-space noise
// (drifts; thin snow lets the ground show through), per material class (terrain patchy so roads stay readable, roofs /
// trees / props fully, units a little). The snow is lit here: map sun x N.L x sun visibility (shadow map + cloud shade,
// ShadowCommon.hlsli) + map ambient, with the SunStrength / overcast balance, plus a faint sparkle in the sun.
//
// s0 = camera depth (point), s1 = opaque scene copy (linear: surface detail kept under the snow), s2 = G-buffer (point), s7 = sun shadow map, s8 = cloud shade
// c0 = reconstruction, c1 = (zfar, HDR scene encoding (0|1), debug, shadow map active (0|1))
// c2-c9 = sun shadow receiver constants (ShadowCommon.hlsli), c10-c12 = fog of war (ShroudView.hlsli), c18-c20 = camera -> world rows, c21 = G-buffer params
// c14 = (map sun diffuse rgb, time), c15 = (map ambient rgb, cover amount 0..1)
// c16 = (terrain cover, building / prop cover, unit cover, drift noise scale (world)), c17 = (snow albedo rgb, sparkle)
#include "SceneAOCommon.hlsli"
#include "HDRCommon.hlsli"
#include "ShadowCommon.hlsli"
#include "ShroudView.hlsli"	// c10-c12

sampler2D DepthTex : register(s0);
sampler2D SceneTex : register(s1);
sampler2D GBufTex  : register(s2);
sampler2D ShroudTex : register(s4);
float4 Recon  : register(c0);
float4 Params : register(c1);
float4 GCamX  : register(c18);
float4 GCamY  : register(c19);
float4 GCamZ  : register(c20);
float4 GBufParams : register(c21);
float4 SunCol : register(c14);
float4 AmbCol : register(c15);
float4 Cover  : register(c16);
float4 Snow   : register(c17);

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

float4 main(float2 uv : TEXCOORD0) : COLOR
{
	float s = SceneDepthAt(DepthTex, uv);
	float4 g = tex2Dlod(GBufTex, float4(uv, 0.0, 0.0));
	bool unit = g.w > 2.0;
	float cls = unit ? g.w - 4.0 : g.w;
	bool valid = s < 0.9999 && GBufValid(g, s, GBufParams) && AmbCol.w > 0.003;
	clip(valid ? 1.0 : -1.0);

	float3 P = SceneViewPos(Recon, Params.x, uv, s);
	float3 Pw = float3(dot(GCamX.xyz, P) + GCamX.w, dot(GCamY.xyz, P) + GCamY.w, dot(GCamZ.xyz, P) + GCamZ.w);
	float3 Nw = GBufOctDecode(g.xy);
	float3 Nv = GBufWorldToView(Nw, GCamX, GCamY, GCamZ);
	if (dot(Nv, normalize(P)) > 0.0) Nw = -Nw;

	// ---- coverage ----
	float kind = unit ? Cover.z : (cls < 0.55 ? Cover.x : Cover.y);
	float slope = smoothstep(0.62, 0.86, Nw.z);
	float2 q = Pw.xy / Cover.w;
	float n = 0.6 * ValueNoise(q) + 0.28 * ValueNoise(q * 2.9 + 5.3) + 0.12 * ValueNoise(q * 8.7 + 1.9);
	// thinner snow (less amount / class factor) keeps only the higher drifts
	float th = 1.0 - kind * AmbCol.w;
	float drift = smoothstep(th - 0.08, th + 0.12, n + 0.25 * (Nw.z - 0.86));
	float c = saturate(slope * drift * min(1.0, kind * 1.5));

	// ---- lighting ----
	float ndl = saturate(dot(Nw, SunShadowLight.xyz));
	float vis = (Params.w > 0.5) ? SunShadow(Pw, Nw) : 1.0;
	float3 light = AmbCol.rgb * SunBalanceAmb.rgb + SunCol.rgb * SunBalanceSun.rgb * (ndl * vis);
	// sparkle: sparse grains catching the sun
	// GeneralsX @bugfix dhaap 26/12/2026 Hash21 repeats every 50 / 100 cells on whole numbers (rows of equal squares every
	// ~17 world units): another hash, round grains of varied size and strength, faded out when a grain is under a pixel
	float2 sp = Pw.xy * 3.0;
	float3 sh = frac(floor(sp).xyx * float3(0.1031, 0.1030, 0.0973));
	sh += dot(sh, sh.yzx + 33.33);
	sh = frac((sh.xxy + sh.yzz) * sh.zyx);
	float2 so = frac(sp) - 0.3 - 0.4 * sh.yz;
	float grain = 1.0 - smoothstep(0.004, 0.03 + 0.05 * sh.y, dot(so, so));
	float cellsPerPx = s * Params.x * Recon.x * abs(ddx(uv.x)) * 3.0;
	float spark = step(0.996, sh.x) * grain * (0.35 + 0.65 * sh.z) * saturate(1.6 - 2.0 * cellsPerPx) * Snow.w * vis * ndl;
	// surface detail shows through the snow (leaf / tile / rock structure): local contrast of the opaque copy
	float2 px = float2(abs(ddx(uv.x)), abs(ddy(uv.y)));
	float l0 = dot(tex2Dlod(SceneTex, float4(uv, 0.0, 0.0)).rgb, float3(0.3, 0.59, 0.11));
	float lb = 0.25 * (dot(tex2Dlod(SceneTex, float4(uv + float2(2.5, 0.5) * px, 0.0, 0.0)).rgb, float3(0.3, 0.59, 0.11))
		+ dot(tex2Dlod(SceneTex, float4(uv - float2(2.5, 0.5) * px, 0.0, 0.0)).rgb, float3(0.3, 0.59, 0.11))
		+ dot(tex2Dlod(SceneTex, float4(uv + float2(0.5, -2.5) * px, 0.0, 0.0)).rgb, float3(0.3, 0.59, 0.11))
		+ dot(tex2Dlod(SceneTex, float4(uv - float2(0.5, -2.5) * px, 0.0, 0.0)).rgb, float3(0.3, 0.59, 0.11)));
	float detail = clamp(l0 / max(lb, 0.02), 0.5, 1.4);
	detail = lerp(1.0, detail, cls < 0.55 ? 0.35 : 1.0);
	// foliage holds snow only in clumps: green leaves keep showing (flat frond quads would turn into grey cards)
	float3 sc = tex2Dlod(SceneTex, float4(uv, 0.0, 0.0)).rgb;
	float green = saturate((sc.g - max(sc.r, sc.b)) * 8.0) * (cls < 0.55 ? 0.0 : 1.0);
	c *= 1.0 - 0.6 * green * (1.0 - smoothstep(0.55, 0.8, n));
	float3 snowc = Snow.rgb * light * detail + spark;
	snowc = (Params.y > 0.5) ? LinearToSRGB(max(snowc, 0.0)) : saturate(snowc);

	// GeneralsX @bugfix dhaap 26/12/2026 drawn after the shroud pass: no snow over unexplored ground, dimmed in the fog of war
	float seen = ShroudLevelAt(ShroudTex, P);
	float4 outc = float4(snowc * c * seen, lerp(1.0, 1.0 - c, saturate(seen * max(ShroudP.y, 1.0))));
	if (Params.z > 0.5)
		outc = float4(c, slope, drift, 0.0);
	return outc;
}
