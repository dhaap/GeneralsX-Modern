// GeneralsX @feature dhaap 08/12/2026 ModernDunes: procedural macro dune field on sand, conveyed by lighting only.
//
// No geometry or game logic changes: a world-space dune height field h(x, y) (never displaced) perturbs the lighting
// normal, shadows itself from the sun (short horizon march along the sun direction) and tints lee faces (cooler sky
// light) and crests (faint warm rim at low sun). Included by TerrainMaterials.hlsli; only sand material classes
// (sand flag of the slot) on flat ground get dunes, faded out on steep real slopes and with distance.
//
// Field: phase = (distance along the map breeze) / wavelength + domain warp (two slow value-noise octaves: crests bend,
// the local wavelength varies ~60-200 units, the warp gradient stays below the base frequency so crests never fold);
// profile P(t): trough at 0, gentle windward rise u^2 (2 - u), sharpish crest at t = 0.72, steep lee (1 - v)^2 flattening
// into the interdune; amplitude = large flat / duned patches x slow height variation x along-crest breakup. Gradients are
// analytic (value noise with derivatives); the crest slope change is smoothed over the pixel footprint (no shimmer).
//
// Registers:
//   c42 x = on, y = 1 / base wavelength (world units), z = amplitude (world units), w = normal strength
//   c43 x = self-shadow strength, y = lee cool ambient strength, z = crest rim strength, w = ripple coupling
//   c44 x = fade start distance, y = 1 / fade range, z = debug view
float4 DuneParams : register(c42);
float4 DuneLook   : register(c43);
float4 DuneFade   : register(c44);

static const float DUNE_C = 0.72;	// crest position in the phase

struct DuneResult
{
	float  mask;		// dune presence: sand x flat ground x distance
	float  warp;		// domain warp (phase cycles), for the ripples
	float2 gwarp;		// world gradient of the warp
	float3 dn;			// lighting normal perturbation (-grad h)
	float  ripple;		// ripple strength factor (denser on windward slopes, none on lee faces)
	float  shadow;		// dune self-shadow sun visibility (1 = lit)
	float3 tint;		// multiplicative tint (cool lee faces)
	float3 rim;			// additive crest rim, in units of albedo x sun colour
};

DuneResult DuneNone()
{
	DuneResult D;
	D.mask = 0.0;
	D.warp = 0.0;
	D.gwarp = float2(0.0, 0.0);
	D.dn = float3(0.0, 0.0, 0.0);
	D.ripple = 1.0;
	D.shadow = 1.0;
	D.tint = float3(1.0, 1.0, 1.0);
	D.rim = float3(0.0, 0.0, 0.0);
	return D;
}

// Value noise with derivatives: x = value [0,1], yz = d/dp.
float3 DuneNoiseD(float2 p)
{
	float2 i = floor(p);
	float2 f = frac(p);
	float2 u = f * f * (3.0 - 2.0 * f);
	float2 du = 6.0 * f * (1.0 - f);
	float a = TMatHash(i);
	float b = TMatHash(i + float2(1.0, 0.0));
	float c = TMatHash(i + float2(0.0, 1.0));
	float d = TMatHash(i + float2(1.0, 1.0));
	float k = a - b - c + d;
	return float3(a + (b - a) * u.x + (c - a) * u.y + k * u.x * u.y, du.x * ((b - a) + k * u.y), du.y * ((c - a) + k * u.x));
}

// Dune profile height (0..1) at phase t.
float DuneProfile(float t)
{
	t = frac(t);
	float u = saturate(t / DUNE_C);
	float v = saturate((t - DUNE_C) / (1.0 - DUNE_C));
	return t < DUNE_C ? u * u * (2.0 - u) : (1.0 - v) * (1.0 - v);
}

// dP/dt with the slope break at the crest smoothed over w (phase units).
float DuneProfileSlope(float t, float w)
{
	t = frac(t);
	float u = min(t / DUNE_C, 1.3);
	float v = clamp((t - DUNE_C) / (1.0 - DUNE_C), -0.3, 1.0);
	float sw = (4.0 * u - 3.0 * u * u) / DUNE_C;
	float sl = -2.0 * (1.0 - v) / (1.0 - DUNE_C);
	return lerp(sw, sl, smoothstep(DUNE_C - w, DUNE_C + w, t));
}

