// GeneralsX @feature dhaap 08/12/2026 ModernTerrainMaterials: real PBR material sets on the SM3 terrain.
//
// Each terrain texture class of the map's atlas maps to one set of a global material library (sand, rippled sand, dirt,
// rock, grass, grassy dirt, asphalt, worn asphalt, concrete, snow, gravel, cobble; table gxtm_materials.txt built by
// scripts/tooling/hdassets/terrainmats.py from CC0 ambientCG sets); per map the six sets covering the most tile area are
// bound to the six slots. The material id map (s15, point sampled at the base / blend tile atlas uv,
// TerrainShaderSM3::updateMaterialIdMap) gives per tile: R = (slot + 1) * 32 / 255 (0 = no material), G = detail gain / 2
// (variance transfer, original tile vs set), B = albedo replacement; its bottom half (v + 0.5) the tile's mean colour.
//
// Material textures (s9-s14, wrap, anisotropic trilinear): R = luminance detail ratio * 0.5, GB = tangent normal xy
// (x = +world x, y = +world y on the top projection), A = height. Detail mode (natural ground): the original tile colour
// is multiplied by the set's luminance detail (runtime mean transfer), so maps keep their palette. Replace mode (asphalt,
// concrete, snow, cobble): the set's structure on the tile's mean colour replaces the tile's painted texture, except where
// the tile deviates strongly from its mean (parking lines, cracks, grass patches in snow), which is kept.
//
// Per pixel: world-space projection (top; dominant side plane on steep faces), two decorrelated taps (rotated + scaled,
// picked by height against a smooth noise) so the 36-unit material tile does not repeat visibly, height-based blend of
// the base and blend tile layers (sand settles into rock cracks), short parallax (two offset steps, near only), normal
// perturbation lit by the existing sun / shadow / cloud path, roughness-driven sun specular with a subtle sand sheen and
// procedural wind ripples on sand aligned to the map breeze. Everything fades out with distance (TMatEye.w / TMatTune.z)
// so far terrain stays calm and the original tile dominates.
//
// Registers:
//   c33 x = on, y = 1 / tile size (world units), z = detail strength, w = normal strength
//   c34 xyz = eye position, w = 1 / fade range
//   c35 xy = breeze direction (unit), z = ripple frequency (1 / world units), w = ripple strength
//   c36 atlas uv -> id map uv: xy scale, zw offset
//   c37 roughness of slots 0-3, c38 xy roughness of slots 4-5, z = parallax depth (world units), w = height blend band
//   c39 x = specular strength, y = sheen strength, z = fade start distance, w = ModernTerrainRelief strength (0 = off:
//       the short two-step parallax below; > 0: parallax occlusion search + height-field sun self-shadow)
//   c40 sand flags (ripples / sheen) of slots 0-3, c41 xy = sand flags of slots 4-5
sampler2D TMat0  : register(s9);
sampler2D TMat1  : register(s10);
sampler2D TMat2  : register(s11);
sampler2D TMat3  : register(s12);
sampler2D TMat4  : register(s13);
sampler2D TMat5  : register(s14);
sampler2D TMatId : register(s15);

float4 TMatParams : register(c33);
float4 TMatEye    : register(c34);
float4 TMatWind   : register(c35);
float4 TMatIdXf   : register(c36);
float4 TMatRough0 : register(c37);
float4 TMatRough1 : register(c38);
float4 TMatTune   : register(c39);
float4 TMatSand0  : register(c40);
float4 TMatSand1  : register(c41);

struct TMatLayer
{
	float slot;		// -1 = no material
	float gain;
	float rep;		// albedo replacement 0..1
	float3 mean;	// mean colour of the original tile (gamma)
};

struct TMatResult
{
	float  weight;		// blend tile weight after the height blend
	float3 dn;			// world-space normal perturbation (added to the lighting normal)
	float  rough;
	float  sand;		// sand coverage (sheen, ripples)
	float  fade;		// 1 near, 0 far
	float  cover;		// material coverage * fade (fades the luminance relief bump)
	// GeneralsX @feature dhaap 08/12/2026 ModernDunes: dune self-shadow (sun visibility), lee tint, crest rim (x albedo x sun colour)
	float  duneShadow;
	float3 duneTint;
	float3 duneRim;
};

