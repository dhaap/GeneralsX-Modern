// GeneralsX @feature dhaap 26/12/2026 ModernWeather: falling snow (W3DPostProcess::applyWeatherRain, instead of WeatherRainPS,
// whose vertical lines repeat a dot every 1.8 world units and read as an even pattern in front of smoke).
// Post pass after the fog / sun shafts, blended onto the scene (ONE, SRCALPHA): out = scene x a + rgb.
// World-space flakes, so they stay put when the camera scrolls: a few view-depth layers, each with its own rotated 3D grid
// that falls and drifts at its own speed; at most one flake per cell. The pixel's point on the layer picks the cell, and the
// flake is measured as a point (screen distance to its centre). A flake fades with its depth distance from the layer, so it is
// gone before its picture could leave the cell slice: no cut discs. Size, softness, brightness and opacity vary per flake;
// near layers are big, soft and faint (out of focus), far ones small. Gusts thin out and gather the flakes.
//
// s0 = camera depth (point)
// c0 = reconstruction, c1 = (zfar, time (s), snowfall 0..1, debug), c2-c4 = camera -> world rows (xyz rotation, w translation)
// c5 = (flake colour in the scene light rgb, opacity), c6 = (wind x, y (world / s), fall speed (world / s), sway (cells))
// c7 = (nearest layer depth (world), layer ratio, cell size (pixels), flake radius (pixels at the middle layers))
// c8 = (curtain colour rgb, curtain strength), c9 = (pixel angle (rad per pixel), curtain distance (world), step and fraction on the depth ladder)
// The layer depths are fixed steps of one ladder: when the camera rises the nearest layer fades out and a farther one in, so
// the grids never scale (that would make the flakes race during a zoom).
#include "SceneAOCommon.hlsli"
#include "ShroudView.hlsli"

sampler2D DepthTex : register(s0);
sampler2D ShroudTex : register(s1);
float4 Recon : register(c0);
float4 Params : register(c1);
float4 CamX : register(c2);
float4 CamY : register(c3);
float4 CamZ : register(c4);
float4 Flake : register(c5);
float4 Fall : register(c6);
float4 Layers : register(c7);
float4 Curtain : register(c8);
float4 Misc : register(c9);

#define SNOW_LAYERS 5

float4 Hash43(float3 p)
{
	float4 q = frac(p.xyzx * float4(0.1031, 0.1030, 0.0973, 0.1099));
	q += dot(q, q.wzxy + 33.33);
	return frac((q.xxyz + q.yzzw) * q.zywx);
}