// world: world position; nSmooth: smooth height-map normal; sand: sand coverage (0..1, no slope term); dist: distance to
// the eye; wd: breeze direction (unit, the way the wind blows); sunRay: towards the sun (not normalised); fpw: world
// units per pixel.
DuneResult TerrainDunes(float3 world, float3 nSmooth, float sand, float dist, float2 wd, float3 sunRay, float fpw)
{
	DuneResult D = DuneNone();
	if (DuneParams.x < 0.5)
		return D;

	float2 wp = float2(-wd.y, wd.x);	// along the crests (not const: vkd3d)
	float2 q = float2(dot(world.xy, wd), dot(world.xy, wp));
	float f0 = DuneParams.y;

	// Domain warp (phase cycles). d/dq of n(q * s) = s * n'.
	// Along the wind the scales are long (the phase gradient stays positive: crests never fold), across it short (sinuous
	// crests, slowly turning orientation).
	float3 w1 = DuneNoiseD(q * float2(1.0 / 700.0, 1.0 / 380.0) + float2(3.1, 7.7));
	float3 w2 = DuneNoiseD(q * float2(1.0 / 600.0, 1.0 / 150.0) + float2(11.3, 1.9));
	float3 w3 = DuneNoiseD(q * float2(1.0 / 500.0, 1.0 / 75.0) + float2(4.6, 13.2));
	D.warp = w1.x * 2.5 + w2.x * 1.4 + w3.x * 0.9;
	float2 gwq = w1.yz * float2(2.5 / 700.0, 2.5 / 380.0) + w2.yz * float2(1.4 / 600.0, 1.4 / 150.0) +
		w3.yz * float2(0.9 / 500.0, 0.9 / 75.0);
	D.gwarp = gwq.x * wd + gwq.y * wp;

	D.mask = sand * smoothstep(0.88, 0.97, nSmooth.z) * saturate(1.0 - (dist - DuneFade.x) * DuneFade.y);
	if (D.mask <= 0.0)
		return D;

	float ph = q.x * f0 + D.warp;
	// where the warp octaves line up against the wind the crests could fold (mirrored dunes): keep the shading gradient
	// pointing downwind
	float2 gph = (f0 + max(gwq.x, -0.7 * f0)) * wd + gwq.y * wp;
	float gl = length(gph);

	// Amplitude: duned / flat patches (~560 units), slow height variation (~240), along-crest breakup (q space).
	float3 a1 = DuneNoiseD(world.xy * (1.0 / 560.0) + float2(5.2, 1.3));
	float3 a2 = DuneNoiseD(world.xy * (1.0 / 240.0) + float2(2.7, 9.4));
	float3 a3 = DuneNoiseD(q * float2(1.0 / 150.0, 1.0 / 60.0) + float2(8.8, 4.1));
	float s1t = saturate((a1.x - 0.32) / 0.36);
	float s1 = s1t * s1t * (3.0 - 2.0 * s1t);
	float2 gs1 = (6.0 * s1t * (1.0 - s1t) / 0.36) * a1.yz * (1.0 / 560.0);
	float s2 = 0.45 + 0.55 * a2.x;
	float2 gs2 = 0.55 * a2.yz * (1.0 / 240.0);
	float s3 = 0.3 + 0.7 * a3.x;
	float2 gs3q = 0.7 * a3.yz * float2(1.0 / 150.0, 1.0 / 60.0);
	float2 gs3 = gs3q.x * wd + gs3q.y * wp;
	float amp = s1 * s2 * s3;
	float2 gamp = gs1 * s2 * s3 + s1 * gs2 * s3 + s1 * s2 * gs3;

	float A = DuneParams.z;
	float w = clamp(fpw * gl * 1.5, 0.02, 0.25);
	float P = DuneProfile(ph);
	float dP = DuneProfileSlope(ph, w);
	float2 gh = A * (amp * dP * gph + P * gamp);

	float3 L = normalize(sunRay);
	float lowSun = 1.0 - smoothstep(0.3, 0.75, L.z);
	float k = DuneParams.w * D.mask * lerp(0.8, 1.25, lowSun);
	D.dn = float3(-gh * k, 0.0);

	// Slopes along the phase direction (world rise per unit): windward > 0, lee < 0.
	float sw = dP * A * amp * gl;
	float lee = smoothstep(0.03, 0.15, -sw);
	float windward = smoothstep(0.01, 0.06, sw);
	D.ripple = lerp(1.0, lerp(0.85, 1.35, windward) * (1.0 - lee), D.mask * DuneLook.w * saturate(amp * 4.0));

	// Self-shadow: march along the sun direction through the 1D (locally linearised) profile, a few steps in phase units.
	float lh = length(L.xy);
	if (L.z > 0.0 && lh > 0.05 && DuneLook.x > 0.0)
	{
		float2 Lh = L.xy / lh;
		float tanE = L.z / lh;
		float rate = dot(gph, Lh);	// phase cycles per world unit towards the sun
		float h0 = A * amp * P;
		float soft = A * amp * 0.12 + 0.3;
		float occ = 0.0;
		for (int s = 0; s < 4; ++s)
		{
			float fs = (float)s;
			float d = min((0.05 + 0.04 * fs + 0.03 * fs * fs) / max(abs(rate), 1e-4), 500.0);	// 0.05 .. 0.44 cycles
			float hs = A * amp * DuneProfile(ph + rate * d);
			occ = max(occ, (hs - (h0 + d * tanE)) / soft);
		}
		D.shadow = 1.0 - saturate(occ) * DuneLook.x * D.mask;
	}

	// Lee faces / dune shadow: cooler sky bounce; crests: faint warm rim at low sun.
	float3 nD = normalize(nSmooth + D.dn);
	float ndl = saturate(dot(nD, L));
	float sunlit = saturate(ndl * 4.0) * D.shadow;
	float coolW = DuneLook.y * D.mask * saturate(amp * 3.0) * max(lee * (1.0 - sunlit), 1.0 - D.shadow);
	D.tint = lerp(float3(1.0, 1.0, 1.0), float3(0.92, 0.97, 1.06), coolW);
	float cw = max(0.04, w);
	float ct = frac(ph) - DUNE_C;
	float crest = exp(-ct * ct / (2.0 * cw * cw)) * saturate(amp * 3.0);
	D.rim = float3(1.0, 0.82, 0.6) * (DuneLook.z * D.mask * crest * lowSun * ndl * D.shadow);
	if (DuneFade.z > 0.5)	// GX_DUNES 10th value = 1: debug view (r = warp, g = phase, b = amplitude)
		D.tint = float3(frac(D.warp), frac(ph), amp) * 3.0;
	return D;
}
