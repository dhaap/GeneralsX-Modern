// GeneralsX @feature dhaap 08/12/2026 ModernShroud: modern fog of war in the shroud pass.
//
// Replaces the fixed-function shroud stage (ST_SHROUD_TEXTURE, stage 0: a multiplicative pass over terrain, objects,
// bridges and fixed-function water) when ModernShroud is on. The vertex side stays fixed function: TEXCOORD0 is the
// shroud uv the D3DTSS_TCI_CAMERASPACEPOSITION texgen + texture matrix produce (world xy relative to the shroud origin,
// / (cell size * texture size)), so uv * texture size is a world-fixed coordinate in shroud cells.
//
// Output for the blend ONE / INVSRCALPHA (colour writes RGB only, W3DShaderManager):
//   result = scene * mult + smoke
// mult is the old multiplier (shrouded 0, fogged ~0.5, clear 1) with the two transitions eroded by drifting
// world-space noise; smoke is a dark, low-contrast cloud only where the cell is unexplored (scene weight 0 there, so
// nothing below the shroud shows through; fogged and clear areas get no smoke).
//
// Constants:
//   c16  xy = shroud texture size (texels), z = time (s, WW3D sync time: stops when the game is paused), w = erosion amount 0..1
//   c17  rgb = smoke colour (sRGB encoded, as the scene target), a = smoke contrast
//   c18  x = shrouded level, y = fogged level, z = clear level (texel max channel), w = edge softness (in level ramp units)
//   c19  GeneralsX @feature dhaap 12/12/2026 cloud shadows suppressed under the fog of war: xy = world units per shroud uv,
//        zw = world xy of uv 0
//   c20  x = share of the sun in the ground light (0 = off), y = ground height for the cloud lookup
//   c60-c62 / s8 cloud shadow (CloudShadow.hlsli)
// Fogged and unexplored ground does not show the moving cloud shade nor the ModernCloudGaps brightening: the cloud factor the
// scene was lit with, (1 - share) + share x CloudShade, is divided out where the cell is not clear, so the fog of war is a
// steady dim layer and cannot be mistaken for (or blink with) a passing cloud.

sampler2D ShroudTex : register(s0);

float4 P0        : register(c16);
float4 SmokeCol  : register(c17);
float4 Levels    : register(c18);
float4 ShroudMap : register(c19);
float4 CloudFog  : register(c20);
#include "CloudShadow.hlsli"

float Hash(float2 p)
{
	p = frac(p * float2(0.1031, 0.1030));
	p += dot(p, p.yx + 33.33);
	return frac((p.x + p.y) * p.x);
}

float ValueNoise(float2 p)
{
	float2 i = floor(p);
	float2 f = frac(p);
	float2 u = f * f * (3.0 - 2.0 * f);
	float a = Hash(i);
	float b = Hash(i + float2(1.0, 0.0));
	float c = Hash(i + float2(0.0, 1.0));
	float d = Hash(i + float2(1.0, 1.0));
	return lerp(lerp(a, b, u.x), lerp(c, d, u.x), u.y);
}

float Level(float2 uv)
{
	float3 c = tex2D(ShroudTex, uv).rgb;
	return max(c.r, max(c.g, c.b));
}

// Erode one transition (t: 0 = darker plateau, 1 = brighter plateau). Plateaus stay exact (threshold +- width stays
// inside 0..1), only the band between them is moved by the noise.
float Erode(float t, float thr, float w)
{
	return smoothstep(thr - w, thr + w, t);
}

float4 main(float4 uv : TEXCOORD0) : COLOR0
{
	float2 texel = 1.0 / P0.xy;
	float2 cell = uv.xy * P0.xy;	// world-fixed, 1 unit = 1 shroud cell
	float time = P0.z;

	// Softer level: 4 bilinear taps on a rotated grid (~1.6 cell wide tent instead of the 1-cell bilinear ramp)
	float L = 0.25 * (Level(uv.xy + texel * float2( 0.40,  0.15)) + Level(uv.xy + texel * float2(-0.15,  0.40)) +
	                  Level(uv.xy + texel * float2(-0.40, -0.15)) + Level(uv.xy + texel * float2( 0.15, -0.40)));

	float t1 = saturate((L - Levels.x) / max(Levels.y - Levels.x, 1e-3));	// shrouded -> fogged
	float t2 = saturate((L - Levels.y) / max(Levels.z - Levels.y, 1e-3));	// fogged -> clear

	// Edge erosion: two octaves drifting slowly in different directions (world space, paused-aware time)
	float n = ValueNoise(cell * 0.70 + float2(time * 0.045, time * 0.030)) * 0.70 +
	          ValueNoise(cell * 2.10 - float2(time * 0.070, -time * 0.055)) * 0.30;
	float amount = P0.w;
	float w = Levels.w;
	float thr = 0.5 + (n - 0.5) * 0.7 * amount;	// 0.5 +- 0.35 * amount, keep (thr +- w) inside 0..1
	thr = clamp(thr, w + 0.02, 0.98 - w);
	float e1 = Erode(t1, thr, w);
	// The fogged -> clear edge uses a shifted noise phase so the two edges do not wobble in lockstep
	float thr2 = clamp(0.5 + (frac(n + 0.37) - 0.5) * 0.4 * amount, w + 0.02, 0.98 - w);
	float e2 = Erode(t2, thr2, w);

	float mult = lerp(lerp(Levels.x, Levels.y, e1), Levels.z, e2);

	// Smoky unexplored area: large slow cloud + finer wisps, low contrast around SmokeCol
	float cloud = ValueNoise(cell * 0.32 + float2(time * 0.018, time * 0.011)) * 0.6 +
	              ValueNoise(cell * 0.95 - float2(time * 0.026, time * 0.034)) * 0.4;
	float3 smoke = SmokeCol.rgb * (1.0 + (cloud - 0.5) * 2.0 * SmokeCol.a);
	// Mist along the unexplored edge: a little more smoke in the transition band, so the border reads as cloud, not a cut
	float unexplored = (1.0 - e1) * (1.0 + 1.2 * e1);

	if (CloudFog.x > 0.0)
	{
		float3 P = float3(uv.xy * ShroudMap.xy + ShroudMap.zw, CloudFog.y);
		float lit = (1.0 - CloudFog.x) + CloudFog.x * CloudShade(P);
		mult *= lerp(1.0 / max(lit, 0.2), 1.0, e2);
	}

	return float4(smoke * unexplored, 1.0 - mult);
}
