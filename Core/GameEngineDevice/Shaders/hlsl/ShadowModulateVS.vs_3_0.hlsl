// GeneralsX @feature dhaap 29/11/2026 Sun shadow modulate pass vertex shader (roads, bridges, 3-way terrain blend
// tiles). These surfaces stay fixed function; W3DShaderManager::drawSunShadowModulate draws them a second time with
// this program and a 2x multiplicative blend so they get the same sun shadow and sun/ambient balance as SM3 terrain.
//
// Same transform as TerrainSM3VS (two-step WorldView then Projection, small depth bias towards the camera so the
// pass always lands on the surface it repeats). Works with any FVF that has a position, a diffuse colour and uv0
// (DX8_FVF_XYZDUV1 roads, DX8_FVF_XYZNDUV1 bridges, DX8_FVF_XYZNDUV2 blend tiles).
//
// Registers:
//   c4-c7   World          c9  fog (start, end, 1/(end-start), enabled)
//   c36-c39 WorldView      c40-c43 Projection      c44 x = range fog, y = depth bias (NDC z)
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
};

struct VSOut
{
	float4 pos     : POSITION;
	float4 diffuse : COLOR0;
	float2 uv      : TEXCOORD0;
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
	o.uv = i.uv0;

	float dist = (VSMisc.x > 0.5) ? length(viewPos.xyz) : abs(viewPos.z);
	float fog = saturate((FogParams.y - dist) * FogParams.z);
	o.world.xyz = mul(p, World).xyz;
	o.world.w = lerp(1.0, fog, FogParams.w);
	return o;
}
