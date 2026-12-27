// GeneralsX @feature dhaap 10/12/2026 ModernWeather: falling rain and the rain curtain (W3DWeather).
// Post pass after the fog / sun shafts (whole scene incl. particles drawn), blended onto the scene (ONE, SRCALPHA):
// out = scene x a + rgb. Procedural world-space rain, so it stays put when the camera scrolls (parallax by depth):
// a few depth layers along the view ray; per layer a world xy grid of vertical rain lines (one per cell, random
// offset); the view ray's closest approach to the cell's line gives the height where the ray passes it, and drops
// falling along the line (spacing, length, speed) decide whether a streak is there. Streaks behind the scene depth are
// hidden. Seen from the RTS camera the vertical streaks fan out from the nadir like real rain filmed from above.
// The rain curtain greys the distance a little (more with heavier rain).
//
// s0 = camera depth (point)
// c0 = reconstruction, c1 = (zfar, time (s), rain intensity 0..1, debug)
// c2-c4 = camera -> world rows (xyz rotation, w translation)
// c5 = (streak colour rgb, streak alpha), c6 = (wind x, wind y, fall speed (world / s), streak length (world))
// c7 = (nearest layer depth (world), layer ratio, cell size in pixels, line width in pixels)
// c8 = (curtain colour rgb, curtain strength), c9 = (pixel angle (rad per pixel), curtain distance (world), lightning flash 0..1, 0)
// GeneralsX @feature dhaap 11/12/2026 E6 lightning: a flash lights the streaks and the curtain and brightens the sky.
#include "SceneAOCommon.hlsli"
#include "ShroudView.hlsli"

sampler2D DepthTex : register(s0);
sampler2D ShroudTex : register(s1);
float4 Recon : register(c0);
float4 Params : register(c1);
float4 CamX : register(c2);
float4 CamY : register(c3);
float4 CamZ : register(c4);
float4 Streak : register(c5);
float4 Fall : register(c6);
float4 Layers : register(c7);
float4 Curtain : register(c8);
float4 Misc : register(c9);

#define RAIN_LAYERS 4

float Hash21(float2 p)
{
	p = frac(p * float2(123.34, 456.21));
	p += dot(p, p + 45.32);
	return frac(p.x * p.y);
}

float4 main(float2 uv : TEXCOORD0) : COLOR
{
	float s = SceneDepthAt(DepthTex, uv);
	float sceneD = (s < 0.9999) ? s * Params.x : 1e6;
	// view ray at view depth 1 -> world (t below is the view depth)
	float3 Pv = float3(uv.x * Recon.x + Recon.y, uv.y * Recon.z + Recon.w, -1.0);
	float3 dirW = float3(dot(CamX.xyz, Pv), dot(CamY.xyz, Pv), dot(CamZ.xyz, Pv));
	float3 cam = float3(CamX.w, CamY.w, CamZ.w);
	float rayLen = length(Pv);
	float xy2 = max(dot(dirW.xy, dirW.xy), 1e-6);

	float alpha = 0.0;
	float tl = Layers.x;
	[unroll]
	for (int i = 0; i < RAIN_LAYERS; ++i)
	{
		// cell size constant per layer (not per pixel: a per-pixel grid scale turns into moire rings)
		float G = tl * Misc.x * Layers.z;
		float3 Q = cam + dirW * tl;
		// wind: the lines lean with the wind; shift the lookup by the height so a line is straight but slanted
		float2 lean = Fall.xy / max(Fall.z, 1.0);
		float2 qxy = Q.xy - lean * Q.z;
		float2 cell = floor(qxy / G) + i * 31.0;
		float2 A = (floor(qxy / G) + 0.2 + 0.6 * float2(Hash21(cell), Hash21(cell + 4.3))) * G;
		// closest approach of the ray (leaned frame) to the vertical line through A
		float3 camL = float3(cam.xy - lean * cam.z, cam.z);
		float2 dirL = dirW.xy - lean * dirW.z;
		float dl2 = max(dot(dirL, dirL), 1e-6);
		float t = dot(A - camL.xy, dirL) / dl2;
		float2 c = camL.xy + dirL * t - A;
		float dist = length(c);
		float z = cam.z + dirW.z * t;
		// drops along the line
		float S = Fall.w * 4.0;
		float ph = frac((z + Fall.z * Params.y) / S + Hash21(cell + 8.8));
		float seg = Fall.w / S;
		float along = smoothstep(0.0, seg * 0.25, ph) * (1.0 - smoothstep(seg * 0.6, seg, ph));
		float lineW = Layers.w * t * rayLen * Misc.x;
		float across = 1.0 - smoothstep(lineW * 0.35, lineW, dist);
		float present = step(Hash21(cell + 2.1), 0.35 + 0.65 * Params.z);
		float inBand = step(tl * 0.55, t) * step(t, tl * 1.8) * step(t, sceneD);
		// nearer layers are fainter per pixel (wider, motion blurred), farther ones thinner
		alpha = max(alpha, along * across * present * inBand * (0.55 + 0.45 * i / (RAIN_LAYERS - 1.0)));
		tl *= Layers.y;
	}
	alpha *= Streak.w * Params.z;

	float fog = Curtain.w * Params.z * (1.0 - exp(-min(sceneD, 4.0 * Misc.y) / Misc.y));
	float flash = Misc.z;
	float3 flashCol = float3(0.86, 0.92, 1.0);
	float3 streakCol = Streak.rgb * (1.0 + 2.5 * flash);
	float3 curtainCol = lerp(Curtain.rgb, flashCol, 0.4 * flash) * (1.0 + 0.4 * flash);
	float4 outc;
	outc.rgb = streakCol * alpha + curtainCol * fog * (1.0 - alpha);
	// sky (and the far distance) lit up by the cloud deck
	outc.rgb += flashCol * flash * (s >= 0.9999 ? 0.45 : 0.0) * (1.0 - alpha);
	outc.a = (1.0 - alpha) * (1.0 - fog);
	// GeneralsX @bugfix dhaap 26/12/2026 no rain or curtain over unexplored ground, dimmed in the fog of war
	if (s < 0.9999)
		outc.rgb *= ShroudLevelAt(ShroudTex, Pv * sceneD);
	if (Params.w > 0.5)
		outc = float4(alpha, fog, 0.0, 0.0);
	return outc;
}
