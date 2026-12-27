// GeneralsX @feature dhaap 12/12/2026 ModernCraters per-pixel relief lighting (vertex shader: ShadowModulateVS).
//
// The crater decal is a terrain-conforming grid multiplied 2x onto the terrain already drawn (src = factor / 2,
// SRCBLEND = DESTCOLOR, DESTBLEND = SRCCOLOR). The factor is (light of the crater surface) / (light of the flat
// terrain there), both computed like TerrainSM3PS: ambient x hemi + sun x N.L x visibility + fill lights. So the walls
// react to the real sun direction, the sun shadow map (a building shadow over the crater leaves only the sky term)
// and the cloud shade; the rim casts a soft shadow into the bowl (height-field march towards the sun) and the bowl
// keeps less sky (baked horizon occlusion).
//
// Samplers: s0 relief texture (2 x 2 cells, W3DScorch::bakeCraterRelief): rg = relief normal xy (decal frame = world
//           xy) x 0.5 + 0.5, b = sky visibility, a = height in decal radius units + 0.5. s7 shadow map (ShadowCommon).
// Registers:
//   c0      terrain ambient (global light 0 ambient)
//   c2-c9   sun shadow + balance (ShadowCommon.hlsli, SunShadowMapClass::Apply_Receiver)
//   c16     x = sun shadow map active, y = hemi strength, z = linear light (ModernHDR target), w = relief strength
//   c17-c19 light ray of global light 0..2, c20-c22 diffuse of global light 0..2 (as TerrainSM3PS)
//   c23     x = texel size, y = cell size in uv, z = inner cell span in uv, w = churned soil tint strength
//   c24     x = self-shadow penumbra, y = sky term weight, z = shade floor (darkest factor), w = lit cap (brightest)
//   c25     x = bounce: sunlight reflected by the lit sand walls into the bowl (x flat sun irradiance x (1 - sky)),
//           y = dev debug (1 = flat terrain normal, 2 = no self shadow), z = contrast exponent of the factor
#define SUN_SHADOWS 1
#include "ShadowCommon.hlsli"

sampler2D Relief   : register(s0);
float4 Ambient     : register(c0);
float4 Params      : register(c16);
float4 LightRay0   : register(c17);
float4 LightRay1   : register(c18);
float4 LightRay2   : register(c19);
float4 LightDiff0  : register(c20);
float4 LightDiff1  : register(c21);
float4 LightDiff2  : register(c22);
float4 CellParams  : register(c23);
float4 Tune        : register(c24);
float4 Tune2       : register(c25);

struct PSIn
{
	float4 diffuse : COLOR0;	// rgb = terrain normal x 0.5 + 0.5, a = cell / 3
	float2 uv      : TEXCOORD0;
	float4 world   : TEXCOORD1;	// xyz = world position, w = fog factor
	float2 vpos    : VPOS;
};

float3 CraterLin(float3 c)
{
	return (Params.z > 0.5) ? pow(max(c, 0.0), 2.2) : c;
}

// Static terrain light at normal n with sun visibility vis and sky visibility sky (TerrainSM3PS formula).
float3 CraterLight(float3 n, float vis, float sky)
{
	float hemi = 1.0 - Params.y * (1.0 - saturate(n.z));
	float3 amb = CraterLin(Ambient.rgb) * hemi * sky;
	float3 sun0 = CraterLin(LightDiff0.rgb) * saturate(dot(LightRay0.xyz, n));
	float3 fill = (CraterLin(LightDiff1.rgb) * saturate(dot(LightRay1.xyz, n)) + CraterLin(LightDiff2.rgb) * saturate(dot(LightRay2.xyz, n))) * sky;
	float3 l;
	if (Params.x > 0.5)
		l = (amb + fill) * SunBalanceAmb.rgb + sun0 * (SunBalanceSun.rgb * vis);
	else
		l = amb + fill + sun0 * vis;
	return (Params.z > 0.5) ? l : saturate(l);
}

