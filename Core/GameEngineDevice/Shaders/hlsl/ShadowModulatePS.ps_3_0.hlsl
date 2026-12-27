// GeneralsX @feature dhaap 29/11/2026 Sun shadow modulate pass pixel shader (see ShadowModulateVS).
//
// The surface below was lit by the fixed-function pipeline with the baked static terrain light
// (getStaticDiffuse / doTheLight = saturate(ambient + global lights)). This pass multiplies it by
//     SunBalancedLight(...) / original static light
// i.e. the same shadowed + rebalanced light TerrainSM3ShadowPS uses, so a building shadow continues across
// roads and bridges with the same darkness and tint. Output is factor / 2 for the 2x modulate blend
// (SRCBLEND = DESTCOLOR, DESTBLEND = SRCCOLOR), so the factor may brighten (lit, sun boosted) up to 2x.
// The normal is the flat triangle normal from screen derivatives, turned towards the camera.
//
// Samplers: s0 surface texture (its alpha weights the factor: road edges, blend tiles, truss holes), s7 shadow map.
// Registers:
//   c0      terrain ambient (global light 0 ambient)
//   c2-c9   sun shadow + balance (ShadowCommon.hlsli)
//   c16     x = alpha reference (texels below it are not modulated; 0 = blend weight only), y = hemi strength
//   c17-c19 light ray of global light 0..2, c20-c22 diffuse of global light 0..2 (as TerrainSM3PS)
//   c23     eye position (world)
//   c24-c26 road material (ModernTerrainMaterials, see RoadMaterial below), s9 its material set
#define SUN_SHADOWS 1
#include "ShadowCommon.hlsli"

sampler2D BaseTex  : register(s0);
float4 Ambient     : register(c0);
float4 Params      : register(c16);
float4 LightRay0   : register(c17);
float4 LightRay1   : register(c18);
float4 LightRay2   : register(c19);
float4 LightDiff0  : register(c20);
float4 LightDiff1  : register(c21);
float4 LightDiff2  : register(c22);
float4 EyePos      : register(c23);
// GeneralsX @feature dhaap 08/12/2026 ModernTerrainMaterials: material sets on road meshes (asphalt, concrete, cobble,
// gravel, dirt). The road was drawn with its own texture; this pass multiplies it towards the material albedo and relights
// it with the set's normal (same set format as TerrainMaterials.hlsli: R luma detail, GB normal xy, A height).
//   c24 x = on, y = 1 / tile size (world units), z = detail gain x strength, w = albedo replace 0..1
//   c25 rgb = median colour of the road texture (gamma), w = normal strength
//   c26 x = fade start distance, y = 1 / fade range, z = roughness of the set, w = specular strength
//   c27 x = relief depth of the road texture's own luminance (world units per unit luminance), yz = texel size of the
//           road texture, w = normal strength multiplier for roads (fine asphalt aggregate)
sampler2D RoadMat  : register(s9);
float4 RMatParams  : register(c24);
float4 RMatMean    : register(c25);
float4 RMatFade    : register(c26);
float4 RMatRelief  : register(c27);

float RMatHash(float2 p)
{
	return frac(sin(dot(p, float2(127.1, 311.7))) * 43758.5453);
}

float RMatNoise(float2 p)
{
	float2 i = floor(p);
	float2 f = frac(p);
	f = f * f * (3.0 - 2.0 * f);
	return lerp(lerp(RMatHash(i), RMatHash(i + float2(1.0, 0.0)), f.x),
		lerp(RMatHash(i + float2(0.0, 1.0)), RMatHash(i + float2(1.0, 1.0)), f.x), f.y);
}

