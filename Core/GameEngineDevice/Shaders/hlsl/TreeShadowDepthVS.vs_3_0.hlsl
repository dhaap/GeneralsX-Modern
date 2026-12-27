// GeneralsX @feature dhaap 27/11/2026 Sun shadow map depth pass for the batched trees (W3DTreeBuffer,
// Phase 2d). Same sway as Trees.nvv (vs_1_1): the vertex is skewed by (z - base z) * Sway[normal.x], so the
// shadow follows the swaying foliage.
//
// Input (DX8_FVF_XYZNDUV1 tree vertices, world space): normal.x = sway type (0 = none), normal.z = base z.
// Constants:
//   c0-3   LightViewProj (Westwood column-vector matrix, DX8Wrapper::Set_VS_Matrix)
//   c8-18  sway offsets: c8 = no sway, c9.. = sway types 1..10 (same layout as Trees.nvv)
float4x4 LightViewProj : register(c0);
#ifdef CAMERA_DEPTH
// GeneralsX @feature dhaap 30/11/2026 ModernAO camera depth prepass (SceneDepthClass): c0-3 is the camera
// ViewProj(*World) and c4 the world/object -> linear view depth / zfar row (perspective clip z is not linear).
float4 DepthRow : register(c4);
#endif
float4   Sway[11]      : register(c8);
#ifdef TREE_WIND
#include "TreeWind.hlsli"	// GeneralsX @feature dhaap 08/12/2026 ModernWind (c20-22)
#endif

struct VSIn
{
	float3 pos    : POSITION;
	float3 normal : NORMAL;
	float2 uv     : TEXCOORD0;
};

struct VSOut
{
	float4 pos   : POSITION;
	float2 uv    : TEXCOORD0;
	float  depth : TEXCOORD1;
};

VSOut main(VSIn i)
{
	VSOut o;
#ifdef TREE_WIND
	float3 p = i.pos + TreeWindOffset(i.pos, i.normal);	// GeneralsX @feature dhaap 08/12/2026 ModernWind
#else
	float3 wave = Sway[(int)(i.normal.x + 0.5)].xyz;
	float3 p = i.pos + (i.pos.z - i.normal.z) * wave;
#endif
	o.pos = mul(LightViewProj, float4(p, 1.0));
	o.uv = i.uv;
#ifdef CAMERA_DEPTH
	o.depth = dot(DepthRow, float4(p, 1.0));
#else
	o.depth = o.pos.z;
#endif
	return o;
}
