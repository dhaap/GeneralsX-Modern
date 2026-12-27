// GeneralsX @feature dhaap 27/11/2026 SM3 water, vertex stage for map water (standing water areas and
// rivers drawn by WaterRenderObjClass::drawTrapezoidWater / drawRiverWater, ModernWater option).
//
// Input: the WW3D dynamic vertex buffer (VertexFormatXYZNDUV2). The fixed-function water path never lights
// these vertices, so while the modern path is active the CPU stores per-vertex water data in the normal:
//   normal.x = water depth below the surface (world units), normal.y = shroud visibility (0..1).
// Constants: see WaterSM3Common.hlsli.
#include "WaterSM3Common.hlsli"

struct VSIn
{
	float3 pos    : POSITION;
	float3 normal : NORMAL;
	float4 color  : COLOR0;
	float2 uv0    : TEXCOORD0;
	float2 uv1    : TEXCOORD1;
};

WaterVSOut main(VSIn i)
{
	return WaterTransform(i.pos, i.color, float4(i.uv0, i.uv1), i.normal.xy);
}
