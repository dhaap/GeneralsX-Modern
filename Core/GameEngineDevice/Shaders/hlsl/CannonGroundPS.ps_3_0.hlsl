// GeneralsX @feature dhaap 28/12/2026 ModernParticleCannon: what the orbital beam does to the ground (W3DParticleCannonFX).
// Screen-space pass inside the scene, after the opaque world and the water and under the particles; a quad around the
// strike, blended (ONE, SRCALPHA): out = rgb + scene x a.
// - furrow: s4 holds the heat (r) and the burn (g) the beam left on the ground, updated on the CPU. Molten ground glows by its
//   temperature (white, yellow, orange, dull red), a crust of darker plates closes over it while it cools, black glass stays
// - strike light: the beam lights terrain, buildings and units by their normals, with shadows marched through the depth
// - what stands in the beam is white hot where it is touched
//
// s0 camera depth (point), s1 opaque scene copy (point), s2 G-buffer (point), s3 terrain height (A = height byte),
// s4 furrow (linear), s5 tileable noise (r fbm, g finer fbm, b ridges, a cracks)
#include "SceneAOCommon.hlsli"
#include "HDRCommon.hlsli"

sampler2D DepthTex  : register(s0);
sampler2D OpaqueTex : register(s1);
sampler2D GBufTex   : register(s2);
sampler2D TerrTex   : register(s3);
sampler2D TrailTex  : register(s4);
sampler2D NoiseTex  : register(s5);
float4 Recon   : register(c0);
float4 Params  : register(c1);	// zfar, HDR scene, opaque copy valid, height byte -> world
float4 CamX    : register(c2);
float4 CamY    : register(c3);
float4 CamZ    : register(c4);
float4 TerrUV  : register(c5);	// world xy -> terrain texture uv (x = 0: none)
float4 Trail   : register(c6);	// world xy of the furrow map's corner, 1 / its size, on
float4 Contact : register(c7);	// xyz = where the beam touches, w = reach of its light (0 = none)
float4 Light   : register(c8);	// rgb = colour x intensity, w = radius of the white hot spot
float4 Level   : register(c9);	// x = 1 / light level of the map (scene colour -> albedo), y = seconds, z = 1 / furrow map texels, w = hot spot strength
float4 GBufParams : register(c10);
float4 ToSun   : register(c11);	// xyz, w = strength of its glint on the glass

float3 HeatColour(float t)
{
	float3 c = lerp(float3(0.0, 0.0, 0.0), float3(0.30, 0.022, 0.003), saturate((t - 0.06) / 0.18));
	c = lerp(c, float3(1.10, 0.26, 0.030), saturate((t - 0.24) / 0.20));
	c = lerp(c, float3(2.0, 0.90, 0.20), saturate((t - 0.44) / 0.24));
	c = lerp(c, float3(2.5, 1.85, 0.80), saturate((t - 0.68) / 0.27));
	return lerp(c, float3(2.55, 2.5, 2.5), saturate((t - 0.95) / 0.25));
}

// linear -> what the scene target stores (inverse of SceneToLinear)
float3 SceneEncode(float3 lin)
{
	float3 over = clamp(lin - 1.0, 0.0, SCENE_HDR_HEADROOM * 0.985);
	return LinearToSRGB(min(lin, 1.0)) - (1.055 / 2.4) * SCENE_HDR_HEADROOM * log(1.0 - over / SCENE_HDR_HEADROOM);
}