float4 main(float2 uv : TEXCOORD0) : COLOR
{
	float s = SceneDepthAt(DepthTex, uv);
	float sceneD = (s < 0.9999) ? s * Params.x : 1e6;
	float3 Pv = float3(uv.x * Recon.x + Recon.y, uv.y * Recon.z + Recon.w, -1.0);
	float3 dirW = float3(dot(CamX.xyz, Pv), dot(CamY.xyz, Pv), dot(CamZ.xyz, Pv));
	float3 cam = float3(CamX.w, CamY.w, CamZ.w);
	float3 fwd = -float3(CamX.z, CamY.z, CamZ.z);
	float time = Params.y;

	// gusts: broad drifting bands with more and fewer flakes
	float3 m = cam + dirW * (Layers.x * 5.0) - float3(Fall.xy, -Fall.z) * time;
	float gust = sin(m.x * 0.021 + m.z * 0.013) * sin(m.y * 0.017 - m.z * 0.019);
	float density = (0.7 + 0.25 * gust) * (0.4 + 0.85 * Params.z);

	float3 sum = 0.0;
	float trans = 1.0;
	float tl = Layers.x;
	[unroll]
	for (int i = 0; i < SNOW_LAYERS; ++i)
	{
		float fi = saturate((i - Misc.w) / (SNOW_LAYERS - 2.0));	// 0 = nearest, 1 = farthest
		float id = i + Misc.z;		// step on the ladder: identity of the layer
		float edge = (i == 0) ? 1.0 - Misc.w : ((i == SNOW_LAYERS - 1) ? Misc.w : 1.0);
		// cells are fixed in the world: their size depends on the ladder step only
		float cellPx = Layers.z;
		float G = tl * Misc.x * cellPx;
		float3 Q = cam + dirW * tl;
		// air mass of the layer: wind and fall at its own speed
		float3 q = Q - float3(Fall.xy, -Fall.z) * (time * (0.8 + 0.4 * frac(id * 0.618)));
		// the layer's grid is turned away from the world axes and from the other layers (angle, then a tilt)
		float a = 0.6 + id * 1.1;
		float2 sc = float2(sin(a), cos(a));
		float3 g = float3(q.x * sc.y - q.y * sc.x, q.x * sc.x + q.y * sc.y, q.z);
		g = float3(g.x * 0.85 - g.z * 0.527, g.y, g.z * 0.85 + g.x * 0.527) / G;
		float3 cell = floor(g);
		float4 h = Hash43(cell + id * 37.0);
		[branch] if (h.w < density)
		{
			float4 h2 = Hash43(cell + id * 37.0 + 91.7);
			// centre: free in the middle of the cell, with a slow personal sway
			float3 c = 0.28 + 0.44 * h.xyz;
			c.xy += Fall.w * sin(time * (0.7 + 0.9 * h2.xy) + 6.28 * h2.zw);
			float3 d = c - (g - cell);	// flake - pixel point, in cells
			// view direction and view ray (depth 1) in the grid frame
			float3 f = float3(fwd.x * sc.y - fwd.y * sc.x, fwd.x * sc.x + fwd.y * sc.y, fwd.z);
			f = float3(f.x * 0.85 - f.z * 0.527, f.y, f.z * 0.85 + f.x * 0.527);
			float3 r3 = float3(dirW.x * sc.y - dirW.y * sc.x, dirW.x * sc.x + dirW.y * sc.y, dirW.z);
			r3 = float3(r3.x * 0.85 - r3.z * 0.527, r3.y, r3.z * 0.85 + r3.x * 0.527);
			float along = dot(d, f);
			float dist = length(d - r3 * along) * cellPx;	// pixels
			float slice = 1.0 - smoothstep(0.12, 0.24, abs(along));

			// few big flakes, many small ones; near layers are bigger and out of focus
			float rad = min(Layers.w * (0.6 + 1.0 * h2.x * h2.x) * (2.3 - 1.4 * smoothstep(0.0, 0.5, fi)), 0.2 * cellPx);
			float core = (0.15 + 0.5 * fi) * (0.4 + 0.6 * h2.y);	// 0 = a blurred disc, higher = a firmer flake
			float shape = 1.0 - smoothstep(rad * core, rad * 1.3, dist);
			float alpha = shape * slice * edge * step(tl + along * G, sceneD);
			alpha *= Flake.w * (0.4 + 0.6 * h2.z) * (0.4 + 0.6 * smoothstep(0.0, 0.5, fi) - 0.3 * smoothstep(0.5, 1.0, fi));
			// tumbling flakes catch the light differently
			sum = lerp(sum, Flake.rgb * (0.92 + 0.2 * h2.w), alpha);
			trans *= 1.0 - alpha;
		}
		tl *= Layers.y;
	}

	float fog = Curtain.w * Params.z * (1.0 - exp(-min(sceneD, 4.0 * Misc.y) / Misc.y));
	float4 outc;
	outc.rgb = sum + Curtain.rgb * fog * trans;
	outc.a = trans * (1.0 - fog);
	// GeneralsX @bugfix dhaap 26/12/2026 none over unexplored ground, dimmed in the fog of war
	if (s < 0.9999)
		outc.rgb *= ShroudLevelAt(ShroudTex, Pv * sceneD);
	if (Params.w > 0.5)
		outc = float4(1.0 - trans, fog, 0.0, 0.0);
	return outc;
}
