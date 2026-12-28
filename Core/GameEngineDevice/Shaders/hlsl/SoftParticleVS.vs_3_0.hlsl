// GeneralsX @feature dhaap 30/11/2026 ModernSoftParticles, vertex stage (SoftParticlesClass, softparticles.cpp).
// Sorted particle quads (SortingRendererClass pool, FVF XYZNDUV2; point groups are already in view space with an
// identity world/view, but any WorldView works). Position = Projection * (WorldView * p) like DXVK's fixed-function
// VS; linear vertex fog like MeshLitVS (|view z|, or |view position| with D3DRS_RANGEFOGENABLE).
//
// Constants:
//   c9      fog (start, end, 1/(end-start), enabled)
//   c36-39  WorldView
//   c40-43  Projection
//   c44     x = 1 / camera zfar (SceneDepthClass encoding), y = range fog (0/1)
float4   FogParams   : register(c9);
float4x4 WorldView   : register(c36);
float4x4 Proj        : register(c40);
float4   DepthParams : register(c44);
#include "ParticleAir.hlsli"	// GeneralsX @bugfix dhaap 26/12/2026 (c49-c57)

struct VSIn
{
	float3 pos    : POSITION;
	float3 normal : NORMAL;		// z = 2 + share of the next flipbook cell when uv1 is its corner (PointGroupClass)
	float4 color  : COLOR0;
	float2 uv     : TEXCOORD0;
	float2 uv1    : TEXCOORD1;
};

struct VSOut
{
	float4 pos      : POSITION;
	float2 uv       : TEXCOORD0;
	float4 clipPos  : TEXCOORD1;	// clip position (screen uv in the PS)
	float2 depthFog : TEXCOORD2;	// x = linear view depth / zfar, y = fog factor (1 = no fog)
	float3 next     : TEXCOORD3;	// GeneralsX @feature dhaap 26/12/2026 flipbook blending: uv, share
	float4 air      : TEXCOORD4;	// GeneralsX @bugfix dhaap 26/12/2026 haze in front of the particle
	float4 color    : COLOR0;
};

VSOut main(VSIn i)
{
	VSOut o;
	float4 viewPos = mul(WorldView, float4(i.pos, 1.0));
	o.pos = mul(Proj, viewPos);
	o.clipPos = o.pos;

	float fogDepth = lerp(abs(viewPos.z), length(viewPos.xyz), DepthParams.y);
	float fog = saturate((FogParams.y - fogDepth) * FogParams.z);
	o.depthFog = float2(-viewPos.z * DepthParams.x, fog);

	o.uv = i.uv;
	float nz = i.normal.z - 4.0 * floor(i.normal.z * 0.25 + 1e-3);	// GeneralsX @feature dhaap 28/12/2026 without the corner index (SoftParticleLitVS)
	bool blend = nz >= 2.0 && nz <= 3.01;	// other values: left over data
	o.next = blend ? float3(i.uv1, nz - 2.0) : float3(i.uv, 0.0);
	o.color = i.color;
	o.air = ParticleAir(viewPos.xyz);
	return o;
}