float4 main(float2 uv : TEXCOORD0) : COLOR
{
	float s = SceneDepthAt(DepthTex, uv);
	clip(0.9999 - s);
	float3 Pv = SceneViewPos(Recon, Params.x, uv, s);
	float3 P = float3(dot(CamX.xyz, Pv) + CamX.w, dot(CamY.xyz, Pv) + CamY.w, dot(CamZ.xyz, Pv) + CamZ.w);
	float3 fx = ddx(P);
	float3 fy = ddy(P);
	float4 g = tex2Dlod(GBufTex, float4(uv, 0.0, 0.0));
	float3 toCam = normalize(float3(CamX.w, CamY.w, CamZ.w) - P);
	float3 N = GBufValid(g, s, GBufParams) ? GBufOctDecode(g.xy) : normalize(cross(fx, fy) + float3(0.0, 0.0, 1e-5));
	if (dot(N, toCam) < 0.0)
		N = -N;

	float3 O = Params.z > 0.5 ? tex2Dlod(OpaqueTex, float4(uv, 0.0, 0.0)).rgb : float3(0.45, 0.43, 0.40);
	float3 lin = SceneToLinear(O);

	float3 burn = float3(1.0, 1.0, 1.0);
	float3 glow = float3(0.0, 0.0, 0.0);
	float gloss = 0.0;
	float n2gloss = 0.0;
	float2 slope = float2(0.0, 0.0);
	float2 tuv = (P.xy - Trail.xy) * Trail.z;
	float2 inside = step(0.0, tuv) * step(tuv, 1.0);
	float4 n1 = tex2Dgrad(NoiseTex, P.xy * (1.0 / 46.0), fx.xy * (1.0 / 46.0), fy.xy * (1.0 / 46.0));
	[branch] if (Trail.w > 0.5 && inside.x * inside.y > 0.5)
	{
		// ground beside the melt is lit by it
		float2 o = float2(11.0, 7.0) * Trail.z;
		float around = tex2Dlod(TrailTex, float4(tuv + o, 0.0, 0.0)).r + tex2Dlod(TrailTex, float4(tuv - o, 0.0, 0.0)).r
			+ tex2Dlod(TrailTex, float4(tuv + float2(o.y, -o.x), 0.0, 0.0)).r + tex2Dlod(TrailTex, float4(tuv + float2(-o.y, o.x), 0.0, 0.0)).r;
		float2 wuv = tuv + (float2(n1.g, n1.r) - 0.5) * 9.0 * Trail.z;	// the melt runs unevenly: the map is read a little off
		float2 t = tex2Dlod(TrailTex, float4(wuv, 0.0, 0.0)).rg;
		[branch] if (around + t.r + t.g > 0.004)
		{
		float above = 0.0;
		if (TerrUV.x > 0.0)
			above = P.z - tex2Dlod(TerrTex, float4(P.xy * TerrUV.xy + TerrUV.zw, 0.0, 0.0)).a * Params.w;
		// grass standing in it is charred with it; buildings and vehicles are not
		bool built = GBufValid(g, s, GBufParams) && g.w > 0.65;
		float flora = built ? 0.0 : 1.0 - smoothstep(4.0, 7.0, above);
		float ground = (1.0 - smoothstep(1.6, 3.2, above)) * smoothstep(0.35, 0.6, N.z);
		float4 n2 = tex2Dgrad(NoiseTex, P.yx * (1.0 / 17.0), fx.yx * (1.0 / 17.0), fy.yx * (1.0 / 17.0));
		float e = Level.z * 1.5;
		float gx = tex2Dlod(TrailTex, float4(wuv + float2(e, 0.0), 0.0, 0.0)).g - tex2Dlod(TrailTex, float4(wuv - float2(e, 0.0), 0.0, 0.0)).g;
		float gy = tex2Dlod(TrailTex, float4(wuv + float2(0.0, e), 0.0, 0.0)).g - tex2Dlod(TrailTex, float4(wuv - float2(0.0, e), 0.0, 0.0)).g;
		float heat = t.r * 1.3;		// stored / 1.3
		float dose = t.g;
		float m = smoothstep(0.08, 0.80, dose + (n2.g - 0.5) * 0.5 * (1.0 - dose) + (n1.r - 0.5) * 0.3 * (1.0 - dose)) * max(ground, flora);
		float core = smoothstep(0.62, 1.0, dose + (n2.r - 0.5) * 0.55 + (n1.g - 0.5) * 0.3) * max(ground, flora);
		float crackLine = smoothstep(0.62, 0.95, n2.a) * 0.8 + smoothstep(0.75, 1.0, n1.a) * 0.5;
		burn = lerp(float3(1.0, 1.0, 1.0), float3(0.22, 0.165, 0.125), m);
		burn = lerp(burn, float3(0.10, 0.088, 0.082) * (0.35 + 1.3 * n2.g * n2.g) * (1.0 - 0.75 * crackLine), core);
		slope = float2(gx, gy) * 1.3 * ground + (float2(n2.r, n1.g) - 0.5) * 0.8 * core;
		gloss = core;
		n2gloss = n2.r * n2.r;
		float crack = smoothstep(0.50, 0.85, 0.6 * n2.a + 0.55 * n1.a);
		float crust = smoothstep(0.98, 0.42, heat);
		float local = heat * (0.86 + 0.34 * n2.g) * (1.0 - crust * 0.45 * (1.0 - crack));
		glow = HeatColour(local) * ground * smoothstep(0.02, 0.10, heat);
		glow += lin * Level.x * float3(0.50, 0.13, 0.02) * around * around * 0.16;
		}
	}

	float3 lit = lin * burn;
	float3 albedo = min(lin * Level.x, 0.9) * burn;
	float3 Ns = normalize(N + float3(-slope, 0.0));
	if (gloss > 0.01)
	{
		// relief of the furrow under the sun, and the glint of the glass in it
		lit *= clamp((dot(Ns, ToSun.xyz) * 0.8 + 0.3) / (max(dot(N, ToSun.xyz), 0.1) * 0.8 + 0.3), 0.6, 1.5);
		float3 h = normalize(ToSun.xyz + toCam);
		lit += ToSun.w * gloss * (pow(saturate(dot(Ns, h)), 60.0) * 0.10 * n2gloss) * float3(1.0, 0.96, 0.9);
	}

	[branch] if (Contact.w > 0.0)
	{
		// the whole column shines: the farther off, the higher the part of it that lights the ground
		float3 C = Contact.xyz + float3(0.0, 0.0, clamp(length(P.xy - Contact.xy) * 0.6, 10.0, 80.0));
		float3 L = C - P;
		float d = length(L);
		L /= max(d, 0.01);
		// the lower beam lights too: for higher surfaces the light stands level with them
		float3 L2 = normalize(float3(Contact.xy - P.xy, 26.0));
		float w = saturate(1.0 - d / Contact.w);
		w = w * (2.0 - w);
		float fall = w * w / (1.0 + d * d * (1.0 / (62.0 * 62.0)));
		float ndl = saturate(dot(Ns, L)) * 0.75 + saturate(dot(Ns, L2)) * 0.55 + 0.05;
		float shade = 0.0;
		[branch] if (fall > 0.05)
		{
			float3 Lv = float3(dot(L, float3(CamX.x, CamY.x, CamZ.x)), dot(L, float3(CamX.y, CamY.y, CamZ.y)), dot(L, float3(CamX.z, CamY.z, CamZ.z)));
			float reach = min(d * 0.8, 70.0);
			[unroll] for (int k = 0; k < 6; ++k)
			{
				float f = (k + 0.7) / 6.0;
				float along = reach * f * f + 0.8;
				float3 Q = Pv + Lv * along;
				float qs = SceneDepthAt(DepthTex, SceneViewToUV(Recon, Q)) * Params.x;
				float behind = -Q.z - qs;
				float hit = smoothstep(0.35 + 0.02 * along, 1.6 + 0.05 * along, behind) * (1.0 - smoothstep(16.0, 26.0, behind));
				shade = max(shade, hit * (1.0 - 0.55 * f));
			}
		}
		lit += albedo * Light.rgb * (fall * ndl * (1.0 - 0.88 * shade));
		// touched by the beam itself: white hot, whatever it is
		float3 q = (P - Contact.xyz) * float3(1.0, 1.0, 0.55);
		float r = length(q) / max(Light.w, 0.1) * (0.75 + 0.5 * n1.r);
		glow += Level.w * (float3(2.5, 2.5, 2.55) * exp(-r * r * 1.45) + float3(1.5, 0.80, 0.30) * exp(-r * 1.15) * 0.9);
		// the melt and the hot gas over it light the near ground warm
		lit += albedo * float3(1.0, 0.50, 0.20) * (Level.w * Light.b * 0.75 * saturate(0.35 + 0.65 * dot(Ns, L)) * (1.0 - 0.6 * shade) / (1.0 + d * d * (1.0 / 700.0)) * w);
	}

	// nothing here: leave the pixel alone
	clip(dot(abs(lit - lin) + glow, float3(1.0, 1.0, 1.0)) - 0.0015);
	float3 total = lit + glow;
	float a = pow(dot(burn, float3(0.35, 0.45, 0.2)), 1.0 / 2.2);
	float3 add = SceneEncode(total) - SceneEncode(lin) * a;
	if (Params.y < 0.5)
		add = saturate(add);
	return float4(add, a);
}
