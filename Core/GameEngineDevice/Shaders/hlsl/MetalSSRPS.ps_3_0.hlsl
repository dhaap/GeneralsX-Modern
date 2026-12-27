// GeneralsX @feature dhaap 07/12/2026 ModernReflections: screen-space reflections on metal / glass (W3DPostProcess, full res,
// at the AO split right after the opaque scene copy). MeshLitMat writes its reflection weight into the G-buffer class
// channel (w = 0.7 + 0.3 x weight: Fresnel x reflection strength, gated by gloss; GBufCommon.hlsli). For valid G-buffer
// texels with weight > 0 the reflected view ray (G-buffer facet normal) is marched through the camera depth prepass like the
// water SSR (WaterSSR.hlsli); a hit replaces the environment-cube reflection MeshLitMat already added:
//   out = copy + weight x confidence x (hit colour - cube colour), in linear light for the HDR scene encoding.
// Misses (sky, off screen, rays toward the camera, back faces seen through the depth buffer) keep the cube reflection.
// Other pixels are clipped (the scene target is untouched there).
//
// s0 = camera depth (point), s1 = opaque scene copy (linear), s2 = G-buffer (point), s3 = environment cube (linear, mips)
// c0 = reconstruction (SceneAOCommon.hlsli), c1 = (zfar, ray length (world), thickness (world), max ray length in uv)
// c2 = (1/width, 1/height, HDR scene encoding (0|1), debug), c3 = (cube mip, strength, fade start (world), 1/fade range)
// c4-c6 = camera -> world rows, c7 = G-buffer params
#include "SceneAOCommon.hlsli"
#include "HDRCommon.hlsli"
#include "EnvCommon.hlsli"

sampler2D DepthTex : register(s0);
sampler2D SceneTex : register(s1);
sampler2D GBufTex  : register(s2);
samplerCUBE EnvTex : register(s3);
float4 Recon  : register(c0);
float4 Params : register(c1);
float4 Size   : register(c2);
float4 Tune   : register(c3);
float4 GCamX  : register(c4);
float4 GCamY  : register(c5);
float4 GCamZ  : register(c6);
float4 GBufParams : register(c7);

#define SSR_STEPS 20

float3 Dec(float3 c)
{
	return (Size.z > 0.5) ? SceneToLinear(c) : c;
}

float3 Enc(float3 c)
{
	return (Size.z > 0.5) ? LinearToSRGB(c) : c;
}

float4 main(float2 uv : TEXCOORD0) : COLOR
{
	float s = SceneDepthAt(DepthTex, uv);
	float4 g = tex2Dlod(GBufTex, float4(uv, 0.0, 0.0));
	float k = saturate(((g.w > 2.0 ? g.w - 4.0 : g.w) - 0.7) * (1.0 / 0.3));	// GeneralsX @feature dhaap 08/12/2026 ModernUnitReveal: units store class + 4
	bool valid = s < 0.9999 && GBufValid(g, s, GBufParams) && k > 0.02;
	clip(valid ? 1.0 : -1.0);

	float3 P = SceneViewPos(Recon, Params.x, uv, s);
	float d = -P.z;
	float3 N = GBufWorldToView(GBufOctDecode(g.xy), GCamX, GCamY, GCamZ);
	float3 Vd = normalize(P);
	N = (dot(N, Vd) > 0.0) ? -N : N;
	float3 R = reflect(Vd, N);

	float len = Params.y;
	float uvLen = len / d / abs(Recon.x);
	len *= (uvLen > Params.w) ? (Params.w / uvLen) : 1.0;

	float2 pix = uv / Size.xy;
	float jit = frac(dot(floor(pix), float2(0.0671, 0.00583)) * 52.9829);
	float3 P0 = P + N * (0.3 + 0.002 * d);
	float prevT = 0.0;
	float hitT = -1.0;
	[unroll]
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

	float3 Rw = float3(dot(GCamX.xyz, R), dot(GCamY.xyz, R), dot(GCamZ.xyz, R));
	float3 env = EnvCubeLod(EnvTex, EnvCubeDir(Rw), Tune.x).rgb;
	float3 scene = tex2Dlod(SceneTex, float4(uv, 0.0, 0.0)).rgb;
	float conf = 0.0;
	float3 hit = env;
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
		hit = tex2Dlod(SceneTex, float4(huv, 0.0, 0.0)).rgb;
		float2 e = min(huv, 1.0 - huv);
		conf = saturate(min(e.x, e.y) * 12.0);
		float lr = hi / len;
		conf *= 1.0 - lr * lr;
		conf *= smoothstep(2.0, 8.0, hi);	// very short hits are mostly the surface's own edges / neighbouring facets
		conf *= saturate((0.7 - R.z) * 2.5);	// rays toward the camera mostly hit what they should not see
		float4 gh = tex2Dlod(GBufTex, float4(huv, 0.0, 0.0));
		float hs = SceneDepthAt(DepthTex, huv);
		if (GBufValid(gh, hs, GBufParams))
			conf *= saturate(0.35 - 3.0 * dot(GBufWorldToView(GBufOctDecode(gh.xy), GCamX, GCamY, GCamZ), R));
		conf *= 1.0 - saturate((d - Tune.z) * Tune.w);
	}
	float w = k * conf * Tune.y;
	float3 outc = Enc(max(Dec(scene) + w * (Dec(hit) - Dec(env)), 0.0));
	// debug: 1 = weight (R) / confidence, 2 = reflection only (hit where confident, cube otherwise)
	outc = (Size.w > 0.5) ? float3(k, conf, 0.0) : outc;
	outc = (Size.w > 1.5) ? lerp(env, hit, conf) : outc;
	return float4(outc, 1.0);
}
