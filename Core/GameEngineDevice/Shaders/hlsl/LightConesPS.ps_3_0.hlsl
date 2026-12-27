// GeneralsX @feature dhaap 11/12/2026 ModernLightCones: volumetric headlight / searchlight cones (W3DLightCones).
// Post pass after the fog / sun shafts and before the rain streaks, on the linear scene, blended (ONE, SRCALPHA):
//   out = rgb + scene x a,  rgb = light scattered in the air along the view ray inside the cones,
//                           a   = 1 + light pool on the surface inside a cone (> 1 only on float targets; LDR clamps)
// Each cone: apex A, axis D, range L, radius r0 + h x tan at distance h along the axis. The air term marches the view
// ray through the cone's bounding sphere (8 midpoint samples), density soft-edged across the cone and fading along it.
//
// s0 = camera depth (point)
// c0 = reconstruction, c1 = (zfar, scatter density, pool gain, debug)
// c2-c4 = camera -> world rows (xyz rotation, w translation), c5 = (cone count, LDR pool add, 0, 0)
// c6 + 3i = (apex xyz, range), c7 + 3i = (axis xyz, tan half angle), c8 + 3i = (colour x intensity rgb, lamp radius r0)
#include "SceneAOCommon.hlsli"

sampler2D DepthTex : register(s0);
float4 Recon  : register(c0);
float4 Params : register(c1);
float4 CamX   : register(c2);
float4 CamY   : register(c3);
float4 CamZ   : register(c4);
float4 Misc   : register(c5);
float4 C[48]  : register(c6);

#define MAX_CONES 16
#define CONE_SAMPLES 8

// light density of a cone at world point P (0..~1): soft edge across, fading along the axis
float ConeDensity(float3 P, float4 a, float4 d, float r0)
{
	float3 v = P - a.xyz;
	float h = dot(v, d.xyz);
	if (h <= 0.0 || h >= a.w)
		return 0.0;
	float rp = length(v - d.xyz * h);
	float R = r0 + h * d.w;
	float across = 1.0 - smoothstep(0.35 * R, R, rp);
	float u = h / a.w;
	float along = (1.0 - u) * sqrt(1.0 - u) / (1.0 + 3.0 * u);	// bright near the lamp, gone at the range
	return across * along;
}

float3 ConeTerm(float3 cam, float3 dirW, float tMax, float jit, inout float pool, float3 S, bool surf, float4 a, float4 d, float4 c)
{
	if (c.x + c.y + c.z <= 0.0)
		return float3(0.0, 0.0, 0.0);
	// bounding sphere around the cone
	float3 ctr = a.xyz + d.xyz * (0.5 * a.w);
	float far = c.w + a.w * d.w;
	float rad = sqrt(0.25 * a.w * a.w + far * far);
	float3 oc = cam - ctr;
	float b = dot(oc, dirW);
	float q = dot(oc, oc) - rad * rad;
	float disc = b * b - q;
	if (disc <= 0.0)
		return float3(0.0, 0.0, 0.0);
	float sq = sqrt(disc);
	float t0 = max(-b - sq, 0.0);
	float t1 = min(-b + sq, tMax);
	float3 col = float3(0.0, 0.0, 0.0);
	if (surf)
		pool += ConeDensity(S, a, d, c.w) * dot(c.rgb, float3(0.3, 0.5, 0.2));
	if (t1 <= t0)
		return col;
	float ds = (t1 - t0) / CONE_SAMPLES;
	float sum = 0.0;
	[loop]
	for (int k = 0; k < CONE_SAMPLES; ++k)
		sum += ConeDensity(cam + dirW * (t0 + (k + jit) * ds), a, d, c.w);
	return c.rgb * (sum * ds * Params.y);
}

#define CONE(i) if (i < n) light += ConeTerm(cam, dirW, tMax, jit, pool, S, surf, C[3 * i], C[3 * i + 1], C[3 * i + 2]);

float4 main(float2 uv : TEXCOORD0) : COLOR
{
	float s = SceneDepthAt(DepthTex, uv);
	bool surf = s < 0.9999;
	float3 Pv = float3(uv.x * Recon.x + Recon.y, uv.y * Recon.z + Recon.w, -1.0);
	float3 dirV = float3(dot(CamX.xyz, Pv), dot(CamY.xyz, Pv), dot(CamZ.xyz, Pv));
	float rayLen = length(Pv);
	float3 dirW = dirV / rayLen;
	float3 cam = float3(CamX.w, CamY.w, CamZ.w);
	float sceneD = surf ? s * Params.x : Params.x;
	float tMax = sceneD * rayLen;
	float3 S = cam + dirV * sceneD;
	float jit = 0.5;	// midpoint samples: a per-pixel jitter showed as a dot pattern in stills (the density is smooth along the ray)
	int n = (int)(Misc.x + 0.5);

	float3 light = float3(0.0, 0.0, 0.0);
	float pool = 0.0;
	CONE(0) CONE(1) CONE(2) CONE(3) CONE(4) CONE(5) CONE(6) CONE(7)
	CONE(8) CONE(9) CONE(10) CONE(11) CONE(12) CONE(13) CONE(14) CONE(15)

	pool *= Params.z;
	float4 outc = float4(light + Misc.y * pool * float3(0.9, 0.85, 0.75), 1.0 + pool);
	if (Params.w > 0.5)
		outc = float4(light, 0.0);	// debug: the air term over black
	return outc;
}
