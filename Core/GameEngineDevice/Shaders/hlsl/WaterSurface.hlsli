// GeneralsX @feature dhaap 30/11/2026 ModernWaterSurface: live water surface for WaterSM3PS (c44 x = 0 = off, the code
// in WaterSM3PS is then unchanged).
//
//   ripples   two groups of short procedural waves travelling in different directions, phase-warped and patch-masked
//             by the noise texture, on top of the existing large layers and swells, faded with view distance
//   sky       Schlick Fresnel toward a horizon/zenith sky gradient (sky plane colour and clouds, horizon pulled to the
//             fog colour), so the ripples read as small changes in the reflected sky
//   sun       a sharp clamped sun glint (high exponent) plus a weak broad sheen
//   SSR       reflection lookup distorted by the ripples; confidence fades on strongly rippled pixels (no shimmer)
//   foam      a thin animated contact foam line from the water thickness (0 .. c47.w world units) times a noise mask
//
// Registers (W3DWater.cpp setModernWaterSurface):
//   c44  x = on (0|1), y = ripple slope strength, z/w = ripple group A/B cycles per world unit
//   c45  phases (cycles, 0..1) of the four ripple waves
//   c46  x = Fresnel F0, y = Fresnel strength, z = ripple sheen (reflection brightness per unit of reflected ray height
//        change), w = SSR uv distortion per unit of ripple slope
//   c47  x = sun glint exponent, y = glint strength (clamped), z = contact foam strength, w = contact foam width (thickness)
// Uses s1 NoiseTex and NoiseScroll (c22) from WaterSM3PS.

float4 SurfOn     : register(c44);
float4 SurfScroll : register(c45);
float4 SurfSky    : register(c46);
float4 SurfSun    : register(c47);

// Slope of the small ripples: two groups of short directional waves (layer A ~ c44.z, layer B ~ c44.w cycles per world
// unit) whose phases drift with c45 and are warped by the noise texture, times a slow patchy envelope (calm and rough
// patches), so the pattern neither tiles nor reads as straight lines.
float2 WaterSurfWave(float2 xy, float2 dir, float k, float phase, float warp)
{
	float a = k * dot(xy, dir) + phase + warp;
	return dir * cos(a);
}

float2 WaterSurfRipples(float2 xy)
{
	// warp and envelope drift with the large noise layers (NoiseScroll c22: seamless uv wraps)
	float2 w = float2(tex2D(NoiseTex, xy * (1.0 / 610.0) + NoiseScroll.xy * 0.5).r,
		tex2D(NoiseTex, xy * (1.0 / 470.0) - NoiseScroll.zw * 0.5).r) * 6.2831853;
	float env = tex2D(NoiseTex, xy * (1.0 / 1500.0) + NoiseScroll.yx * 0.2).r;
	env = 0.35 + 0.65 * smoothstep(0.25, 0.75, env);
	float kA = SurfOn.z * 6.2831853;
	float kB = SurfOn.w * 6.2831853;
	float4 p = SurfScroll * 6.2831853;
	float2 s = WaterSurfWave(xy, float2(0.94, 0.34), kA, p.x, w.x);
	s += WaterSurfWave(xy, float2(0.17, 0.98), kA * 1.37, p.y, w.y) * 0.8;
	s += WaterSurfWave(xy, float2(-0.71, 0.70), kB, p.z, w.x + w.y) * 0.7;
	s += WaterSurfWave(xy, float2(0.57, -0.82), kB * 1.29, p.w, w.y * 2.0) * 0.55;
	return s * (SurfOn.y * env);
}

// Reflected sky: bright horizon (towards the fog colour) to a deeper zenith (sky plane colour x clouds) by the reflected
// ray height; the steep part of the gradient sits where an RTS camera's reflected rays land, so ripples show in it.
float3 WaterSurfSky(float3 sky, float3 fog, float rz)
{
	float3 horizon = lerp(sky, fog, 0.6) * 1.4;
	float3 zenith = sky * 0.7;
	return lerp(horizon, zenith, smoothstep(0.12, 0.6, rz));
}

float WaterSurfFresnel(float ndv)
{
	float m = 1.0 - ndv;
	float m2 = m * m;
	return saturate((SurfSky.x + (1.0 - SurfSky.x) * m2 * m2 * m) * SurfSky.y);
}

// Thin contact foam right at the waterline (thickness 0 .. c47.w), animated noise mask.
float WaterSurfContactFoam(float t, float2 xy, float phase)
{
	float w = SurfSun.w;
	float band = smoothstep(0.0, w * 0.15, t) * (1.0 - smoothstep(w * 0.35, w, t));
	float n1 = tex2D(NoiseTex, xy * (1.0 / 37.0) + float2(phase, -phase * 0.7)).r;
	float n2 = tex2D(NoiseTex, xy * (1.0 / 15.0) - float2(phase * 0.6, phase * 1.3)).r;
	float mask = 0.45 + 0.55 * smoothstep(0.3, 0.7, n1 * 0.6 + n2 * 0.4);
	return band * mask * SurfSun.z;
}
