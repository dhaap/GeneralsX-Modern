// GeneralsX @feature dhaap 30/11/2026 ModernTerrainSlopes (TerrainSM3SlopesPS / TerrainSM3SlopesShadowPS).
//
// The terrain atlas is mapped planar from above, so on cliffs and steep banks one texel is stretched 5-10x down
// the slope and the face reads as a flat vertical smear. Sampling the atlas triplanar is not possible (packed
// tiles: no wrap, mips bleed), so steep pixels get a procedural rock structure instead:
//   - strata: two layers of beds along world z (warped by low frequency noise on world xy so the beds wander),
//     each bed recessed at the bottom and protruding at the top -> lit ledge lips, shaded bed faces;
//   - grain: value noise fbm projected on the vertical face planes (yz / xz, weighted by |N.x| / |N.y|);
//   - both modulate the atlas colour (tone) and form a height field whose screen-space gradient bumps the
//     lighting normal (surface gradient bump, Mikkelsen 2010).
// Curvature: divergence of the height-map normal field (bilinear samples one texel either side), so creases
// and ledge bottoms darken and convex lips brighten (applied to the light, everywhere on the terrain).
//
// Needs (declared by TerrainSM3PS): sampler NormalMap (s4, LINEAR filtered for this variant), NormalParams (c23).
// Registers:
//   c25  x = rock strength (0..1), y = slope where rock starts (1 - N.z), z = slope where rock is full, w = curvature strength
//   c26  x = 1 / strata period (world units), y = grain frequency (1 / world units), z = ledge depth (world units), w = streak flatten (0..1)
float4 SlopeParams  : register(c25);
float4 StrataParams : register(c26);

struct SlopeResult
{
	float3 normal;		// lighting normal (smooth normal bumped by the rock height field)
	float3 tone;		// albedo multiplier of the rock structure (1 where flat)
	float weight;		// 0 flat .. 1 cliff
	float3 curvature;	// light multiplier from the height map curvature
};

// Hash without sin (stable for large world coordinates). Dave Hoskins, "Hash without Sine".
float hash12(float2 p)
{
	float3 p3 = frac(float3(p.x, p.y, p.x) * 0.1031);
	p3 += dot(p3, p3.yzx + 33.33);
	return frac((p3.x + p3.y) * p3.z);
}

float hash11(float p)
{
	p = frac(p * 0.1031);
	p *= p + 33.33;
	p *= p + p;
	return frac(p);
}

float vnoise(float2 p)
{
	float2 i = floor(p);
	float2 fr = p - i;
	float2 u = fr * fr * (3.0 - 2.0 * fr);
	float a = hash12(i);
	float b = hash12(i + float2(1.0, 0.0));
	float c = hash12(i + float2(0.0, 1.0));
	float d = hash12(i + float2(1.0, 1.0));
	return lerp(lerp(a, b, u.x), lerp(c, d, u.x), u.y);
}

// 3 octave fbm in -0.5..0.5, octaves fade out before they alias (px = world units per pixel).
float fbm3(float2 p, float px)
{
	float s = 0.0;
	float amp = 0.5;
	float freq = 1.0;
	float k = px * StrataParams.y;
	s += amp * (vnoise(p) - 0.5) * saturate(1.5 - k * 1.5);
	s += 0.5 * amp * (vnoise(p * 2.03 + 17.1) - 0.5) * saturate(1.5 - k * 3.0);
	s += 0.25 * amp * (vnoise(p * 4.11 + 41.7) - 0.5) * saturate(1.5 - k * 6.0);
	return s * 1.6;
}

// One strata layer. z in bed units, xy = horizontal world position (beds pinch out sideways).
// Returns x = outward height (0..1), y = tone of the bed, z = crease (0 at bed bottom .. 1), w = bed id
float4 strata(float z, float2 xy)
{
	// Uneven bed thickness (offset slope stays > -1, so z stays monotonic).
	z += (vnoise(float2(z * 0.45, 3.7)) - 0.5) * 0.9;
	float id = floor(z);
	float t = z - id;
	float rnd = hash11(id + 7.0);
	// Recessed at the bottom, rising to a lip at the top, then a short drop to the next bed.
	float h = smoothstep(0.0, 0.7, t) * (1.0 - smoothstep(0.7, 1.0, t));
	// Each bed fades in and out along the face, so lips do not read as contour lines.
	float pinch = saturate(vnoise(xy * 0.045 + id * 7.31) * 1.7 - 0.15);
	h *= (0.35 + 0.9 * rnd) * pinch;
	float tone = 0.82 + 0.3 * hash11(id + 113.0);
	return float4(h, lerp(1.0, tone, 0.4 + 0.6 * pinch), lerp(1.0, smoothstep(0.0, 0.35, t), pinch), id);
}

// Sparse, slightly slanted joints splitting a bed into long blocks. h = horizontal coordinate along the face,
// z = height (world units). Returns x = block depth (-0.5..0.5), y = joint (0 inside the joint .. 1)
float2 blocks(float h, float z, float id, float px)
{
	float inv = StrataParams.x * (0.22 + 0.25 * hash11(id + 57.0));	// blocks ~2-4 beds long
	float bx = (h + z * (hash11(id + 3.0) - 0.5) * 1.4) * inv + hash11(id + 31.0) * 5.0;
	float bid = floor(bx);
	float bt = bx - bid;
	float jw = clamp(px * inv * 2.0, 0.03, 0.5);	// at least ~2 pixels wide
	float joint = smoothstep(0.0, jw, bt) * smoothstep(0.0, jw, 1.0 - bt);
	joint = lerp(1.0, joint, step(0.5, hash12(float2(bid, id + 9.0))));	// only some joints are open
	return float2(hash12(float2(bid, id)) - 0.5, joint);
}

