// GeneralsX @feature dhaap 27/11/2026 Shared vertex stage of the SM3 water programs (ModernWater).
//
// Constants (Westwood column-vector matrices uploaded with DX8Wrapper::Set_VS_Matrix, see W3DWater.cpp):
//   c4-c7   World
//   c9      fog (start, end, 1/(end-start), enabled 0|1)
//   c36-c39 WorldView
//   c40-c43 Projection
//   c44     x = range fog (D3DRS_RANGEFOGENABLE), y = water depth used by the sea patches (world units)
//
// Fog is linear vertex fog evaluated like DXVK's fixed function (as MeshLitVS / TerrainSM3VS): ps_3_0 gets
// no fixed-function fog, so WaterSM3PS blends towards the fog colour itself.
float4x4 World       : register(c4);
float4   FogParams   : register(c9);
float4x4 WorldView   : register(c36);
float4x4 Proj        : register(c40);
float4   WaterVSMisc : register(c44);

struct WaterVSOut
{
	float4 pos    : POSITION;
	float4 color  : COLOR0;		// baked water shade (lighting, river shroud) and authored opacity
	float4 uv     : TEXCOORD0;	// xy = water texture uv, zw = second uv set (river: z runs 0..1 across the river)
	float4 world  : TEXCOORD1;	// xyz = world position, w = fog factor (1 = no fog)
	float4 screen : TEXCOORD2;	// x, y, w of the clip position (screen lookup of the reflection texture)
	float4 extra  : TEXCOORD3;	// x = water depth (world units), y = shroud visibility (0..1)
};

WaterVSOut WaterTransform(float3 pos, float4 color, float4 uv, float2 extra)
{
	WaterVSOut o;
	float4 p = float4(pos, 1.0);

	float4 viewPos = mul(WorldView, p);
	o.pos = mul(Proj, viewPos);

	// WW3D cameras look down -Z: DXVK fixed function uses |view z| (or |view position| with range fog)
	float dist = lerp(abs(viewPos.z), length(viewPos.xyz), WaterVSMisc.x);
	float fog = saturate((FogParams.y - dist) * FogParams.z);
	o.world = float4(mul(World, p).xyz, lerp(1.0, fog, FogParams.w));

	o.screen = float4(o.pos.x, o.pos.y, o.pos.w, 0.0);
	o.color = color;
	o.uv = uv;
	o.extra = float4(extra, 0.0, 0.0);
	return o;
}
