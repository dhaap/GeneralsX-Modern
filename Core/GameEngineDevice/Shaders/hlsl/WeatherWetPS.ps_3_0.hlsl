// GeneralsX @feature dhaap 10/12/2026 ModernWeather: wet surfaces and puddles while it rains (W3DWeather).
// Runs in the scene at the AO split, after the opaque copy / metal SSR / SSGI and before water, translucent meshes and
// particles, blended onto the scene target (ONE, SRCALPHA): out = scene x a + rgb, with
//   a   = wet darkening x (1 - reflection weight)
//   rgb = reflection weight x reflection colour
// i.e. lerp(darkened surface, reflection, weight) in the scene's stored encoding.
// - wet darkening on terrain and meshes, stronger on up-facing surfaces (water soaks the top)
// - puddles on flat terrain from world-space noise (they grow with the wetness), with expanding rain ripples that bend
//   the reflection normal; the reflected ray is marched through the camera depth prepass like the metal SSR, misses
//   take the environment cube (or a fallback sky colour)
// - a faint blurry sky sheen on the rest of the wet ground
// Pixels without a valid G-buffer texel (sky, water drawn later, fixed function) are clipped.
//
// s0 = camera depth (point), s1 = opaque scene copy (linear), s2 = G-buffer (point), s3 = environment cube (linear, mips)
// c0 = reconstruction, c1 = (zfar, ray length (world), thickness (world), max ray length in uv)
// c2 = (1/width, 1/height, HDR scene encoding (0|1), debug)
// c3 = (wetness 0..1, rain intensity 0..1, time (s), env cube valid (0|1))
// c4-c6 = camera -> world rows (xyz rotation, w translation), c7 = G-buffer params
// c8 = (fallback sky colour rgb, puddle amount), c9 = (darkening, puddle reflectance, ripple strength, puddle scale (world))
// c10-c12 = fog of war (ShroudView.hlsli, s4), c13 = (splash strength, splash cell (world), splashes per cell and second, 0)
// GeneralsX @feature dhaap 11/12/2026 E6 splashes: short-lived drop splashes (a bright fleck that opens into a small
// crown ring) on up-facing wet surfaces, density by the rain intensity.
#include "SceneAOCommon.hlsli"
#include "EnvCommon.hlsli"
#include "ShroudView.hlsli"

sampler2D DepthTex : register(s0);
sampler2D SceneTex : register(s1);
sampler2D GBufTex  : register(s2);
samplerCUBE EnvTex : register(s3);
sampler2D ShroudTex : register(s4);
float4 Recon  : register(c0);
float4 Params : register(c1);
float4 Size   : register(c2);
float4 Wet    : register(c3);
float4 GCamX  : register(c4);
float4 GCamY  : register(c5);
float4 GCamZ  : register(c6);
float4 GBufParams : register(c7);
float4 SkyCol : register(c8);
float4 Tune   : register(c9);
float4 Splash : register(c13);

#define SSR_STEPS 16

float Hash21(float2 p)
{
	p = frac(p * float2(123.34, 456.21));
	p += dot(p, p + 45.32);
	return frac(p.x * p.y);
}

float ValueNoise(float2 p)
{
	float2 i = floor(p);
	float2 f = frac(p);
	f = f * f * (3.0 - 2.0 * f);
	float a = Hash21(i);
	float b = Hash21(i + float2(1.0, 0.0));
	float c = Hash21(i + float2(0.0, 1.0));
	float d = Hash21(i + float2(1.0, 1.0));
	return lerp(lerp(a, b, f.x), lerp(c, d, f.x), f.y);
}

// Drop splashes: one per world cell and cycle (a share of the cells, by the rain intensity); visible for the first 22 % of
// the cycle: a fleck at the impact point that fades while a thin crown ring opens around it. Returns 0..1 coverage.
float SplashLayer(float2 p, float t, float density, float2 seed)
{
	float2 cell = floor(p);
	float2 f = frac(p);
	float cyc = t + Hash21(cell + seed);
	float a = frac(cyc) / 0.22;
	float alive = step(Hash21(cell + floor(cyc) * 5.17 + seed), density) * step(a, 1.0);
	float2 o = 0.2 + 0.6 * float2(Hash21(cell + 2.3 + floor(cyc)), Hash21(cell + 6.9 + floor(cyc)));
	float d = length(f - o);
	float size = 0.65 + 0.7 * Hash21(cell + 4.4 + floor(cyc));	// drops differ in size
	float fade = (1.0 - a) * (1.0 - 0.4 * a);
	float r = (0.06 + 0.26 * a) * size;
	float ring = (1.0 - smoothstep(0.015, 0.06, abs(d - r))) * fade * 0.7;
	float fleck = (1.0 - smoothstep(0.025, 0.08 * size, d)) * fade * 0.9;
	return saturate(max(ring, fleck)) * alive;
}

