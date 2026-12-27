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
	return o;
}
