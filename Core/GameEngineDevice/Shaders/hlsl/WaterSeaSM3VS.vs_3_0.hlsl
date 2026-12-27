// GeneralsX @feature dhaap 27/11/2026 SM3 water, vertex stage for the sea patches
// (WaterRenderObjClass::drawSea, WaterType 2, ModernWater option).
//
// Input: SEA_PATCH_VERTEX through a fixed declaration (position, diffuse, uv). The patch world matrix
// (patch scale/offset and the y/z swap of the patch grid) arrives in c4-c7 / c36-c39 per patch.
// The open sea has no terrain under it: depth comes from c44.y, shroud is applied by a later pass.
// Constants: see WaterSM3Common.hlsli.
#include "WaterSM3Common.hlsli"

struct VSIn
{
	float3 pos   : POSITION;
	float4 color : COLOR0;
	float2 uv0   : TEXCOORD0;
};

WaterVSOut main(VSIn i)
{
	return WaterTransform(i.pos, i.color, float4(i.uv0, i.uv0), float2(WaterVSMisc.y, 1.0));
}
