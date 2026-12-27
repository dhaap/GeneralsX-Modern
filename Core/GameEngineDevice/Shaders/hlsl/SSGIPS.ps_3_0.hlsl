// GeneralsX @feature dhaap 30/11/2026 ModernSSGI: one-bounce screen-space diffuse GI (W3DPostProcess, half resolution).
// For each pixel (view-space position + normal from the camera depth prepass) a few cosine-distributed rays are marched
// through the depth buffer; the first step that lands just behind a stored surface is a hit and gathers the colour of
// the opaque lit scene there (copy taken at the AO split, so it already holds the AO / contact shadows, but no water,
// particles or translucent meshes). Hits are weighted by the cosine at the receiver (implicit in the ray distribution)
// and a soft distance falloff. A 4x4 interleaved rotation of the ray set is averaged by the 4x4 bilateral upsample of
// SSGICompositePS. Output rgb = gathered bounce radiance (0..1), a = 1.
//
// s0 = scene depth (full res, point, clamp), s1 = opaque scene copy (full res, linear, clamp)
// c0 = reconstruction (SceneAOCommon.hlsli)
// c1 = (zfar, ray length (world), thickness (world), max ray length in uv)
// c2 = (1/full width, 1/full height, half width, half height)
// c3 = (fade start depth (world), 1/fade range, 0, 0)
#include "SceneAOCommon.hlsli"

sampler2D DepthTex : register(s0);
sampler2D SceneTex : register(s1);
float4 Recon  : register(c0);
float4 Params : register(c1);
float4 Size   : register(c2);
float4 Fade   : register(c3);
// GeneralsX @feature dhaap 07/12/2026 ModernGBuffer: s2 = G-buffer, c4-c6 camera -> world rows, c7 = G-buffer params.
// Receiver normal from the G-buffer; a hit on a surface whose G-buffer normal faces away from the ray (its back side, seen
// through the depth buffer) sends no light back and is dropped. c7.x = 0: the old program's result.
sampler2D GBufTex : register(s2);
float4 GCamX : register(c4);
float4 GCamY : register(c5);
float4 GCamZ : register(c6);
float4 GBufParams : register(c7);

#define GI_DIRS 6
#define GI_STEPS 6

float4 main(float2 uv : TEXCOORD0) : COLOR
{
	float2 uvc = uv - 0.5 * Size.xy;
	float s = SceneDepthAt(DepthTex, uvc);
	if (s >= 0.9999)
		return float4(0.0, 0.0, 0.0, 1.0);
	float3 P = SceneViewPos(Recon, Params.x, uvc, s);
	float d = -P.z;
	if (d > Fade.x + 1.0 / Fade.y)
		return float4(0.0, 0.0, 0.0, 1.0);
	float3 N = SceneViewNormal(DepthTex, Recon, Params.x, uvc, P, Size.xy);
	N = SceneGBufNormal(GBufTex, uvc, s, P, N, GCamX, GCamY, GCamZ, GBufParams);	// GeneralsX @feature dhaap 07/12/2026 ModernGBuffer

	// tangent frame
	float3 up = abs(N.y) < 0.9 ? float3(0.0, 1.0, 0.0) : float3(1.0, 0.0, 0.0);
	float3 T = normalize(cross(up, N));
	float3 B = cross(N, T);

	float2 pix = floor(uv * Size.zw);
	float2 cell = pix - 4.0 * floor(pix * 0.25);
	float idx = cell.x * 4.0 + cell.y;
	float rot = idx * (6.2831853 / 16.0) + cell.x * 0.39;
	float jit = frac(idx * 0.618034 + 0.31);

	// screen cap: close-ups stay local and cheap
	float len = Params.y;
	float uvLen = len / d / abs(Recon.x);
	len *= (uvLen > Params.w) ? (Params.w / uvLen) : 1.0;

	float bias = 0.4 + 0.002 * d;
	float3 P0 = P + N * bias;
	float3 sum = 0.0;
	// cosine-weighted hemisphere: golden-angle spiral on the unit disc, lifted onto the hemisphere
	// (one flat loop: vkd3d cannot unroll nested loops here)
	// GeneralsX @tweak dhaap 26/12/2026 only the first step behind a surface can add light, so the march reads depth
	// alone and the scene colour / G-buffer are fetched once per ray at that step (36 + 6 + 6 fetches instead of 108).
	float3 dir = N;
	float done = 0.0;
	float2 hitUV = 0.0;
	float hitS = 1.0;
	float hitW = 0.0;
	[unroll]
	for (int n = 0; n < GI_DIRS * GI_STEPS; ++n)
	{
		float k = floor((n + 0.5) * (1.0 / GI_STEPS));	// (vkd3d does not truncate int division)
		float i = n - k * GI_STEPS;
		if (i < 0.5)
		{
			float r = sqrt((k + 0.5) * (1.0 / GI_DIRS));
			float sn, cs;
			sincos(k * 2.3999632 + rot, sn, cs);
			dir = T * (r * cs) + B * (r * sn) + N * sqrt(max(1.0 - r * r, 0.0));
			done = 0.0;
			hitW = 0.0;
			hitS = 1.0;
			hitUV = 0.0;
		}
		float t = (i + jit) * (1.0 / GI_STEPS);
		float dist = len * t * (0.3 + 0.7 * t);
		float3 Q = P0 + dir * dist;
		float2 quv = SceneViewToUV(Recon, Q);
		float inside = (all(quv >= 0.0) && all(quv <= 1.0)) ? 1.0 : 0.0;
		float ss = SceneDepthAt(DepthTex, saturate(quv));
		float delta = -Q.z - ss * Params.x;
		float behind = (ss < 0.9999 && delta > 0.0) ? 1.0 : 0.0;
		float hit = (delta < Params.z + 0.5 * dist) ? 1.0 : 0.0;
		float take = (1.0 - done) * inside * behind;
		if (take > 0.5)
		{
			hitUV = saturate(quv);
			hitS = ss;
			hitW = hit * (1.0 - 0.6 * t);	// soft distance falloff
		}
		done = saturate(done + take + (1.0 - inside));
		if (i > GI_STEPS - 1.5)
		{
			float3 col = tex2Dlod(SceneTex, float4(hitUV, 0.0, 0.0)).rgb;
			// GeneralsX @feature dhaap 07/12/2026 ModernGBuffer: emitter facing (1 without the G-buffer)
			float emit = 1.0;
			[branch] if (GBufParams.x > 0.5)
			{
				float4 g = tex2Dlod(GBufTex, float4(hitUV, 0.0, 0.0));
				if (GBufValid(g, hitS, GBufParams))
					emit = saturate(0.25 - 2.0 * dot(GBufWorldToView(GBufOctDecode(g.xy), GCamX, GCamY, GCamZ), dir));
			}
			sum += col * (hitW * emit);
		}
	}
	float3 gi = sum * (1.0 / GI_DIRS);
	gi *= 1.0 - saturate((d - Fade.x) * Fade.y);
	return float4(gi, 1.0);
}