TMatResult TMatNone(float blend)
{
	TMatResult r;
	r.weight = blend;
	r.dn = float3(0.0, 0.0, 0.0);
	r.rough = 0.8;
	r.sand = 0.0;
	r.fade = 0.0;
	r.cover = 0.0;
	r.duneShadow = 1.0;	// GeneralsX @feature dhaap 08/12/2026 ModernDunes
	r.duneTint = float3(1.0, 1.0, 1.0);
	r.duneRim = float3(0.0, 0.0, 0.0);
	return r;
}

TMatLayer TMatReadId(float2 atlasUV)
{
	float2 iuv = atlasUV * TMatIdXf.xy + TMatIdXf.zw;
	float4 id = tex2Dlod(TMatId, float4(iuv, 0.0, 0.0));
	TMatLayer l;
	l.slot = floor(id.r * (255.0 / 32.0) + 0.5) - 1.0;
	l.gain = id.g * 2.0;
	l.rep = id.b;
	l.mean = float3(0.5, 0.5, 0.5);
	if (l.rep > 0.0)
		l.mean = tex2Dlod(TMatId, float4(iuv + float2(0.0, 0.5), 0.0, 0.0)).rgb;
	return l;
}

float4 TMatFetch(float slot, float2 uv, float2 gx, float2 gy)
{
	float4 s = float4(0.5, 0.5, 0.5, 0.5);
	if (slot < 0.5)
	{
		if (slot > -0.5)
			s = tex2Dgrad(TMat0, uv, gx, gy);
	}
	else if (slot < 1.5)
		s = tex2Dgrad(TMat1, uv, gx, gy);
	else if (slot < 2.5)
		s = tex2Dgrad(TMat2, uv, gx, gy);
	else if (slot < 3.5)
		s = tex2Dgrad(TMat3, uv, gx, gy);
	else if (slot < 4.5)
		s = tex2Dgrad(TMat4, uv, gx, gy);
	else
		s = tex2Dgrad(TMat5, uv, gx, gy);
	return s;
}

float TMatHash(float2 p)
{
	return frac(sin(dot(p, float2(127.1, 311.7))) * 43758.5453);
}

// Smooth value noise in [0,1]
float TMatNoise(float2 p)
{
	float2 i = floor(p);
	float2 f = frac(p);
	f = f * f * (3.0 - 2.0 * f);
	float a = TMatHash(i);
	float b = TMatHash(i + float2(1.0, 0.0));
	float c = TMatHash(i + float2(0.0, 1.0));
	float d = TMatHash(i + float2(1.0, 1.0));
	return lerp(lerp(a, b, f.x), lerp(c, d, f.x), f.y);
}

#include "TerrainDunes.hlsli"	// GeneralsX @feature dhaap 08/12/2026 ModernDunes

// Two decorrelated taps of one slot (second one rotated ~63 degrees and scaled 0.79), chosen by height against a smooth
// noise so neither the tile nor a cross-fade blur is visible. Normal xy returned in the tap-A (projection) frame.
float4 TMatSample(float slot, float2 uv, float2 gx, float2 gy, float sel)
{
	const float2x2 R = float2x2(0.4536, -0.8912, 0.8912, 0.4536);	// rotation by 63 deg
	const float k = 0.79;
	float4 a = TMatFetch(slot, uv, gx, gy);
	float2 uvB = mul(R, uv) * k + float2(0.371, 0.713);
	float4 b = TMatFetch(slot, uvB, mul(R, gx) * k, mul(R, gy) * k);
	// rotate the normal of tap B back into the projection frame: n_proj = R^T n_B
	float2 nb = b.gb * 2.0 - 1.0;
	nb = mul(nb, R);
	b.gb = nb * 0.5 + 0.5;
	float t = saturate((b.a - a.a) * 2.0 + (sel - 0.5) * 3.0 + 0.5);
	t = t * t * (3.0 - 2.0 * t);
	return lerp(a, b, t);
}

