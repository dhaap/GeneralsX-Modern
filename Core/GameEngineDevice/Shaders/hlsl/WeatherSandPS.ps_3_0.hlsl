// GeneralsX @feature dhaap 10/12/2026 ModernWeather: sandstorm dust (W3DWeather).
// Post pass after the fog / sun shafts, before the grit streaks (WeatherRainPS with sand constants), blended onto the
// scene (ONE, SRCALPHA): out = scene x (1 - f) + dust x f.
// Dust density falls off with the height above the ground reference (exp(-h / H)); the optical depth along the view
// ray from the camera to the pixel is integrated analytically. It is modulated by layered noise stretched along the
// wind and blown with it (two samples: on the ground and where the ray crosses the dust layer), so dense banks roll
// across the map. The result is capped (maxFog) so units stay readable.
//
// s0 = camera depth (point)
// c0 = reconstruction, c1 = (zfar, time (s), sand intensity 0..1, debug)
// c2-c4 = camera -> world rows (xyz rotation, w translation)
// c5 = (lit dust colour rgb, max fog), c6 = (wind dir x, wind dir y, wind speed (world / s), noise scale (world))
// c7 = (ground reference z, layer height H, density (1 / world), distance cap for sky pixels)
// c8 = (shaded dust colour rgb, 0)
#include "SceneAOCommon.hlsli"
#include "ShroudView.hlsli"

sampler2D DepthTex : register(s0);
sampler2D ShroudTex : register(s1);
float4 Recon : register(c0);
float4 Params : register(c1);
float4 CamX : register(c2);
float4 CamY : register(c3);
float4 CamZ : register(c4);
float4 Lit : register(c5);
float4 Wind : register(c6);
float4 Layer : register(c7);
float4 Shade : register(c8);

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

// dust banks: stretched 2.5x along the wind, blown downwind (finer octaves faster)
float Dust(float2 xy, float t)
{
	float2 wd = Wind.xy;
	float2 q = float2(dot(xy, wd) / 2.5, dot(xy, float2(-wd.y, wd.x))) / Wind.w;
	float s = t * Wind.z / Wind.w;
	float n = 0.55 * ValueNoise(q - float2(s / 2.5, 0.0));
	n += 0.30 * ValueNoise(q * 2.3 - float2(s * 1.6 / 2.5, 0.0) + 7.1);
	n += 0.15 * ValueNoise(q * 5.1 - float2(s * 2.4 / 2.5, 0.0) + 3.3);
	return n;
}

float4 main(float2 uv : TEXCOORD0) : COLOR
{
	float s = SceneDepthAt(DepthTex, uv);
	float3 Pv = float3(uv.x * Recon.x + Recon.y, uv.y * Recon.z + Recon.w, -1.0);
	float3 dirW = float3(dot(CamX.xyz, Pv), dot(CamY.xyz, Pv), dot(CamZ.xyz, Pv));
	float3 cam = float3(CamX.w, CamY.w, CamZ.w);
	float rayLen = length(dirW);
	float L = (s < 0.9999) ? s * Params.x * rayLen : Layer.w;
	L = min(L, Layer.w);
	float3 dirN = dirW / rayLen;
	float3 Pw = cam + dirN * L;

	float H = Layer.y;
	float hc = max(cam.z - Layer.x, -2.0 * H);
	float hp = max(Pw.z - Layer.x, -2.0 * H);
	float ec = exp(-hc / H);
	float ep = exp(-hp / H);
	float od = (abs(hc - hp) > 1.0) ? L * H * (ep - ec) / (hc - hp) : L * ep;
	od *= Layer.z * Params.z;

	// noise where the ray crosses the dust layer (height H) and at the end point
	float tl = (dirN.z < -1e-3) ? clamp((cam.z - (Layer.x + H)) / -dirN.z, 0.0, L) : L;
	float2 xyLayer = cam.xy + dirN.xy * tl;
	// domain warp: the banks curl a little instead of moving as straight stripes
	float2 warp = float2(ValueNoise(xyLayer / (Wind.w * 1.7) + 11.0), ValueNoise(xyLayer / (Wind.w * 1.7) + 23.0)) - 0.5;
	float n = 0.7 * Dust(xyLayer + warp * Wind.w * 0.8, Params.y) + 0.3 * Dust(Pw.xy, Params.y);
	float m = smoothstep(0.3, 0.72, n);
	float f = min(1.0 - exp(-od * (0.12 + 1.9 * m)), Lit.w * (0.6 + 0.4 * Params.z));

	float3 col = lerp(Shade.rgb, Lit.rgb, saturate(0.2 + 0.9 * m));
	float4 outc = float4(col * f, 1.0 - f);
	// GeneralsX @bugfix dhaap 26/12/2026 none over unexplored ground, dimmed in the fog of war
	if (s < 0.9999)
		outc.rgb *= ShroudLevelAt(ShroudTex, SceneViewPos(Recon, Params.x, uv, s));
	if (Params.w > 0.5)
		outc = float4(f, m, 0.0, 0.0);
	return outc;
}