float ReliefHeight(float2 cellOrigin, float2 p)
{
	float2 uv = cellOrigin + (saturate(p * 0.5 + 0.5)) * CellParams.z;
	return tex2Dlod(Relief, float4(uv, 0.0, 0.0)).a - 0.5;
}

float4 main(PSIn i) : COLOR
{
	// decal coordinates (-1..1 = decal radius, unclamped) and the cell (vertex alpha x 3) of this pixel
	float2 p = i.uv;
	float r = length(p);
	float cellIdx = floor(i.diffuse.a * 3.0 + 0.5);
	float2 cell = float2(fmod(cellIdx, 2.0), floor(cellIdx * 0.5));
	float2 cellOrigin = cell * CellParams.y + CellParams.x;
	float4 t = tex2D(Relief, cellOrigin + saturate(p * 0.5 + 0.5) * CellParams.z);
	float3 nt = normalize(i.diffuse.rgb * 2.0 - 1.0);
	if (Tune2.y > 0.5 && Tune2.y < 1.5)
		nt = float3(0.0, 0.0, 1.0);	// dev: flat terrain normal
	float2 nrel = t.rg * 2.0 - 1.0;
	float nz = sqrt(saturate(1.0 - dot(nrel, nrel)));
	// slopes add: terrain gradient + crater gradient (x relief strength)
	float3 nc = normalize(float3(nt.xy / max(nt.z, 0.2) + nrel / max(nz, 0.15) * Params.w, 1.0));


	// self shadow: march the height field towards the sun; soft (penumbra grows with the distance to the occluder)
	float3 L = normalize(LightRay0.xyz);
	float lxy = length(L.xy);
	float self = 1.0;
	if (L.z > 0.0 && lxy > 1e-3 && r < 0.98 && Tune2.y < 1.5)
	{
		float2 dir = L.xy / lxy;
		float rise = L.z / lxy;
		float h0 = (t.a - 0.5) * Params.w;
		float occ = 0.0;
		// per-pixel / per-frame start offset (resolved by TAA): no banding between the march steps
		float j = frac(52.9829189 * frac(dot(i.vpos + SunShadowFade.w, float2(0.06711056, 0.00583715))));
		[unroll] for (int k = 0; k < 12; ++k)
		{
			float s = (k + j) * 0.09 + 0.01;
			float hq = ReliefHeight(cellOrigin, p + dir * s) * Params.w;
			occ = max(occ, (hq - (h0 + s * rise)) / (Tune.x * s + 0.004));
		}
		self = 1.0 - saturate(occ);
	}

	float vis = 1.0;
	if (Params.x > 0.5)
		vis = SunShadow(i.world.xyz, nt);

	float sky = lerp(1.0, t.b, Tune.y);
	float3 lc = CraterLight(nc, vis * self, sky);
	// interreflection: the bowl sees its own sunlit walls where it does not see the sky
	float3 bounce = CraterLin(LightDiff0.rgb) * saturate(L.z) * vis * (1.0 - sky) * Tune2.x;
	lc += (Params.x > 0.5) ? bounce * SunBalanceSun.rgb : bounce;
	float3 lt = CraterLight(nt, vis, 1.0);
	float3 f = (lc + 0.01) / (lt + 0.01);
	f = exp(log(max(f, 1e-3)) * Tune2.z);	// contrast of the relief shading (1 = physical ratio)
	// soft floor / cap (softplus): a hard clamp leaves a flat plateau that reads as a cut-out patch
	f = Tune.z + 0.08 * log(1.0 + exp((f - Tune.z) / 0.08));
	f = Tune.w - 0.15 * log(1.0 + exp((Tune.w - f) / 0.15));
	// churned, darker and slightly warmer soil over the bowl and ejecta (neutral at the decal edge)
	float w = smoothstep(0.86, 0.50, r) * CellParams.w;
	f *= float3(1.0 - 0.03 * w, 1.0 - 0.06 * w, 1.0 - 0.10 * w);
	f = lerp(float3(1.0, 1.0, 1.0), f, i.world.w * step(r, 1.0));
	return float4(f * 0.5, 1.0);
}
