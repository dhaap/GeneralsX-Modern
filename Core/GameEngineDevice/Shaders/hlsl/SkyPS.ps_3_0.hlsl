// GeneralsX @feature dhaap 08/12/2026 ModernSky: the sky behind the world. W3DPostProcess::renderModernSky draws it as a
// full-viewport quad right after the opaque world (before water / translucent meshes / particles), at depth 1 with a
// LESSEQUAL test and no depth write, so it only lands where nothing was drawn and everything later blends over it.
// c0 / c1 = world view direction per unit of viewport u / v, c2 = world view direction at the top-left corner (not unit),
// c3 xyz = camera position (world). Sky model and c63-c70: SkyCommon.hlsli.
#include "SkyCommon.hlsli"

float4 RayU   : register(c0);
float4 RayV   : register(c1);
float4 Ray0   : register(c2);
float4 CamPos : register(c3);

float4 main(float2 uv : TEXCOORD0) : COLOR
{
	float3 d = normalize(Ray0.xyz + uv.x * RayU.xyz + uv.y * RayV.xyz);
	return float4(ModernSkyColor(CamPos.xyz, d), 1.0);
}
