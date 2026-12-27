// GeneralsX @feature dhaap 08/12/2026 ModernWind: main pass of the batched trees (W3DTreeBuffer). Trees.nvv
// (vs_1_1) with its per-type skew replaced by the ModernWind displacement (TreeWind.hlsli). vs_2_0 so the
// fixed-function pixel stages (tree atlas x diffuse, shroud on stage 1, alpha test, fog) stay exactly as before.
// Inputs (DX8_FVF_XYZNDUV1, standard d3d8 registers v0 / v3 / v5 / v7).
// Constants: c4-7 world-view-projection rows (as Trees.nvv), c20-22 wind, c32 / c33 shroud offset / scale.
#include "TreeWind.hlsli"

float4 Wvp[4]       : register(c4);
float4 ShroudOffset : register(c32);
float4 ShroudScale  : register(c33);

struct VSIn
{
	float3 pos    : POSITION;
	float3 normal : NORMAL;
	float4 color  : COLOR0;
	float2 uv     : TEXCOORD0;
};

struct VSOut
{
	float4 pos    : POSITION;
	float4 color  : COLOR0;
	float2 uv     : TEXCOORD0;
	float4 shroud : TEXCOORD1;
};

VSOut main(VSIn i)
{
	VSOut o;
	float4 p = float4(i.pos + TreeWindOffset(i.pos, i.normal), 1.0);
	o.pos = float4(dot(p, Wvp[0]), dot(p, Wvp[1]), dot(p, Wvp[2]), dot(p, Wvp[3]));
	float c = TreeWindColorScale(i.normal.y);
	o.color = i.color * float4(c, c, c, 1.0);
	o.uv = i.uv;
	o.shroud = (float4(i.pos, 1.0) + ShroudOffset) * ShroudScale;	// undisplaced, as Trees.nvv
	return o;
}