float TMatSlotFlag(float slot, float4 f0, float4 f1)
{
	float4 sel0 = float4(abs(slot) < 0.5, abs(slot - 1.0) < 0.5, abs(slot - 2.0) < 0.5, abs(slot - 3.0) < 0.5);
	float2 sel1 = float2(abs(slot - 4.0) < 0.5, slot > 4.5);
	return dot(sel0, f0) + dot(sel1, f1.xy);
}

// Large-scale wear of paved / snow surfaces (stains, patches, drifts at 15-45 world units): the replaced albedo would
// otherwise be one flat mean colour across a whole parking lot or snow field.
float TMatWear(float2 p)
{
	return (TMatNoise(p * 0.067) - 0.5) * 1.2 + (TMatNoise(p * 0.023 + 5.3) - 0.5) * 0.8;
}

// Albedo of one layer: detail mode multiplies the tile by the set's luminance detail; replace mode puts the set's detail
// on the tile's mean colour except where the tile itself deviates strongly from that mean in luminance or hue (painted
// lines, cracks, grass patches in snow).
float3 TMatApply(float3 c, TMatLayer l, float d, float k, float kr, float2 p)
{
	float3 detail = c * max(1.0 + d * k, 0.0);
	if (l.rep <= 0.0)
		return detail;
	const float3 lumaW = float3(0.299, 0.587, 0.114);
	float3 m = GXLIN(l.mean);
	float dev = dot(c, lumaW) / max(dot(m, lumaW), 1e-3);
#ifdef HDR_LINEAR
	dev = pow(max(dev, 0.0), 1.0 / 2.2);
#endif
	float keep = smoothstep(0.2, 0.38, abs(dev - 1.0));
	float3 ch = c / max(dot(c, lumaW), 1e-3) - m / max(dot(m, lumaW), 1e-3);
	keep = max(keep, smoothstep(0.08, 0.18, length(ch)));
	float lm = dot(l.mean, lumaW);
	float wear = 1.0 + TMatWear(p) * lerp(0.09, 0.04, smoothstep(0.6, 0.85, lm));
	float3 rc = m * max(1.0 + d * TMatParams.z, 0.0) * wear;
	return lerp(detail, rc, l.rep * (1.0 - keep) * kr);
}

float TMatSlotRough(float slot)
{
	float r = 0.8;
	if (slot > -0.5)
	{
		float4 sel0 = float4(slot < 0.5, abs(slot - 1.0) < 0.5, abs(slot - 2.0) < 0.5, abs(slot - 3.0) < 0.5);
		float2 sel1 = float2(abs(slot - 4.0) < 0.5, slot > 4.5);
		r = dot(sel0, TMatRough0) + dot(sel1, TMatRough1.xy);
	}
	return r;
}

