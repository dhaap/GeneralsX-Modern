// GeneralsX @feature dhaap 30/11/2026 ModernAO: screen-space ambient occlusion (W3DPostProcess, half resolution).
// Normal-weighted obscurance in the spirit of Alchemy AO: 12 taps on a rotated spiral disc of a fixed world radius
// around the pixel's view-space position (reconstructed from the camera depth prepass); each tap occludes by the
// cosine between the surface normal and the vector to the tapped surface, faded to zero beyond the radius so
// foreground objects do not cast halos. A 4x4 rotation pattern (16 angles) is averaged by the 4x4 bilateral
// upsample in SceneAOCompositePS.
//
// s0 = scene depth (full res, point, clamp)
// c0 = reconstruction (see SceneAOCommon.hlsli)
// c1 = (zfar, radius in world units, max radius in uv, intensity)
// c2 = (1/full width, 1/full height, half width, half height)
// c3 = (bias as cosine, 1/radius^2, fade start depth (world), 1/fade range)
// GeneralsX @feature dhaap 30/11/2026 ModernFacadeLighting footprint contact: a second, wider and weaker ring of the
// same obscurance (world radius ~ a house footprint), so the ground around buildings and the lower walls read as seated
// in a soft occlusion skirt that the small AO radius cannot give at RTS camera height.
// c4 = (contact radius in world units, contact intensity (0 = off), 1/contact radius^2, contact bias as cosine)
#include "SceneAOCommon.hlsli"

sampler2D DepthTex : register(s0);
float4 Recon   : register(c0);
float4 Params  : register(c1);
float4 Size    : register(c2);
float4 Params2 : register(c3);
float4 Contact : register(c4);
// GeneralsX @feature dhaap 07/12/2026 ModernGBuffer: s3 = G-buffer, c5-c7 camera -> world rows, c8 = G-buffer params
// (SceneAOCommon.hlsli SceneGBufNormal; c8.x = 0: the depth-reconstructed normal only, the old program's result)
sampler2D GBufTex : register(s3);
float4 GCamX : register(c5);
float4 GCamY : register(c6);
float4 GCamZ : register(c7);
float4 GBufParams : register(c8);

static const float2 Kernel[12] =
{
	float2(0.1854, 0.0000), float2(-0.1890, 0.1731), float2(0.0286, -0.3258), float2(0.2421, 0.3158),
	float2(-0.4616, -0.0816), float2(0.4553, -0.2896), float2(-0.1585, 0.5895), float2(-0.3140, -0.6046),
	float2(0.7064, 0.2580), float2(-0.7607, 0.3140), float2(0.3788, -0.8095), float2(0.2887, 0.9204)
};

float4 main(float2 uv : TEXCOORD0) : COLOR
{
	// A half-res texel centre is a corner of four full-res texels: read the top-left one's centre.
	float2 uvc = uv - 0.5 * Size.xy;
	float s = SceneDepthAt(DepthTex, uvc);
	if (s >= 0.9999)
		return float4(1.0, 1.0, 1.0, 1.0);

	float3 P = SceneViewPos(Recon, Params.x, uvc, s);
	float d = -P.z;

	// Normal from the depth: per axis the neighbour with the smaller depth step (no smearing across silhouettes).
	float2 dx = float2(Size.x, 0.0);
	float2 dy = float2(0.0, Size.y);
	float3 Pr = SceneViewPos(Recon, Params.x, uvc + dx, SceneDepthAt(DepthTex, uvc + dx));
	float3 Pl = SceneViewPos(Recon, Params.x, uvc - dx, SceneDepthAt(DepthTex, uvc - dx));
	float3 Pd = SceneViewPos(Recon, Params.x, uvc + dy, SceneDepthAt(DepthTex, uvc + dy));
	float3 Pu = SceneViewPos(Recon, Params.x, uvc - dy, SceneDepthAt(DepthTex, uvc - dy));
	float3 ex = (abs(Pr.z - P.z) < abs(P.z - Pl.z)) ? (Pr - P) : (P - Pl);
	float3 ey = (abs(Pd.z - P.z) < abs(P.z - Pu.z)) ? (Pd - P) : (P - Pu);
	float3 N = normalize(cross(ex, ey));
	N = (dot(N, P) > 0.0) ? -N : N;	// face the camera (eye at the origin)
	N = SceneGBufNormal(GBufTex, uvc, s, P, N, GCamX, GCamY, GCamZ, GBufParams);	// GeneralsX @feature dhaap 07/12/2026 ModernGBuffer

	// World radius -> uv radius at this depth (clamped so close-ups stay cheap and local).
	float2 rUV = Params.y / d * float2(1.0 / abs(Recon.x), 1.0 / abs(Recon.z));
	float m = max(rUV.x, rUV.y);
	rUV *= (m > Params.z) ? (Params.z / m) : 1.0;

	// 4x4 interleaved rotation (16 angles), averaged by the 4x4 bilateral upsample.
	float2 pix = floor(uv * Size.zw);
	float2 cell = pix - 4.0 * floor(pix * 0.25);
	float angle = (cell.x * 4.0 + cell.y) * (6.2831853 / 16.0) + cell.x * 0.39;
	float sn, cs;
	sincos(angle, sn, cs);

	float sum = 0.0;
	[unroll]
	for (int i = 0; i < 12; ++i)
	{
		float2 k = Kernel[i];
		float2 o = float2(k.x * cs - k.y * sn, k.x * sn + k.y * cs) * rUV;
		float2 suv = uvc + o;
		float3 S = SceneViewPos(Recon, Params.x, suv, SceneDepthAt(DepthTex, suv));
		float3 v = S - P;
		float vv = dot(v, v);
		float cosine = dot(v, N) * rsqrt(vv + 1e-4);
		float falloff = saturate(1.0 - vv * Params2.y);
		sum += saturate(cosine - Params2.x) * falloff;
	}

	float ao = saturate(1.0 - Params.w * sum * (1.0 / 12.0));
	[branch] if (Contact.y > 0.0)
	{
		float2 cUV = Contact.x / d * float2(1.0 / abs(Recon.x), 1.0 / abs(Recon.z));
		float cm = max(cUV.x, cUV.y);
		cUV *= (cm > 2.0 * Params.z) ? (2.0 * Params.z / cm) : 1.0;
		// rotated by a further half step so the two rings do not share directions
		float cs2 = cs * 0.98079 - sn * 0.19509;
		float sn2 = sn * 0.98079 + cs * 0.19509;
		float csum = 0.0;
		[unroll]
		for (int j = 0; j < 12; ++j)
		{
			float2 k = Kernel[j];
			float2 o = float2(k.x * cs2 - k.y * sn2, k.x * sn2 + k.y * cs2) * cUV;
			float2 suv = uvc + o;
			float3 S = SceneViewPos(Recon, Params.x, suv, SceneDepthAt(DepthTex, suv));
			float3 v = S - P;
			float vv = dot(v, v);
			float cosine = dot(v, N) * rsqrt(vv + 1e-4);
			float falloff = saturate(1.0 - vv * Contact.z);
			csum += saturate(cosine - Contact.w) * falloff * falloff;
		}
		ao *= saturate(1.0 - Contact.y * csum * (1.0 / 12.0));
	}
	ao = lerp(ao, 1.0, saturate((d - Params2.z) * Params2.w));	// fade out in the distance
	return float4(ao, ao, ao, 1.0);
}
