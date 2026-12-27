// GeneralsX @feature dhaap 07/12/2026 ModernGBuffer debug view (GX_GBUF_DEBUG, W3DPostProcess, full resolution).
// 1 = normals: valid G-buffer view-space normals at full brightness (n * 0.5 + 0.5), other pixels show the
//     depth-reconstructed normal at 35% (what the effects fall back to), sky black.
// 2 = coverage: terrain green, mesh blue (metal toward cyan), stale (a writer's normal under a later non-writer draw,
//     depth mismatch) red, no writer (water / fixed function) grey, sky black.
// s0 = G-buffer (point), s1 = scene depth (point); c0 = reconstruction, c1 = (zfar, 1/width, 1/height, mode),
// c5-c7 = camera -> world rows, c8 = G-buffer params (SceneAOCommon.hlsli)
#include "SceneAOCommon.hlsli"

sampler2D GBufTex  : register(s0);
sampler2D DepthTex : register(s1);
float4 Recon  : register(c0);
float4 Params : register(c1);
float4 GCamX  : register(c5);
float4 GCamY  : register(c6);
float4 GCamZ  : register(c7);
float4 GBufParams : register(c8);

float4 main(float2 uv : TEXCOORD0) : COLOR
{
	float s = SceneDepthAt(DepthTex, uv);
	if (s >= 0.9999)
		return float4(0.0, 0.0, 0.0, 1.0);
	float4 g = tex2Dlod(GBufTex, float4(uv, 0.0, 0.0));
	bool valid = GBufValid(g, s, GBufParams);
	if (Params.w > 1.5)
	{
		float3 c = float3(0.35, 0.35, 0.35);
		bool unit = g.w > 2.0;	// GeneralsX @feature dhaap 08/12/2026 ModernUnitReveal: units (class + 4) show magenta
		g.w = unit ? g.w - 4.0 : g.w;
		if (valid && unit)
			c = float3(1.0, 0.2, 1.0);
		else if (valid)
			c = (g.w < 0.55) ? float3(0.2, 0.8, 0.2) : lerp(float3(0.2, 0.3, 1.0), float3(0.2, 1.0, 1.0), saturate((g.w - 0.7) / 0.3));
		else if (g.w > 0.3)
			c = float3(1.0, 0.15, 0.1);
		return float4(c, 1.0);
	}
	float3 P = SceneViewPos(Recon, Params.x, uv, s);
	float3 N = SceneViewNormal(DepthTex, Recon, Params.x, uv, P, Params.yz);
	float3 Ng = SceneGBufNormal(GBufTex, uv, s, P, N, GCamX, GCamY, GCamZ, GBufParams);
	return float4((Ng * 0.5 + 0.5) * (valid ? 1.0 : 0.35), 1.0);
}