// Rain ripples: one drop per world cell and cycle (a share of the cells, by the rain intensity), an expanding ring that
// fades as it grows. Returns the height gradient (xy) of the ripple field.
float2 RippleLayer(float2 p, float t, float density, float2 seed)
{
	float2 cell = floor(p);
	float2 f = frac(p);
	float ph = Hash21(cell + seed);
	float cyc = t * 0.9 + ph;
	float age = frac(cyc);
	float alive = step(Hash21(cell + floor(cyc) * 7.31 + seed), density);
	float2 o = 0.25 + 0.5 * float2(Hash21(cell + 3.7 + floor(cyc)), Hash21(cell + 9.1 + floor(cyc)));
	float2 v = f - o;
	float d = length(v);
	float r = age * 0.45;
	float x = (d - r) * 28.0;
	float env = saturate(1.0 - abs(x) * 0.35) * (1.0 - age) * alive;
	float slope = cos(x) * env;
	return (d > 1e-3) ? v / d * slope : float2(0.0, 0.0);
}

float4 main(float2 uv : TEXCOORD0) : COLOR
{
	float s = SceneDepthAt(DepthTex, uv);
	float4 g = tex2Dlod(GBufTex, float4(uv, 0.0, 0.0));
	float cls = (g.w > 2.0) ? g.w - 4.0 : g.w;	// units store class + 4 (ModernUnitReveal)
	bool valid = s < 0.9999 && GBufValid(g, s, GBufParams) && Wet.x > 0.003;
	clip(valid ? 1.0 : -1.0);

	float3 P = SceneViewPos(Recon, Params.x, uv, s);
	float d = -P.z;
	float3 Pw = float3(dot(GCamX.xyz, P) + GCamX.w, dot(GCamY.xyz, P) + GCamY.w, dot(GCamZ.xyz, P) + GCamZ.w);
	float3 Nw = GBufOctDecode(g.xy);
	float3 Vd = normalize(P);
	float3 Nv = GBufWorldToView(Nw, GCamX, GCamY, GCamZ);
	if (dot(Nv, Vd) > 0.0) { Nv = -Nv; Nw = -Nw; }
	float up = saturate(Nw.z);
	bool terrain = cls < 0.55;
	bool unit = g.w > 2.0;

	// ---- wet darkening ----
	float soak = Wet.x * (0.35 + 0.65 * up * up) * (terrain ? 1.0 : (unit ? 0.45 : 0.7));

	// ---- puddles: level terrain, world noise, grown by the wetness ----
	// GeneralsX @bugfix dhaap 26/12/2026 the slope raises the noise threshold instead of masking the result: a mask followed the
	// terrain triangles (angular grey patches, on dune sides up to 21 degrees). Water now ends at about 8 degrees, along the noise.
	float puddle = 0.0;
	float deep = 0.0;	// 0 at the water's edge, 1 where the bottom no longer shows
	if (terrain)
	{
		float2 q = Pw.xy / Tune.w;
		q += 0.35 * (float2(ValueNoise(q * 1.9 + 31.7), ValueNoise(q * 1.9 + 71.3)) - 0.5);
		float n = 0.60 * ValueNoise(q) + 0.27 * ValueNoise(q * 2.7 + 13.1) + 0.13 * ValueNoise(q * 7.3 + 5.7);
		float slope = min((1.0 - Nw.z) * 100.0, 3.0);	// 1 = 8 degrees
		float th = 0.95 - 0.5 * Wet.x * SkyCol.w + 0.4 * slope;
		puddle = smoothstep(th, th + 0.05, n);
		deep = smoothstep(th, th + 0.22, n);
		// the ground around a puddle is soaked darker (a rim that fades out from the water's edge)
		soak = max(soak, Wet.x * smoothstep(th - 0.14, th, n));
	}

	float a = 1.0 - Tune.x * soak;

	// ---- ripples (puddles) ----
	float2 grad = RippleLayer(Pw.xy / 5.0, Wet.z, Wet.y * 0.8, float2(0.0, 0.0))
		+ RippleLayer(Pw.xy / 5.0 + 0.5, Wet.z * 1.13 + 0.37, Wet.y * 0.8, float2(17.0, 5.0));
	float3 Nr = normalize(float3(-grad * Tune.z * puddle, 1.0));
	float3 NrV = GBufWorldToView(Nr, GCamX, GCamY, GCamZ);

	// ---- reflection ----
	float cosV = saturate(dot(-Vd, puddle > 0.01 ? NrV : Nv));
	float fres = pow(1.0 - cosV, 5.0);
	float wPuddle = puddle * (Tune.y * (0.45 + 0.55 * deep) + (1.0 - Tune.y) * fres);
	float wSheen = Wet.x * up * up * (0.04 + 0.5 * fres) * (terrain ? 1.0 : 0.5);
	float w = saturate(max(wPuddle, wSheen));

	float3 R = reflect(Vd, puddle > 0.01 ? NrV : Nv);
	float3 Rw = float3(dot(GCamX.xyz, R), dot(GCamY.xyz, R), dot(GCamZ.xyz, R));
	float3 env = (Wet.w > 0.5) ? EnvCubeLod(EnvTex, EnvCubeDir(Rw), puddle > 0.01 ? 0.0 : 4.0).rgb : SkyCol.rgb;
	// GeneralsX @tweak dhaap 29/12/2026 an overcast sky is not one grey: brighter and darker clouds drift over the water (a flat tone read as paint)
	if (puddle > 0.01)
	{
		float2 cq = (Pw.xy + Rw.xy * 60.0) / 46.0 + Wet.z * float2(0.021, 0.013);
		float cloud = 0.62 * ValueNoise(cq) + 0.38 * ValueNoise(cq * 2.3 + 9.1);
		env *= lerp(0.45, 1.50, smoothstep(0.25, 0.78, cloud));
	}
	float3 refl = env;
	float conf = 0.0;
	[branch] if (puddle > 0.01)
	{
		float len = Params.y;
		float uvLen = len / d / abs(Recon.x);
		len *= (uvLen > Params.w) ? (Params.w / uvLen) : 1.0;
		float2 pix = uv / Size.xy;
		float jit = frac(dot(floor(pix), float2(0.0671, 0.00583)) * 52.9829);
		float3 P0 = P + Nv * (0.3 + 0.002 * d);
		float prevT = 0.0;
		float hitT = -1.0;
		[loop]
		for (int i = 0; i < SSR_STEPS; ++i)
		{
			float f = (i + jit) * (1.0 / SSR_STEPS);
			float t = len * f * (0.2 + 0.8 * f);
			float3 Q = P0 + R * t;
			float2 quv = SceneViewToUV(Recon, Q);
			if (any(quv < 0.0) || any(quv > 1.0) || Q.z > -1.0)
				break;
			float ss = SceneDepthAt(DepthTex, quv);
			float delta = -Q.z - ss * Params.x;
			if (ss < 0.9999 && delta > 0.0)
			{
				if (delta < Params.z + 0.15 * t)
					hitT = t;
				break;
			}
			prevT = t;
		}
		[branch] if (hitT > 0.0)
		{
			float lo = prevT, hi = hitT;
			[unroll]
			for (int j = 0; j < 4; ++j)
			{
				float mid = 0.5 * (lo + hi);
				float3 Q = P0 + R * mid;
				float ss = SceneDepthAt(DepthTex, SceneViewToUV(Recon, Q));
				if (-Q.z > ss * Params.x)
					hi = mid;
				else
					lo = mid;
			}
			float2 huv = SceneViewToUV(Recon, P0 + R * hi);
			float2 e = min(huv, 1.0 - huv);
			conf = saturate(min(e.x, e.y) * 12.0);
			float lr = hi / len;
			conf *= 1.0 - lr * lr;
			conf *= smoothstep(1.0, 4.0, hi);
			refl = lerp(env, tex2Dlod(SceneTex, float4(huv, 0.0, 0.0)).rgb, conf);
		}
	}

	// puddle water is darker underneath (the ground shows through less)
	a *= 1.0 - puddle * (0.30 + 0.40 * deep);
	float4 outc = float4(w * refl, a * (1.0 - w));

	// ---- drop splashes (up-facing surfaces; puddles already show ripples) ----
	float sp = 0.0;
	[branch] if (Splash.x > 0.0 && Wet.y > 0.02 && up > 0.6)
	{
		float2 q = Pw.xy / Splash.y;
		float t = Wet.z * Splash.z;
		sp = max(SplashLayer(q, t, Wet.y * 0.85, float2(3.0, 11.0)), SplashLayer(q + 0.5, t * 1.07 + 0.41, Wet.y * 0.85, float2(23.0, 7.0)));
		// fewer on grass (drops vanish into the blades): green-dominant scene colour
		float3 sc = tex2Dlod(SceneTex, float4(uv, 0.0, 0.0)).rgb;
		sp *= 1.0 - 0.6 * saturate((sc.g - max(sc.r, sc.b)) / max(sc.g, 1e-3) * 6.0);
		sp *= Splash.x * saturate((up - 0.6) * 4.0) * (1.0 - 0.3 * puddle);
		// brighter than the wet ground around it (thin water film catching the sky); stronger on dark ground
		float3 spCol = max(env, SkyCol.rgb) * 1.55 + 0.04;
		outc.rgb = outc.rgb * (1.0 - sp) + spCol * sp;
		outc.a *= 1.0 - sp;
	}
	// the reflections and splashes are added after the shroud pass: none over unexplored ground, dimmed in the fog of war
	float seen = ShroudLevelAt(ShroudTex, P);
	outc.rgb *= seen;
	outc.a = lerp(1.0, outc.a, saturate(seen * max(ShroudP.y, 1.0)));	// nor their dark shapes
	// debug: 1 = wetness (R) / puddle / reflection weight over black
	if (Size.w > 0.5)
		outc = float4(soak, puddle, w, 0.0);
	return outc;
}
