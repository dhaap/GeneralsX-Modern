// GeneralsX @feature dhaap 28/12/2026 ModernParticleCannon: the orbital beam as a volume (W3DParticleCannonFX).
// Inside the scene over the particles, a quad around the beam, blended (ONE, ONE); alpha feeds the bloom mask.
// The beam is a vertical column of glowing gas: a narrow blinding core, and round it a turbulent sheath marched along the view
// ray. Filaments wind round the axis at different depths and stream along it, brighter knots of energy run through faster.
// Everything is cut by the scene depth, so buildings and hills stand in front of it.
//
// s0 camera depth (point), s1 tileable noise (r fbm, g finer fbm, b ridges, a cracks)
#include "SceneAOCommon.hlsli"

sampler2D DepthTex : register(s0);
sampler2D NoiseTex : register(s1);
float4 Recon  : register(c0);
float4 Params : register(c1);	// zfar, seed, core gain, sheath gain
float4 CamX   : register(c2);
float4 CamY   : register(c3);
float4 CamZ   : register(c4);
float4 Foot   : register(c5);	// xyz = lower end of the axis, w = sheath radius
float4 ColA   : register(c6);	// inner sheath colour, w = core radius
float4 ColB   : register(c7);	// outer sheath colour, w = height of the falling front (< -100: it has landed)
float4 Flow   : register(c8);	// phases 0..1: filaments, knots, twist, slow swirl
float4 Touch  : register(c9);	// xyz = where it hits something, w = glare there
float4 Misc   : register(c10);	// x = halo gain, y = glare radius, z = how much it opens out at the foot, w = reach of the halo (the quad ends there)

float4 Noise(float2 p)
{
	return tex2Dlod(NoiseTex, float4(p, 0.0, 0.0));
}

#define STEPS 10

