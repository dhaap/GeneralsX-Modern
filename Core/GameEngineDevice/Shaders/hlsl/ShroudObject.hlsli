// GeneralsX @bugfix dhaap 24/12/2026 the shroud pass of ShroudModernPS for one object, evaluated in its material shader.
// The separate pass needs the exact depth of a fixed function base pass, so every object that got it (at the edge of the fog of war,
// while a place is revealed, as a fogged copy) lost its modern material: char and soot, per-pixel light, impact marks. Ruins of pale houses
// stood out bright on dark ground. Same maths and constants as ShroudModernPS.ps_3_0.hlsl: keep the two in step.
//   c160 x = on (0 = the old path), y/z = 1 / (cell size * texture size)
//   c161 xy = offset of the world position, zw = shroud texture size
//   c162 x = time, y = erosion, z = edge softness, w = smoke contrast
//   c163 shrouded, fogged, clear level;  c164 smoke colour (encoded)
sampler2D ObjShroudTex : register(s5);
float4 ObjShroud[5]    : register(c160);

float OSHash(float2 p)
{
	p = frac(p * float2(0.1031, 0.1030));
	p += dot(p, p.yx + 33.33);
	return frac((p.x + p.y) * p.x);
}

float OSNoise(float2 p)
{
	float2 i = floor(p), f = frac(p);
	float2 u = f * f * (3.0 - 2.0 * f);
	return lerp(lerp(OSHash(i), OSHash(i + float2(1.0, 0.0)), u.x), lerp(OSHash(i + float2(0.0, 1.0)), OSHash(i + float2(1.0, 1.0)), u.x), u.y);
}

float OSLevel(float2 uv)
{
	float3 c = tex2Dlod(ObjShroudTex, float4(uv, 0.0, 0.0)).rgb;
	return max(c.r, max(c.g, c.b));
}

// rgb = smoke to add, a = scene multiplier; clearness: 0 in the fog of war .. 1 clear (the moving cloud shade is taken out of the
// sunlight where the ground does not show it either)
float4 ObjectShroud(float3 P, out float clearness)
{
	float2 uv = (P.xy + ObjShroud[1].xy) * ObjShroud[0].yz;
	float2 texel = 1.0 / ObjShroud[1].zw;
	float2 cell = uv * ObjShroud[1].zw;
	float time = ObjShroud[2].x, amount = ObjShroud[2].y, w = ObjShroud[2].z;
	float3 lv = ObjShroud[3].xyz;
	float L = 0.25 * (OSLevel(uv + texel * float2( 0.40,  0.15)) + OSLevel(uv + texel * float2(-0.15,  0.40)) +
	                  OSLevel(uv + texel * float2(-0.40, -0.15)) + OSLevel(uv + texel * float2( 0.15, -0.40)));
	float t1 = saturate((L - lv.x) / max(lv.y - lv.x, 1e-3));
	float t2 = saturate((L - lv.y) / max(lv.z - lv.y, 1e-3));
	float n = OSNoise(cell * 0.70 + float2(time * 0.045, time * 0.030)) * 0.70 + OSNoise(cell * 2.10 - float2(time * 0.070, -time * 0.055)) * 0.30;
	float thr = clamp(0.5 + (n - 0.5) * 0.7 * amount, w + 0.02, 0.98 - w);
	float e1 = smoothstep(thr - w, thr + w, t1);
	float thr2 = clamp(0.5 + (frac(n + 0.37) - 0.5) * 0.4 * amount, w + 0.02, 0.98 - w);
	float e2 = smoothstep(thr2 - w, thr2 + w, t2);
	float mult = lerp(lerp(lv.x, lv.y, e1), lv.z, e2);
	float cloud = OSNoise(cell * 0.32 + float2(time * 0.018, time * 0.011)) * 0.6 + OSNoise(cell * 0.95 - float2(time * 0.026, time * 0.034)) * 0.4;
	float3 smoke = ObjShroud[4].rgb * (1.0 + (cloud - 0.5) * 2.0 * ObjShroud[2].w);
	clearness = e2;
	return float4(smoke * ((1.0 - e1) * (1.0 + 1.2 * e1)), mult);
}