// Two decorrelated taps (second rotated 63 deg, scaled 0.79), picked by height against a smooth noise (no visible tiling).
// Explicit gradients: called inside a per-pixel branch.
float4 RMatSample(float2 uv, float2 gx, float2 gy)
{
	const float2x2 R = float2x2(0.4536, -0.8912, 0.8912, 0.4536);
	float4 a = tex2Dgrad(RoadMat, uv, gx, gy);
	float4 b = tex2Dgrad(RoadMat, mul(R, uv) * 0.79 + float2(0.371, 0.713), mul(R, gx) * 0.79, mul(R, gy) * 0.79);
	float2 nb = mul(b.gb * 2.0 - 1.0, R);
	b.gb = nb * 0.5 + 0.5;
	float t = saturate((b.a - a.a) * 2.0 + (RMatNoise(uv * 0.45) - 0.5) * 3.0 + 0.5);
	t = t * t * (3.0 - 2.0 * t);
	return lerp(a, b, t);
}

struct PSIn
{
	float4 diffuse : COLOR0;
	float2 uv      : TEXCOORD0;
	float4 world   : TEXCOORD1;
};

float4 main(PSIn i) : COLOR
{
	float4 baseTex = tex2D(BaseTex, i.uv);
	float a = baseTex.a * i.diffuse.a;
	// GeneralsX @feature dhaap 08/12/2026 ModernTerrainMaterials: screen derivatives before any branch / clip
	float2 duvx = ddx(i.uv);
	float2 duvy = ddy(i.uv);
	float3 dPx = ddx(i.world.xyz);
	float3 dPy = ddy(i.world.xyz);
	float w = a * step(Params.x, a);
	// GeneralsX @bugfix dhaap 29/11/2026 fully transparent texels (road edge margins, blend tile corners) must not
	// set the stencil "already modulated" bit: an overlapping opaque triangle later in the same draw would then be
	// skipped and stay unshadowed.
	clip(w - (1.0 / 255.0));

	float3 P = i.world.xyz;
	float3 n = cross(dPx, dPy);
	float len2 = dot(n, n);
	n = (len2 > 1e-12) ? n * rsqrt(len2) : float3(0.0, 0.0, 1.0);
	n = (dot(n, EyePos.xyz - P) < 0.0) ? -n : n;

	float sunVis = SunShadow(P, n);
	float hemi = 1.0 - Params.y * (1.0 - saturate(n.z));
	float3 sun0 = LightDiff0.rgb * saturate(dot(LightRay0.xyz, n));
	float3 fill = LightDiff1.rgb * saturate(dot(LightRay1.xyz, n)) + LightDiff2.rgb * saturate(dot(LightRay2.xyz, n));
	float3 orig = saturate(Ambient.rgb + sun0 + fill);

	// GeneralsX @feature dhaap 08/12/2026 ModernTerrainMaterials: road material (albedo factor + normal for the light)
	float3 fa = float3(1.0, 1.0, 1.0);
	if (RMatParams.x > 0.5)
	{
		float fade = saturate(1.0 - (length(EyePos.xyz - P) - RMatFade.x) * RMatFade.y);
		fade *= fade;
		if (fade > 0.0)
		{
			float4 m = RMatSample(P.xy * RMatParams.y, dPx.xy * RMatParams.y, dPy.xy * RMatParams.y);
			float d = (m.r * 2.0 - 1.0) * RMatParams.z;
			const float3 lumaW = float3(0.299, 0.587, 0.114);
			float3 c = max(baseTex.rgb, 0.02);
			// large-scale wear (patches, stains, 15-45 world units) as on paved terrain
			float wear = 1.0 + ((RMatNoise(P.xy * 0.067) - 0.5) * 1.2 + (RMatNoise(P.xy * 0.023 + 5.3) - 0.5) * 0.8) * 0.09;
			float3 target = c * max(1.0 + d * fade, 0.0) * lerp(1.0, wear, sqrt(fade));
			if (RMatParams.w > 0.0)
			{
				float dev = dot(c, lumaW) / max(dot(RMatMean.rgb, lumaW), 1e-3);
				float keep = smoothstep(0.2, 0.38, abs(dev - 1.0));
				target = lerp(target, RMatMean.rgb * max(1.0 + d, 0.0), RMatParams.w * (1.0 - keep) * sqrt(fade));
			}
			fa = clamp(target / c, 0.0, 2.0);
			// The road texture's own painted structure (cracks, patches, kerbs) as a height field: central luminance
			// differences along the screen x / y directions, spanning at least two texels of a one-mip-blurred read (no
			// texel facets when the texture is magnified), turned into a world-space gradient through the screen
			// Jacobian of P.xy.
			float2 dpx = dPx.xy;
			float2 dpy = dPy.xy;
			float2 tx = RMatRelief.yz * 2.0;
			float sx = max(1.0, length(tx) / max(length(duvx), 1e-7));
			float sy = max(1.0, length(tx) / max(length(duvy), 1e-7));
			float2 ox = duvx * sx;
			float2 oy = duvy * sy;
			float2 bx = ox * 0.5;
			float2 by = oy * 0.5;
			float gx = (dot(tex2Dgrad(BaseTex, i.uv + ox, bx, by).rgb - tex2Dgrad(BaseTex, i.uv - ox, bx, by).rgb, lumaW)) / (2.0 * sx);
			float gy = (dot(tex2Dgrad(BaseTex, i.uv + oy, bx, by).rgb - tex2Dgrad(BaseTex, i.uv - oy, bx, by).rgb, lumaW)) / (2.0 * sy);
			float det = dpx.x * dpy.y - dpx.y * dpy.x;
			float2 g = (abs(det) > 1e-6) ? float2(dpy.y * gx - dpx.y * gy, -dpy.x * gx + dpx.x * gy) / det : float2(0.0, 0.0);
			float2 relief = -clamp(g * RMatRelief.x, -0.5, 0.5) * fade;
			float3 np = normalize(n + float3((m.gb * 2.0 - 1.0) * (RMatMean.w * RMatRelief.w * fade) + relief, 0.0) * saturate(n.z * 4.0 - 2.0));
			sun0 = LightDiff0.rgb * saturate(dot(LightRay0.xyz, np));
			fill = LightDiff1.rgb * saturate(dot(LightRay1.xyz, np)) + LightDiff2.rgb * saturate(dot(LightRay2.xyz, np));
			// sun specular of the set's roughness (as TerrainMaterialSpecular), as a factor on the lit road colour
			float3 V = normalize(EyePos.xyz - P);
			float3 L = normalize(LightRay0.xyz);
			float3 H = normalize(V + L);
			float ar = max(RMatFade.z * RMatFade.z, 0.03);
			float dd = saturate(dot(np, H));
			dd = dd * dd * (ar * ar - 1.0) + 1.0;
			float D = ar * ar / (3.14159 * dd * dd);
			float F = 0.04 + 0.96 * pow(1.0 - saturate(dot(V, H)), 5.0);
			float spec = min(D * F * 0.25, 2.0) * saturate(dot(np, L)) * RMatFade.w * fade * sunVis;
			fa += spec * LightDiff0.rgb / max(c * orig, 0.05);
		}
	}
	float3 bal = SunBalancedLight(Ambient.rgb * hemi, sun0, fill, sunVis);

	float3 f = clamp((bal + 0.02) / (orig + 0.02), 0.0, 2.0);
	// GeneralsX @bugfix dhaap 29/11/2026 the destination is surface * w + (SM3 terrain, already multiplied by f) * (1 - w).
	// lerp(1, f, w) darkened that terrain share a second time and left the surface share too bright, so blend tiles
	// (w ~ 0.5 over the whole tile) and soft road edges showed up as lighter patches inside shadows. Dividing by the
	// destination's existing factor lerp(f, 1, w) gives exactly f * (surface * w + terrain * (1 - w)) when both have
	// similar brightness; w = 1 is still f, w -> 0 still 1.
	f = f / max(lerp(f, float3(1.0, 1.0, 1.0), w), 1e-3);
	f = lerp(float3(1.0, 1.0, 1.0), f, i.world.w);
	f *= lerp(float3(1.0, 1.0, 1.0), fa, w);	// GeneralsX @feature dhaap 08/12/2026 ModernTerrainMaterials (road share only)
	f = SunShadowDebug(f, lerp(1.0, sunVis, w));
	return float4(f * 0.5, 1.0);
}
