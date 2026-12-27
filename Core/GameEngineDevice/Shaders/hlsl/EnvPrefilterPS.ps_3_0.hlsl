// GeneralsX @feature dhaap 07/12/2026 ModernReflections: roughness prefilter of the environment cube. One draw per face and
// mip of the output cube; each texel integrates the captured cube (s0, linear, one level) over a GGX lobe around its
// direction (N = V = R assumption, Fibonacci-spiral importance samples, N.L weighted), in linear light (the capture is
// gamma-encoded: decoded with gamma 2, re-encoded after the sum). Roughness 0 copies the capture.
// c0-c2 = face major / u / v axes (cube space), c3 = (roughness (perceptual), ground gain, 0, 0)
#include "EnvCommon.hlsli"
samplerCUBE Src : register(s0);
float4 FaceMajor : register(c0);
float4 FaceU     : register(c1);
float4 FaceV     : register(c2);
float4 Params    : register(c3);

#define ENV_SAMPLES 48

float3 Fetch(float3 d)
{
	float3 c = EnvCubeLod(Src, d, 0.0).rgb;
	// captured ground / objects below the horizon get the ground gain (calibration against the old analytic ground colour)
	c *= lerp(Params.y, 1.0, saturate(d.z * 4.0 + 0.5));
	return c * c;
}

float4 main(float2 uv : TEXCOORD0) : COLOR
{
	float3 N = normalize(FaceMajor.xyz + (uv.x * 2.0 - 1.0) * FaceU.xyz + (uv.y * 2.0 - 1.0) * FaceV.xyz);
	float r = Params.x;
	[branch] if (r <= 0.0)
		return float4(sqrt(Fetch(N)), 1.0);
	float a = r * r;
	float a2 = a * a;
	float3 up = abs(N.z) < 0.999 ? float3(0.0, 0.0, 1.0) : float3(1.0, 0.0, 0.0);
	float3 T = normalize(cross(up, N));
	float3 B = cross(N, T);
	float3 sum = 0.0;
	float wsum = 0.0;
	[unroll]
	for (int i = 0; i < ENV_SAMPLES; ++i)
	{
		float u1 = (i + 0.5) * (1.0 / ENV_SAMPLES);
		float u2 = frac(i * 0.6180339887);
		// GGX: cos(theta_h)^2 = (1 - u) / (1 + (a^2 - 1) u)
		float ct = sqrt((1.0 - u1) / (1.0 + (a2 - 1.0) * u1));
		float st = sqrt(max(1.0 - ct * ct, 0.0));
		float sn, cs;
		sincos(u2 * 6.2831853, sn, cs);
		float3 H = T * (st * cs) + B * (st * sn) + N * ct;
		float3 L = 2.0 * dot(N, H) * H - N;
		float ndl = dot(N, L);
		if (ndl > 0.0)
		{
			sum += Fetch(L) * ndl;
			wsum += ndl;
		}
	}
	return float4(sqrt(sum / max(wsum, 1e-4)), 1.0);
}
