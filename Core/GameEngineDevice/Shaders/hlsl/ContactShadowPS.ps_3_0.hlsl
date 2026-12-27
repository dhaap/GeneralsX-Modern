// GeneralsX @feature dhaap 30/11/2026 ModernContactShadows: screen-space contact shadows (W3DPostProcess, half resolution).
// From the pixel's view-space position (camera depth prepass) a short ray is marched toward the sun through the depth
// buffer; a step that lands behind the stored surface by less than a thickness is a hit. This catches the small casters
// the sun shadow map is too coarse for (infantry, fences, pipes, the contact line under vehicles and buildings).
// Where the sun shadow map already shadows the pixel (or the surface faces away from the sun) the term is suppressed,
// so there is no double darkening. Output: G = sun visibility from the march (1 = lit); R/B = 1 (the AO channel is
// either written by SceneAOPS before, with a green-only write mask, or left neutral). 2x2 interleaved start jitter,
// cancelled by the 2x2 bilateral box in SceneAOMultiplyPS.
//
// s0 = scene depth (full res, point, clamp); s7 = sun shadow map (ShadowCommon.hlsli, only when c11.w > 0)
// c0  = reconstruction (SceneAOCommon.hlsli)
// c1  = (zfar, ray length (world), thickness (world), depth bias (world, + 0.002 x view depth))
// c10 = (1/full width, 1/full height, half width, half height)
// c11 = xyz direction to the sun (view space), w = sample the sun shadow map (0|1)
// c12-c14 = camera -> world rows (xyz rotation, w translation)
// c15 = (fade start depth (world), 1/fade range, minimum N.L for full strength (1/x), 0)
// (c2-c9 belong to ShadowCommon.hlsli)
#include "SceneAOCommon.hlsli"
#include "ShadowCommon.hlsli"

sampler2D DepthTex : register(s0);
float4 Recon   : register(c0);
float4 Params  : register(c1);
float4 Size    : register(c10);
float4 SunView : register(c11);
float4 CamX    : register(c12);
float4 CamY    : register(c13);
float4 CamZ    : register(c14);
float4 Fade    : register(c15);
// GeneralsX @feature dhaap 07/12/2026 ModernGBuffer: s1 = G-buffer, c16 = G-buffer params (c16.x = 0: depth normal only)
sampler2D GBufTex : register(s1);
float4 GBufParams : register(c16);

#define CONTACT_STEPS 14

float4 main(float2 uv : TEXCOORD0) : COLOR
{
	float2 uvc = uv - 0.5 * Size.xy;
	float s = SceneDepthAt(DepthTex, uvc);
	if (s >= 0.9999)
		return float4(1.0, 1.0, 1.0, 1.0);

	float3 P = SceneViewPos(Recon, Params.x, uvc, s);
	float d = -P.z;
	if (d > Fade.x + 1.0 / Fade.y)
		return float4(1.0, 1.0, 1.0, 1.0);
	float3 N = SceneViewNormal(DepthTex, Recon, Params.x, uvc, P, Size.xy);
	N = SceneGBufNormal(GBufTex, uvc, s, P, N, CamX, CamY, CamZ, GBufParams);	// GeneralsX @feature dhaap 07/12/2026 ModernGBuffer
	float3 L = SunView.xyz;
	float ndl = dot(N, L);
	if (ndl <= 0.02)
		return float4(1.0, 1.0, 1.0, 1.0);	// faces away from the sun: already unlit by it

	// 2x2 interleaved start offset (+ a small per-pixel hash so the steps do not band)
	float2 pix = floor(uv * Size.zw);
	float2 cell = pix - 2.0 * floor(pix * 0.5);
	float jit = (cell.x * 0.5 + cell.y * 0.25) + 0.125;
	jit = frac(jit + 0.11 * frac(dot(pix, float2(0.0671, 0.00583)) * 52.98));

	float bias = Params.w + 0.002 * d;
	float3 P0 = P + N * bias;
	float occ = 0.0;
	[unroll]
	for (int i = 0; i < CONTACT_STEPS; ++i)
	{
		float t = (i + jit) * (1.0 / CONTACT_STEPS);
		float dist = Params.y * t * (0.35 + 0.65 * t);	// denser near the receiver: crisp contact
		float3 Q = P0 + L * dist;
		float2 quv = SceneViewToUV(Recon, Q);
		if (any(quv < 0.0) || any(quv > 1.0))
			break;
		float sd = SceneDepthAt(DepthTex, quv) * Params.x;
		float delta = -Q.z - sd;		// > 0: the ray point is behind the stored surface
		float thick = Params.z + 0.25 * dist;
		if (delta > bias && delta < thick)
		{
			occ = 1.0 - t * t;			// softer toward the end of the ray
			break;
		}
	}

	[branch] if (occ > 0.0 && SunView.w > 0.0)
	{
		// already in the shadow map's shadow -> nothing to add
		float3 Pw = float3(dot(CamX.xyz, P) + CamX.w, dot(CamY.xyz, P) + CamY.w, dot(CamZ.xyz, P) + CamZ.w);
		float3 Nw = float3(dot(CamX.xyz, N), dot(CamY.xyz, N), dot(CamZ.xyz, N));
		float vis = SunShadow(Pw, Nw);
		float lit = saturate((vis - (1.0 - SunShadowParams.w)) / max(SunShadowParams.w, 1e-3));
		occ *= lit;
	}
	occ *= saturate(ndl * Fade.z);				// grazing sun: the lighting is already dim there
	occ *= 1.0 - saturate((d - Fade.x) * Fade.y);	// distance fade
	return float4(1.0, 1.0 - occ, 1.0, 1.0);
}
