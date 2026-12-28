// GeneralsX @feature dhaap 27/11/2026 Sun shadow map depth pass, vertex stage (Phase 2d, SunShadowMapClass).
// Draws casters (meshes of volume-shadow casters, terrain) from the orthographic sun camera. Works with any
// FVF that has a position (TEXCOORD0 is only read by the alpha test in ShadowDepthPS).
//
// Constants (Westwood column-vector matrix uploaded with DX8Wrapper::Set_VS_Matrix):
//   c0-3   LightViewProj * World   (clip z = linear light depth in [0,1], w = 1)
float4x4 LightWorldViewProj : register(c0);
#ifdef CAMERA_DEPTH
// GeneralsX @feature dhaap 30/11/2026 ModernAO camera depth prepass (SceneDepthClass): c0-3 is the camera
// ViewProj(*World) and c4 the world/object -> linear view depth / zfar row (perspective clip z is not linear).
float4 DepthRow : register(c4);
#endif

#ifdef VOXEL_CUT
// GeneralsX @feature dhaap 27/12/2026 ModernVoxelDestruction: a carved building casts no shadow where it is gone (and the
// camera depth prepass sees the opening). c5-7 object -> grid cells of W3DVoxelDestruction; ShadowDepthCutPS clips.
float4 VoxRow0 : register(c5);
float4 VoxRow1 : register(c6);
float4 VoxRow2 : register(c7);
#endif

struct VSIn
{
	float3 pos : POSITION;
	float2 uv  : TEXCOORD0;
};

struct VSOut
{
	float4 pos   : POSITION;
	float2 uv    : TEXCOORD0;
	float  depth : TEXCOORD1;
#ifdef VOXEL_CUT
	float3 grid  : TEXCOORD2;
#endif
};

VSOut main(VSIn i)
{
	VSOut o;
	o.pos = mul(LightWorldViewProj, float4(i.pos, 1.0));
	o.uv = i.uv;
#ifdef CAMERA_DEPTH
	o.depth = dot(DepthRow, float4(i.pos, 1.0));
#else
	o.depth = o.pos.z;
#endif
#ifdef VOXEL_CUT
	float4 p = float4(i.pos, 1.0);
	o.grid = float3(dot(VoxRow0, p), dot(VoxRow1, p), dot(VoxRow2, p));
#endif
	return o;
}
