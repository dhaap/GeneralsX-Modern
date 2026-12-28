// GeneralsX @feature dhaap 27/11/2026 SM3 per-pixel lit WW3D mesh, vertex stage (Phase 2 task 2b).
// Used by DX8TextureCategoryClass::Render (dx8renderer.cpp) for opaque/alpha-test single-texture lit meshes.
// The position is computed exactly like DXVK's fixed-function VS (WorldView, then Projection) to stay as
// close as possible to fixed-function depth. Fog is linear vertex fog (D3DFOG_LINEAR, FOGTABLEMODE NONE)
// evaluated like DXVK's fixed function: depth = |view z| or, with D3DRS_RANGEFOGENABLE, |view position|.
//
// Constants (Westwood column-vector matrices uploaded with DX8Wrapper::Set_VS_Matrix):
//   c4-7   World
//   c9     fog (start, end, 1/(end-start), enabled)
//   c36-39 WorldView
//   c40-43 Projection
//   c44    x = range fog (0/1), y = strength of the baked per-vertex occlusion (ModernMeshAO; 0 when the
//          vertex buffer has no second colour)
float4x4 World     : register(c4);
float4   FogParams : register(c9);
float4x4 WorldView : register(c36);
float4x4 Proj      : register(c40);
float4   FogMode   : register(c44);

struct VSIn
{
	float3 pos    : POSITION;
	float3 normal : NORMAL;
	float4 color  : COLOR0;
	float4 ao     : COLOR1;	// GeneralsX @feature dhaap 27/12/2026 ModernMeshAO: occlusion baked at load (1 = open); only present with D3DFVF_SPECULAR
	float2 uv     : TEXCOORD0;
};

struct VSOut
{
	float4 pos         : POSITION;
	float2 uv          : TEXCOORD0;
	float4 worldPosFog : TEXCOORD1;	// xyz = world position, w = fog factor (1 = no fog)
	float3 normal      : TEXCOORD2;	// world-space normal (unnormalized)
	float4 color       : COLOR0;
	float4 ao          : COLOR1;	// GeneralsX @feature dhaap 27/12/2026 ModernMeshAO: x = occlusion, 1 when off
};

VSOut main(VSIn i)
{
	VSOut o;
	float4 p = float4(i.pos, 1.0);

	float4 viewPos = mul(WorldView, p);
	o.pos = mul(Proj, viewPos);

	float3 worldPos = mul(World, p).xyz;
	o.normal = mul(World, float4(i.normal, 0.0)).xyz;

	float depth = lerp(abs(viewPos.z), length(viewPos.xyz), FogMode.x);
	float fog = saturate((FogParams.y - depth) * FogParams.z);
	o.worldPosFog = float4(worldPos, fog);

	o.uv = i.uv;
	o.color = i.color;
	float aoOn = step(1e-4, FogMode.y);
	o.ao = float4(lerp(1.0, lerp(1.0, i.ao.r, FogMode.y), aoOn), 1.0, 1.0, 1.0);
	return o;
}
