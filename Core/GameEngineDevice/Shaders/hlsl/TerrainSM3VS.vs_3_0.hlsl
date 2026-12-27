// GeneralsX @feature dhaap 27/11/2026 SM3 terrain base pass vertex shader (ST_TERRAIN_SM3, ModernTerrainShader).
//
// Input: the terrain vertex buffer as is (VertexFormatXYZDUV2: world position, baked vertex colour whose
// alpha is the tile blend factor, atlas uv of the base tile and of the blend tile).
//
// Depth: W3DShaderManager draws a fixed-function depth-only pass first, so the depth buffer holds the
// exact fixed-function depth that the shroud / heat-vision passes (D3DCMP_EQUAL) expect. This colour pass
// does not write depth and is pulled towards the camera by a tiny NDC bias (c44.y) so it always passes
// LESSEQUAL against that depth, whatever rounding differences the shader compiler introduces.
//
// Registers (see ShaderProgramVSRegisters):
//   c4-c7   World      (D3D convention, columns in registers)
//   c9      fog        (start, end, 1/(end-start), enabled 0|1)
//   c36-c39 WorldView  (D3D convention, columns in registers)
//   c40-c43 Proj       (D3D convention, columns in registers)
//   c44     x = 1 for range-based fog (D3DRS_RANGEFOGENABLE), else |view-space z|; y = NDC depth bias
float4x4 World     : register(c4);
float4   FogParams : register(c9);
float4x4 WorldView : register(c36);
float4x4 Proj      : register(c40);
float4   VSMisc    : register(c44);

struct VSIn
{
	float4 pos     : POSITION;
	float4 diffuse : COLOR0;
	float2 uv0     : TEXCOORD0;
	float2 uv1     : TEXCOORD1;
};

struct VSOut
{
	float4 pos     : POSITION;
	float4 diffuse : COLOR0;
	float4 uv      : TEXCOORD0;	// xy = base tile uv, zw = blend tile uv
	float4 world   : TEXCOORD1;	// xyz = world position, w = fog factor (1 = no fog)
};

VSOut main(VSIn i)
{
	VSOut o;
	float4 p = float4(i.pos.xyz, 1.0);

	float4 viewPos = mul(p, WorldView);
	o.pos = mul(viewPos, Proj);
	o.pos.z -= VSMisc.y * o.pos.w;

	o.diffuse = i.diffuse;
	o.uv = float4(i.uv0, i.uv1);

	// Linear vertex fog, as D3DRS_FOGVERTEXMODE = D3DFOG_LINEAR does it.
	// WW3D cameras look down -Z: view-space z is negative, DXVK fixed function uses abs(z) (as MeshLitVS)
	float dist = (VSMisc.x > 0.5) ? length(viewPos.xyz) : abs(viewPos.z);
	float fog = saturate((FogParams.y - dist) * FogParams.z);
	o.world.xyz = mul(p, World).xyz;
	o.world.w = lerp(1.0, fog, FogParams.w);
	return o;
}
