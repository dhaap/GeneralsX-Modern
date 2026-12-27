// GeneralsX @feature dhaap 30/11/2026 ModernAtmosphere: aerial-perspective haze from the camera depth prepass
// (W3DPostProcess::applyAtmosphere, after the scene and ModernAO, before the colour grade/bloom; the UI is drawn later).
// - Extinction/inscatter: T = exp(-sigma * max(dist - start, 0) * heightFactor). "start" is about the ground distance at
//   the bottom edge of the view, so the near part of the RTS view stays clear and the far part separates from it.
// - Height falloff: heightFactor = clamp(exp(-h / H)) with h the world height above the terrain under the camera
//   pivot, so valleys/riverbeds get thicker haze and hill tops / tall structures thinner.
// - Colour: time-of-day sky colour (CPU, from the map's ambient/diffuse lights) plus a warm forward-scatter lobe toward
//   the sun (Henyey-Greenstein relative to isotropic, view ray vs. direction to the sun).
// - Map fog (D3D linear fog, normally off in game) already blended its share: the haze only covers the rest.
// - Nothing drawn in the depth prepass (sky, depth 1) is left untouched.
// Output for a (ONE, SRCALPHA) blend onto the scene colour: rgb = inscatter * haze, a = 1 - haze. Opaque depth only, so
// water/particles/translucent meshes get the haze of the opaque surface behind them.
//
// s0 = scene depth (full res, point)
// c0 = reconstruction (see SceneAOCommon.hlsli)
// c1 = (zfar, camera height above the haze reference, 1 / scale height, extinction per world unit)
// c2 = (world up in view space xyz, haze start distance)
// c3 = (direction to the sun in view space xyz, HG g)
// c4 = (haze colour rgb, max haze)
// c5 = (forward-scatter colour rgb, lobe weight)
// c6 = (map fog on 0/1, fog start, 1 / (fog end - fog start), start ramp 1 / length)
// c7 = (height factor min, height factor max, debug: 1 = haze amount, 0, 0)
// GeneralsX @feature dhaap 08/12/2026 ModernHeightFog (AtmosphereFogPS = this file with HEIGHT_FOG): a low exponential
// height-fog layer composited in the same pass (surface -> fog -> haze -> camera, one blend, never fogged twice).
// c8 = (camera height above the fog reference, 1 / fog scale height, density per world unit at the reference, max fog)
// c9 = (fog colour rgb, sun lobe weight of the fog)
// With ModernAtmosphere off the CPU passes a zero haze extinction (fog only).
// GeneralsX @bugfix dhaap 24/12/2026 the fog of war dims the air too: s1 = shroud texture, c10-c12 (ShroudView.hlsli)
#include "SceneAOCommon.hlsli"
#include "ShroudView.hlsli"

sampler2D DepthTex : register(s0);
sampler2D ShroudTex : register(s1);
float4 Recon   : register(c0);
float4 Params  : register(c1);
float4 UpStart : register(c2);
float4 SunView : register(c3);
float4 HazeCol : register(c4);
float4 SunCol  : register(c5);
float4 Fog     : register(c6);
float4 Params2 : register(c7);
#ifdef HEIGHT_FOG
float4 FogP    : register(c8);
float4 FogCol  : register(c9);
#endif

float4 main(float2 uv : TEXCOORD0) : COLOR
{
	float s = SceneDepthAt(DepthTex, uv);
	if (s >= 0.9999)
		return float4(0.0, 0.0, 0.0, 1.0);

	float3 P = SceneViewPos(Recon, Params.x, uv, s);
	float dist = length(P);
	float3 dir = P / max(dist, 1e-3);

	// fogged ground: the air light is multiplied like the ground was; unexplored ground: no air at all (the shroud's own mist stays)
	float shroud = ShroudLevelAt(ShroudTex, P);
	float known = saturate(shroud * ShroudP.y + (1.0 - ShroudP.x));

	// world height above the reference (terrain under the camera pivot)
	float h = Params.y + dot(UpStart.xyz, P);
	float hf = clamp(exp(-h * Params.z), Params2.x, Params2.y);

	// distance past the start, eased in over the first stretch so there is no visible onset line
	float d = max(dist - UpStart.w, 0.0);
	float ease = saturate(d * Fog.w);
	float od = Params.w * d * hf * ease;
	float haze = (1.0 - exp(-od)) * HazeCol.w;

	// map fog: do not fog twice
	float mapFogLeft = 1.0 - Fog.x * saturate((-P.z - Fog.y) * Fog.z);
	haze *= mapFogLeft;

	float c = dot(dir, SunView.xyz);
	float g = SunView.w;
	float hg = (1.0 - g * g) / pow(max(1.0 + g * g - 2.0 * g * c, 1e-3), 1.5);
	haze *= known;
	float3 inscatter = HazeCol.rgb + SunCol.rgb * (SunCol.w * hg);

#ifdef HEIGHT_FOG
	// optical depth of density a * exp(-hgt / H) along the ray camera -> P (closed form; the density is capped 0.75 H below
	// the reference so pits / riverbeds do not turn opaque)
	float k = FogP.y;
	float hc = max(FogP.x, -0.75 / k);
	float hp = max(FogP.x + dot(UpStart.xyz, P), -0.75 / k);
	float ec = exp(-hc * k);
	float ep = exp(-hp * k);
	float dzk = (hc - hp) * k;
	float odf = FogP.z * dist * ((abs(dzk) > 1e-3) ? (ep - ec) / dzk : ep);
	// distance: the near (bottom) part of the RTS view keeps 40%, full past the haze start + 600
	odf *= 0.4 + 0.6 * saturate((dist - 0.7 * UpStart.w) * (1.0 / 600.0));
	float fog = min(1.0 - exp(-odf), FogP.w) * mapFogLeft * known;
	float3 fogIn = FogCol.rgb + SunCol.rgb * (FogCol.w * hg);
	if (Params2.z > 0.5)
		return float4(haze, fog, 0.0, 0.0);
	// surface -> fog layer -> haze -> camera
	return float4((fogIn * (fog * (1.0 - haze)) + inscatter * haze) * shroud, (1.0 - fog) * (1.0 - haze));
#else
	if (Params2.z > 0.5)
		return float4(haze.xxx, 0.0);
	return float4(inscatter * (haze * shroud), 1.0 - haze);
#endif
}