SlopeResult TerrainSlope(float3 world, float3 ns, float2 f)
{
	SlopeResult r;
	float slope = 1.0 - saturate(ns.z);
	r.weight = smoothstep(SlopeParams.y, SlopeParams.z, slope) * SlopeParams.x;

	float3 dpdx = ddx(world);
	float3 dpdy = ddy(world);
	float px = max(length(dpdx), length(dpdy));

	// Beds wander: low frequency warp on world xy (continuous everywhere, independent of the face orientation).
	float warp = (vnoise(world.xy * 0.011) - 0.5) * 14.0 + (vnoise(world.xy * 0.043 + 5.3) - 0.5) * 2.0;
	float zb = (world.z + warp) * StrataParams.x;
	float4 s1 = strata(zb, world.xy);
	float4 s2 = strata(zb * 0.37 + 0.5, world.xy + 71.0);
	// Beds thinner than ~3 pixels fade out instead of shimmering.
	float bedPx = 1.0 / max(StrataParams.x * px, 1e-4);
	float bedFade = saturate((bedPx - 3.0) / 5.0);

	// Grain on the two vertical face planes.
	float2 w = abs(ns.xy);
	w = w * w * w * w;
	w /= max(w.x + w.y, 1e-5);
	// Elongated along the beds (sedimentary rock breaks along its layers).
	const float2 aniso = float2(0.55, 1.6);
	float gA = fbm3(world.yz * aniso * StrataParams.y, px);
	float gB = fbm3(world.xz * aniso * StrataParams.y, px);
	float grain = gA * w.x + gB * w.y;
	float2 bA = blocks(world.y, world.z, s1.w, px);
	float2 bB = blocks(world.x, world.z, s1.w, px);
	float2 blk = bA * w.x + bB * w.y;

	// Outward height field (world units) and its screen-space gradient -> bumped normal.
	float H = StrataParams.z * (bedFade * (s1.x + 0.8 * s2.x + 0.35 * blk.x - 0.1 * (1.0 - blk.y)) + 0.5 * grain);
	float dhx = ddx(H);
	float dhy = ddy(H);
	float3 r1 = cross(dpdy, ns);
	float3 r2 = cross(ns, dpdx);
	float det = dot(dpdx, r1);
	float3 surfGrad = (det < 0.0 ? -1.0 : 1.0) * (dhx * r1 + dhy * r2);
	float3 nb = normalize(abs(det) * ns - surfGrad);
	r.normal = normalize(lerp(ns, nb, r.weight));

	// Colour: bed tones, recessed bed bottoms a little darker, grain.
	float bedTone = lerp(1.0, s1.y * lerp(1.0, s2.y, 0.6), bedFade);
	float crease = lerp(1.0, lerp(0.78, 1.0, s1.z), bedFade);
	float blockTone = lerp(1.0, lerp(0.9, 1.0, blk.y) * (1.0 + 0.14 * blk.x), bedFade);
	float3 tone = bedTone * crease * blockTone * (1.0 + 0.6 * grain);
	r.tone = lerp(float3(1.0, 1.0, 1.0), tone, r.weight);

	// Curvature: divergence of the normal field, one height-map texel either side of the pixel.
	float2 uvC = (f + 0.5) * NormalParams.zw;
	float3 nE = tex2Dlod(NormalMap, float4(uvC + float2(NormalParams.z, 0.0), 0.0, 0.0)).rgb;
	float3 nW = tex2Dlod(NormalMap, float4(uvC - float2(NormalParams.z, 0.0), 0.0, 0.0)).rgb;
	float3 nN = tex2Dlod(NormalMap, float4(uvC + float2(0.0, NormalParams.w), 0.0, 0.0)).rgb;
	float3 nS = tex2Dlod(NormalMap, float4(uvC - float2(0.0, NormalParams.w), 0.0, 0.0)).rgb;
	// encoded as n*0.5+0.5: differences are half the normal difference; 2 texels apart
	float div = (nE.x - nW.x) + (nN.y - nS.y);
	float k = clamp(div * SlopeParams.w, -0.4, 0.25);
	r.curvature = float3(1.0, 1.0, 1.0) * (1.0 + k);
	return r;
}

// Rock colour: the atlas colour with its stretched streaks partly flattened, times the rock tone.
float3 RockAlbedo(float3 albedo, float lum, SlopeResult r)
{
	// Pull the luminance of steep pixels towards a gentle curve of itself: dark streaks lift, bright streaks drop,
	// the local hue stays.
	float target = 0.5 * (lum + sqrt(max(lum, 0.0)) * 0.55);
	float flatten = StrataParams.w * r.weight;
	float3 a = albedo * lerp(1.0, target / max(lum, 0.02), flatten);
	// GeneralsX @bugfix dhaap 29/12/2026 some stock cliff tiles lean to violet (green the lowest channel); in our brighter light that
	// showed: rock is brought to neutral grey-brown, everything else keeps its hue
	a.g = max(a.g, lerp(a.g, min(a.r, a.b), 0.85 * r.weight));
	return a * r.tone;
}