// uvBase / uvBlend: atlas uv of the two tile layers; blend: vertex alpha; world: world position; nSmooth: smooth height
// map normal (z up).
// baseC / blendC: tile colours of the two layers, returned with the material applied.
// sunRay: towards the sun (light 0, not normalised; ModernDunes self-shadow / rim).
TMatResult TerrainMaterials(float2 uvBase, float2 uvBlend, float blend, float3 world, float3 nSmooth, inout float3 baseC,
	inout float3 blendC, float3 sunRay)
{
	TMatResult r = TMatNone(blend);
	// screen derivatives first (before any divergent branch)
	float3 dwx = ddx(world);
	float3 dwy = ddy(world);

	TMatLayer l0 = TMatReadId(uvBase);
	TMatLayer l1 = TMatReadId(uvBlend);
	if (l0.slot < -0.5 && l1.slot < -0.5)
		return r;

	float3 toEye = TMatEye.xyz - world;
	float dist = length(toEye);
	r.fade = saturate(1.0 - (dist - TMatTune.z) * TMatEye.w);
	r.fade *= r.fade;

	// GeneralsX @feature dhaap 08/12/2026 ModernDunes: macro dune field on sand (lighting only), also beyond the material detail fade
	DuneResult D = DuneNone();
	if (DuneParams.x > 0.5)
	{
		float sandD0 = (l0.slot > -0.5) ? TMatSlotFlag(l0.slot, TMatSand0, TMatSand1) : 0.0;
		float sandD1 = (l1.slot > -0.5) ? TMatSlotFlag(l1.slot, TMatSand0, TMatSand1) : 0.0;
		if (max(sandD0, sandD1) > 0.0)
				D = TerrainDunes(world, nSmooth, lerp(sandD0, sandD1, blend), dist, TMatWind.xy, sunRay,
				length(abs(dwx.xy) + abs(dwy.xy)));
		r.dn = D.dn;
		r.duneShadow = D.shadow;
		r.duneTint = D.tint;
		r.duneRim = D.rim;
	}
	if (r.fade <= 0.0)
		return r;

	// Projection: top (world xy) or, on steep faces, the dominant side plane.
	float steep = saturate((0.78 - nSmooth.z) * 5.0);
	bool side = steep > 0.5;
	bool sideX = abs(nSmooth.x) > abs(nSmooth.y);
	float2 pw = side ? (sideX ? float2(world.y * sign(nSmooth.x), -world.z) : float2(-world.x * sign(nSmooth.y), -world.z)) : world.xy;
	float2 uv = pw * TMatParams.y;
	float2 gx = (side ? (sideX ? float2(dwx.y * sign(nSmooth.x), -dwx.z) : float2(-dwx.x * sign(nSmooth.y), -dwx.z)) : dwx.xy) * TMatParams.y;
	float2 gy = (side ? (sideX ? float2(dwy.y * sign(nSmooth.x), -dwy.z) : float2(-dwy.x * sign(nSmooth.y), -dwy.z)) : dwy.xy) * TMatParams.y;
	float sel = TMatNoise(pw * (TMatParams.y * 0.45));

	// Short parallax (top projection, near only): two offset-limited steps on the dominant layer.
	float3 V = toEye / max(dist, 1e-3);
	float near = saturate(1.0 - dist * TMatEye.w * 1.6);
	float domSlot = (blend > 0.5 && l1.slot > -0.5) || l0.slot < -0.5 ? l1.slot : l0.slot;
	float relief = TMatTune.w;
	float reliefShadow = 1.0;
	if (!side && near > 0.0 && TMatRough1.z > 0.0 && relief <= 0.0)
	{
		float2 dirUV = V.xy * (TMatRough1.z * near * TMatParams.y);
		for (int k = 0; k < 2; ++k)
		{
			float hh = TMatSample(domSlot, uv, gx, gy, sel).a;
			uv += dirUV * (hh - 0.5) * 0.5;
		}
	}
	// GeneralsX @feature dhaap 10/12/2026 ModernTerrainRelief (roadmap G3): parallax occlusion mapping on the dominant
	// layer's height (a linear search down the view ray + one secant refinement), then a short march from the found point
	// towards the sun through the same height field: cracks, pebble gaps and rock seams that face away from the sun fall
	// into their own shadow (multiplied into the sun visibility with the dune self-shadow). Depth = relief x parallax
	// depth; both fade out with distance like the material detail (no shimmer at RTS zoom), top projection only.
	[branch] if (!side && near > 0.0 && TMatRough1.z > 0.0 && relief > 0.0)
	{
		const int STEPS = 5;
		float depth = TMatRough1.z * relief * near;
		// view ray in uv per unit of height (clamped at grazing angles)
		float2 rayUV = (V.xy / max(V.z, 0.35)) * (depth * TMatParams.y);
		float2 stepUV = -rayUV / STEPS;
		float stepH = 1.0 / STEPS;
		float2 cuv = uv;
		float rayH = 1.0;
		// single tap of the set for the searches (the decorrelated second tap only matters for the visible albedo / normal)
		float prevH = TMatFetch(domSlot, cuv, gx, gy).a;
		float prevRay = 1.0;
		float2 prevUV = cuv;
		[loop] for (int k = 0; k < STEPS; ++k)
		{
			if (prevH >= prevRay)
				break;
			prevUV = cuv;
			cuv += stepUV;
			rayH -= stepH;
			float hh = TMatFetch(domSlot, cuv, gx, gy).a;
			if (hh >= rayH)
			{
				// secant between the last point above and this one below the surface
				float a = prevRay - prevH;
				float b = hh - rayH;
				cuv = lerp(prevUV, cuv, a / max(a + b, 1e-4));
				rayH = lerp(prevRay, rayH, a / max(a + b, 1e-4));
				prevH = 2.0;	// done
				break;
			}
			prevH = hh;
			prevRay = rayH;
		}
		uv = cuv;
		// sun self-shadow: march up towards the sun from the surface point
		float3 Ls = normalize(sunRay);
		[branch] if (Ls.z > 0.05)
		{
			// a ~3 mips blurrier height field: shadows follow seams and the gaps between stones as connected shapes
			// instead of single-texel pits (speckle)
			float2 bgx = gx * 8.0, bgy = gy * 8.0;
			float h0 = TMatFetch(domSlot, uv, bgx, bgy).a;
			float2 sunUV = (Ls.xy / max(Ls.z, 0.2)) * (depth * TMatParams.y);
			float occ = 0.0;
			[unroll] for (int j = 1; j <= 3; ++j)
			{
				float t = j / 3.0;
				float hs = TMatFetch(domSlot, uv + sunUV * t * (1.0 - h0), bgx, bgy).a;
				// how far the height field rises above the sun ray at this point (soft: penumbra by height margin)
				occ = max(occ, (hs - (h0 + t * (1.0 - h0))) * (3.0 - 1.5 * t));	// soft penumbra by height margin
			}
			// not on sand: its relief is the ripples / dunes (own lighting), a micro shadow there reads as dark flecks
			float domSand = TMatSlotFlag(domSlot, TMatSand0, TMatSand1);
			reliefShadow = 1.0 - saturate(occ * 1.7) * near * (1.0 - domSand);
		}
	}

	float4 s0 = TMatSample(l0.slot, uv, gx, gy, sel);
	float4 s1 = (abs(l1.slot - l0.slot) < 0.5) ? s0 : TMatSample(l1.slot, uv, gx, gy, sel);

	// Height blend of the two layers (only between different materials; same-material blends keep the vertex alpha).
	if (abs(l1.slot - l0.slot) > 0.5)
	{
		float band = TMatRough1.w;
		float a0 = s0.a + (1.0 - blend) * 1.6;
		float a1 = s1.a + blend * 1.6;
		float m = max(a0, a1) - band;
		float b0 = max(a0 - m, 0.0);
		float b1 = max(a1 - m, 0.0);
		float hb = b1 / max(b0 + b1, 1e-4);
		r.weight = lerp(blend, hb, r.fade);
	}
	float w = r.weight;

	float k = TMatParams.z * r.fade;
	float d0 = (l0.slot > -0.5) ? (s0.r * 2.0 - 1.0) * l0.gain : 0.0;
	float d1 = (l1.slot > -0.5) ? (s1.r * 2.0 - 1.0) * l1.gain : 0.0;
	// replaced layers stay replaced further out than the detail fades (the set's mips converge to the mean colour)
	float kr = sqrt(r.fade);
	if (l0.slot > -0.5)
		baseC = TMatApply(baseC, l0, d0, k, kr, world.xy);
	if (l1.slot > -0.5)
		blendC = TMatApply(blendC, l1, d1, k, kr, world.xy);

	float has0 = l0.slot > -0.5 ? 1.0 : 0.0;
	float has1 = l1.slot > -0.5 ? 1.0 : 0.0;
	float2 n2 = lerp((s0.gb * 2.0 - 1.0) * has0, (s1.gb * 2.0 - 1.0) * has1, w) * (TMatParams.w * r.fade);
	if (side)
	{
		float3 t = sideX ? float3(0.0, sign(nSmooth.x), 0.0) : float3(-sign(nSmooth.y), 0.0, 0.0);
		r.dn += (t * n2.x + float3(0.0, 0.0, -1.0) * n2.y) * steep;	// GeneralsX @feature dhaap 08/12/2026 ModernDunes: += (dune normal)
	}
	else
	{
		r.dn += float3(n2, 0.0) * (1.0 - steep);
	}

	r.rough = lerp(TMatSlotRough(l0.slot), TMatSlotRough(l1.slot), w);
	float sand0 = (l0.slot > -0.5) ? TMatSlotFlag(l0.slot, TMatSand0, TMatSand1) : 0.0;
	float sand1 = (l1.slot > -0.5) ? TMatSlotFlag(l1.slot, TMatSand0, TMatSand1) : 0.0;
	r.sand = lerp(sand0, sand1, w) * saturate((nSmooth.z - 0.8) * 8.0);

	// Wind ripples on sand: asymmetric (gentle windward, steeper lee) crests across the breeze, warped by noise, faded out
	// before they are smaller than ~4 pixels (no shimmer at RTS zoom).
	if (r.sand > 0.0 && TMatWind.w > 0.0)
	{
		float2 wd = TMatWind.xy;
		float2 q = float2(dot(world.xy, wd), dot(world.xy, float2(-wd.y, wd.x)));
		float warp = TMatNoise(q * 0.045) * 4.0 + TMatNoise(q * float2(0.02, 0.11)) * 1.5;
		float ph = q.x * TMatWind.z + warp;
		float2 rdir = wd;
		float rfreq = TMatWind.z;
		if (DuneParams.x > 0.5)
		{
			// GeneralsX @feature dhaap 08/12/2026 ModernDunes: ripples follow the dune crests (a damped share of the dune domain warp) and are denser on
			// windward slopes, absent on lee faces
			float kw = (TMatWind.z / DuneParams.y) * 0.6 * DuneLook.w;
			ph += D.warp * kw;
			float2 gr = wd * TMatWind.z + D.gwarp * kw;
			rfreq = length(gr);
			rdir = gr / max(rfreq, 1e-5);
		}
		float th = 6.2831853 * ph;
		// h = sin(th + 0.7 sin th): skewed crest; dh/dph
		float dh = cos(th + 0.45 * sin(th)) * (1.0 + 0.45 * cos(th));
		// ripple fields come and go in patches (sheltered / wind-scoured sand)
		float patch = smoothstep(0.3, 0.75, TMatNoise(q * 0.012 + 17.0));
		float fp = length(abs(dwx.xy) + abs(dwy.xy)) * rfreq;
		float rf = 1.0 - smoothstep(0.12, 0.3, fp);
		// ripples sit in the low parts of the sand (crests of the set's own relief stay smoother)
		float hs = lerp(s0.a, s1.a, w);
		float amp = TMatWind.w * r.sand * rf * r.fade * (1.1 - 0.6 * hs) * patch * D.ripple;
		r.dn.xy -= rdir * (dh * amp * 0.35);
	}

	r.cover = lerp(has0, has1, w) * r.fade;
	r.duneShadow *= lerp(1.0, reliefShadow, lerp(has0, has1, w));	// GeneralsX @feature dhaap 10/12/2026 ModernTerrainRelief
	return r;
}

// Sun specular (GGX-like lobe, normalised loosely) + sand sheen, both in the units of the sun diffuse colour.
float3 TerrainMaterialSpecular(TMatResult m, float3 n, float3 world, float3 lightRay, float3 sunColor)
{
	if (m.cover <= 0.0)
		return float3(0.0, 0.0, 0.0);
	float3 V = normalize(TMatEye.xyz - world);
	float3 L = normalize(lightRay);
	float3 H = normalize(V + L);
	float nl = saturate(dot(n, L));
	float nh = saturate(dot(n, H));
	float a = max(m.rough * m.rough, 0.03);
	float a2 = a * a;
	float dd = nh * nh * (a2 - 1.0) + 1.0;
	float D = a2 / (3.14159 * dd * dd);
	float F = 0.04 + 0.96 * pow(1.0 - saturate(dot(V, H)), 5.0);
	float spec = min(D * F * 0.25, 2.0) * nl * TMatTune.x;
	// sand sheen: soft forward-scatter glow at grazing view towards the sun
	float sheen = pow(1.0 - saturate(dot(n, V)), 4.0) * saturate(dot(-V, L) * 0.5 + 0.5) * nl * m.sand * TMatTune.y;
	return sunColor * (spec + sheen) * m.cover;
}