float4 main(float2 uv : TEXCOORD0) : COLOR
{
	float s = SceneDepthAt(DepthTex, uv);
	float3 Pv = float3(uv.x * Recon.x + Recon.y, uv.y * Recon.z + Recon.w, -1.0);
	float3 dir = float3(dot(CamX.xyz, Pv), dot(CamY.xyz, Pv), dot(CamZ.xyz, Pv));
	float len = length(Pv);
	dir /= len;
	float3 cam = float3(CamX.w, CamY.w, CamZ.w);
	float tMax = min(s, 1.0) * Params.x * len + (s > 0.9999 ? 1e5 : 0.0);

	float2 oc = cam.xy - Foot.xy;
	float A = max(dot(dir.xy, dir.xy), 1e-3);
	float tc = -dot(oc, dir.xy) / A;
	float dmin = length(oc + dir.xy * tc);
	float zc = cam.z + dir.z * tc - Foot.z;
	float R0 = Foot.w;
	float3 col = float3(0.0, 0.0, 0.0);
	float mask = 0.0;

	// the front comes down first; above it the beam is brightest
	float front = smoothstep(ColB.w - 4.0, ColB.w + 26.0, zc);
	front *= 1.0 + 2.5 * exp(-max(zc - ColB.w, 0.0) / 70.0) * step(-100.0, ColB.w);

	[branch] if (tc > 0.0)
	{
		float open = 1.0 + Misc.z * exp(-max(zc, 0.0) / 9.0);
		float knot = Noise(float2(Params.y, zc * 0.0021 + Flow.y)).r;
		float slow = Noise(float2(Params.y + 0.31, zc * 0.0052 + Flow.x)).g;
		float energy = 0.62 + 1.1 * smoothstep(0.42, 0.72, knot);
		float R = R0 * open * (0.80 + 0.42 * slow);
		float Rm = R * 1.55;
		float hl = sqrt(max(Rm * Rm - dmin * dmin, 0.0) / A);
		float3 sum = float3(0.0, 0.0, 0.0);
		[branch] if (hl > 0.0 && tc - hl < tMax)
		{
			float dt = 2.0 * hl / STEPS;
			[loop] for (int i = 0; i < STEPS; ++i)
			{
				float t = tc - hl + (i + 0.5) * dt;
				float3 p = cam + dir * t - Foot.xyz;
				float r = length(p.xy) / R;
				float th = atan2(p.y, p.x) * 0.1591549;
				float wind = p.z * 0.0024 + Flow.z;
				float4 n = Noise(float2(th + wind, p.z * 0.0052 + Flow.x));
				float4 f = Noise(float2(th * 2.0 - 1.7 * wind + n.r * 0.22, p.z * 0.0095 + Flow.x * 2.0 + 0.4 * r));
				float at = 0.30 + 0.52 * n.r;
				float shell = (r - at) / 0.20;
				float thread = f.b * f.b * f.b * exp(-shell * shell);
				float body = exp(-r * r * 9.0) * (0.25 + 1.0 * f.g * f.g);
				float veil = exp(-r * r * 2.2) * (0.35 + 1.1 * n.g * n.g);
				float3 c = ColA.rgb * (body * 0.34 + thread * 2.9) + ColB.rgb * (veil * 0.27 + thread * 2.0);
				float seen = saturate((tMax - t) * 0.35) * smoothstep(-1.0, 2.0, p.z);
				sum += c * seen;
			}
			sum *= dt * sqrt(A) / R;
		}
		col += sum * energy * front * Params.w;

		// core: thinner than a tenth of the beam, never quite steady
		float rc = ColA.w * (0.82 + 0.42 * Noise(float2(Params.y + 0.63, zc * 0.011 + Flow.y * 2.0)).g) * (1.0 + 0.5 * (open - 1.0));
		float q = dmin / max(rc, 0.05);
		float hot = exp(-q * q) + 0.10 * exp(-q * 0.8);
		float see = saturate((tMax - tc) * 0.25 + 0.5) * smoothstep(-3.0, 1.0, zc);
		col += lerp(ColA.rgb, float3(0.80, 0.93, 1.1), saturate(exp(-q * q * 0.8) + 0.05)) * (hot * (0.75 + 0.35 * energy) * see * front * Params.z);

		// light scattered in the air round it
		float halo = exp(-dmin / (R0 * 1.5)) * 0.65 + exp(-dmin / (R0 * 4.5)) * 0.22;
		float edge = saturate(1.0 - dmin / Misc.w);
		halo *= edge * edge;
		col += ColB.rgb * (halo * Misc.x * saturate((tMax - tc) * 0.03 + 0.6) * front * smoothstep(-30.0, 10.0, zc));
		mask = saturate(hot * see * front * Params.z * 0.13) + 0.035 * saturate(dot(sum, float3(0.33, 0.33, 0.33)) * front * Params.w);
	}

	// glare where it touches
	float3 toC = Touch.xyz - cam;
	float tq = clamp(dot(toC, dir), 0.0, tMax);
	float dC = length(toC - dir * tq) / max(Misc.y, 0.1);
	float glare = Touch.w * (2.5 / pow(1.0 + dC * dC, 2.0) + 0.16 * exp(-dC * 0.55));
	glare *= saturate(1.6 - 1.6 * length(toC - dir * tq) / Misc.w);
	col += lerp(ColA.rgb, float3(0.9, 0.97, 1.05), saturate(1.1 - dC * 0.5)) * glare;
	// incandescent gas and dust round it
	float warm = Touch.w * Misc.x * (0.55 / (1.0 + dC * dC * 0.55)) * saturate(1.3 - 1.6 * length(toC - dir * tq) / Misc.w);
	col += float3(1.0, 0.55, 0.26) * warm * step(0.01, Misc.z);
	mask += saturate(glare * 0.14);
	// little bloom: the glow is in the volume already, a wide blur would fill the gaps between the filaments
	return float4(min(col * float3(0.62, 0.66, 0.85), 6.0), saturate(mask) * 0.34);
}
