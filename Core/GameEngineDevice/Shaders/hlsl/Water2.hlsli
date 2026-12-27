// GeneralsX @feature dhaap 09/12/2026 ModernWater2: refraction, caustics, shore foam bands and wakes for map water
// (WaterSM3PS family, depth path only: needs ModernWaterDepth's s6 / c30-c38 and ModernSSR's opaque scene copy s4).
// c71.x = 0 keeps WaterSM3PS unchanged.
//
//   refraction  the opaque scene copy (terrain / objects under the water, taken before water is drawn) is read at the
//               water pixel offset by the wave slope x water thickness (perspective scaled), slightly absorbed, and put
//               UNDER the water body as an extra layer whose coverage ramps in from the waterline (seamless at t = 0).
//               Offsets that land on something in front of the water fall back to the straight lookup.
//   caustics    procedural (iterated trigonometric warp, Hoskins style) on the bottom position reconstructed from the
//               camera depth; times sun colour x sun shadow, fading in over the first half unit and out with depth.
//   foam bands  bands parallel to the depth contour that travel shoreward and dissolve, a sharp front with a soft lacy
//               tail, broken up by two drifting noise octaves, slowly breathing.
//   wakes       up to 32 world-space points (CPU: behind moving boats / amphibious units, splash rings where units enter
//               the water): each is an expanding ring wave packet (the rings of a moving source form a Kelvin-like V)
//               plus a short-lived noise-broken foam patch.
//
// Registers (W3DWater.cpp setModernWater2):
//   c71  x = on (0|1), y = refraction strength (uv x view depth per unit of slope x thickness), z = refraction ramp
//        (thickness for full coverage), w = time (seconds)
//   c72  x = caustic strength, y = caustic cells per world unit, z = caustic depth falloff (per unit), w = caustic speed
//   c73  x = foam band strength, y = foam band outer thickness, z = bands across the band zone, w = band speed (bands/s)
//   c74  x = wake point count, y = ring speed (units/s), z = ring wave number (rad/unit), w = ring slope amplitude
//   c75  x = wake foam strength, y = foam radius at birth, z = foam radius growth (units/s), w = foam fade (1/s)
//   c76-c107 wake points: x, y (world), z = age (s), w = strength (0..2)

float4 W2On     : register(c71);
float4 W2Caust  : register(c72);
float4 W2Foam   : register(c73);
float4 W2Wake   : register(c74);
float4 W2WakeF  : register(c75);
float4 W2Pts[32] : register(c76);

// Ring waves of all wake points: slope (xy) and foam coverage (z).
float3 Water2Wakes(float2 xy)
{
	float2 s = float2(0.0, 0.0);
	float foam = 0.0;
	int count = (int)W2Wake.x;
	[loop] for (int k = 0; k < count; ++k)
	{
		float4 p = W2Pts[k];
		float2 d = xy - p.xy;
		float r = length(d);
		float age = p.z;
		float R = age * W2Wake.y;
		float x = r - R;
		float width = (6.2832 / W2Wake.z) * (0.45 + 0.4 * age);	// packet widens with age, in wave lengths
		float packet = exp(-(x * x) / (width * width));
		float amp = p.w * W2Wake.w * exp(-age * 0.8) / (1.0 + R * 0.015);
		s += d / max(r, 0.05) * (amp * packet * sin(x * W2Wake.z));
		float fr = W2WakeF.y + age * W2WakeF.z;
		foam += p.w * exp(-age * W2WakeF.w) * (1.0 - smoothstep(fr * 0.35, fr, r));
	}
	return float3(s, saturate(foam));
}

// Caustic brightness 0..~1 at a bottom position (tileable, period 1 / W2Caust.y world units).
float Water2Caustic(float2 xy, float time)
{
	const float TAU = 6.2831853;
	float2 p = frac(xy * W2Caust.y) * TAU - 250.0;
	float2 i = p;
	float c = 1.0;
	const float inten = 0.005;
	[unroll] for (int n = 0; n < 4; ++n)
	{
		float t = time * W2Caust.w * (1.0 - (3.5 / float(n + 1)));
		i = p + float2(cos(t - i.x) + sin(t + i.y), sin(t - i.y) + cos(t + i.x));
		c += 1.0 / length(float2(p.x / (sin(i.x + t) / inten), p.y / (cos(i.y + t) / inten)));
	}
	c /= 4.0;
	c = 1.17 - pow(abs(c), 1.4);
	return pow(abs(c), 8.0);
}

// Refracted bottom (opaque scene copy): rgb + coverage of the layer that goes under the finished (fogged) water colour
// (Water2Under). slope = full wave slope, w = water view depth.
float4 Water2Refract(float4 screen, float3 worldPos, float3 eye, float2 slope, float t,
	float3 sunCol, float3 sunDir)
{
	float w = max(screen.z, 1.0);
	float2 ndc = screen.xy / w;
	float2 uv0 = ndc * WaterDepthMap.xy + WaterDepthMap.zw;
	float ramp = saturate(t / W2On.z);
	float2 uv = uv0 + slope * (W2On.y * min(t, 6.0) / w);
	// something in front of the water at the offset lookup (a hull, a bank): take the straight lookup
	float sd = tex2Dlod(WaterSceneDepth, float4(uv, 0.0, 0.0)).r * WaterDepthOn.y;
	if (sd < w)
		uv = uv0;
	float3 bottom = tex2Dlod(WaterOpaqueScene, float4(saturate(uv), 0.0, 0.0)).rgb;

	// caustics on the bottom under the straight lookup
	float sun = dot(sunCol, float3(0.3, 0.5, 0.2));
	float causticFade = saturate(t * 2.0) * exp(-t * W2Caust.z);
	[branch] if (W2Caust.x > 0.0 && sun > 0.02 && causticFade > 0.02)
	{
		float sceneLin = tex2Dlod(WaterSceneDepth, float4(uv0, 0.0, 0.0)).r * WaterDepthOn.y;
		float3 bpos = eye + (worldPos - eye) * (sceneLin / w);
		// light enters through the waves: shift the pattern with the slope a little and along the sun direction
		float2 cxy = bpos.xy - sunDir.xy / max(sunDir.z, 0.3) * t + slope * 6.0;
		float ca = Water2Caustic(cxy, W2On.w);
		float vis = 1.0;
#ifdef SUN_SHADOWS
		vis = saturate((SunShadow(bpos, float3(0.0, 0.0, 1.0)) - 0.1) / 0.9);
#endif
		bottom *= 1.0 + W2Caust.x * ca * causticFade * vis * sunCol;
	}
	// light absorption on the way through the water (the water body above adds the rest)
	bottom *= exp(-min(t, 6.0) * WaterAbsorb.rgb * 0.1);

	return float4(bottom, ramp);
}

// Layer under the water: the refracted bottom covers what the straight blend would show (the copy already has its fog).
void Water2Under(inout float3 c, inout float alpha, float4 bottom)
{
	float a = bottom.a * (1.0 - alpha);
	float na = alpha + a;
	c = (c * alpha + bottom.rgb * a) / max(na, 1e-4);
	alpha = na;
}

// Shore foam bands along the depth contour (coverage 0..1).
float Water2ShoreFoam(float t, float2 xy, float time)
{
	float outer = W2Foam.y;
	float x = t / outer;
	float env = smoothstep(0.02, 0.12, x) * (1.0 - smoothstep(0.45, 1.0, x));
	if (env <= 0.0)
		return 0.0;
	float n1 = tex2D(NoiseTex, xy * (1.0 / 90.0) + float2(time * 0.004, time * 0.003)).r;
	float n2 = tex2D(NoiseTex, xy * (1.0 / 13.0) - float2(time * 0.011, time * 0.017)).r;
	float n3 = tex2D(NoiseTex, xy * (1.0 / 5.3) + float2(time * 0.023, -time * 0.019)).r;
	// bands move shoreward (phase rises seaward, time pulls it in), front sharp, lacy tail behind it
	float ph = x * W2Foam.z + time * W2Foam.w + n1 * 1.6;
	float f = frac(ph);
	float band = smoothstep(0.0, 0.06, f) * pow(1.0 - f, 2.5);
	// each band dissolves as it reaches the shore; slow breathing of the whole zone
	band *= 0.35 + 0.65 * smoothstep(0.05, 0.5, x);
	float breathe = 0.75 + 0.25 * sin(time * 0.7 + n1 * 5.0);
	float lace = smoothstep(0.55 - band * 0.5, 0.8 - band * 0.4, n2 * 0.65 + n3 * 0.35);
	return saturate(band * lace * env * breathe * W2Foam.x * 2.0);
}
