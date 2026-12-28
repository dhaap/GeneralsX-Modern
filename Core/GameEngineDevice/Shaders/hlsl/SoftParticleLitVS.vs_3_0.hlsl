// GeneralsX @feature dhaap 07/12/2026 ModernLitParticles, vertex stage of the lit soft particle
// program (SoftParticlesClass, softparticles.cpp). Same position / depth / fog as SoftParticleVS, plus:
//  - the world position of the fragment (camera space -> world with the scene camera's transform), for the sun shadow map
//    and the explosion point lights;
//  - the billboard-local offset written by PointGroupClass into the (otherwise unused) vertex normal: xy = offset from the
//    particle centre in camera space, in units of the inscribed circle radius (corners = +-1), z = 1 when written.
//
// Constants:
//   c9      fog (start, end, 1/(end-start), enabled)
//   c36-39  WorldView
//   c40-43  Projection
//   c44     x = 1 / camera zfar (SceneDepthClass encoding), y = range fog (0/1)
//   c45-48  camera space -> world (the scene camera's transform)
float4   FogParams   : register(c9);
float4x4 WorldView   : register(c36);
float4x4 Proj        : register(c40);
float4   DepthParams : register(c44);
float4x4 ViewToWorld : register(c45);
#include "ParticleAir.hlsli"	// GeneralsX @bugfix dhaap 26/12/2026 (c49-c57)

struct VSIn
{
	float3 pos    : POSITION;
	float3 normal : NORMAL;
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
	float3 worldPos : TEXCOORD3;
	float3 local    : TEXCOORD4;	// billboard offset (xy), z = valid (0/1)
	float3 next     : TEXCOORD5;	// GeneralsX @feature dhaap 26/12/2026 flipbook blending: uv, share
	float4 air      : TEXCOORD6;	// GeneralsX @bugfix dhaap 26/12/2026 haze in front of the particle
	float2 right    : TEXCOORD7;	// GeneralsX @feature dhaap 28/12/2026 the sprite's +u axis in camera space (light vector sprites)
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

	o.worldPos = mul(ViewToWorld, viewPos).xyz;
	// GeneralsX @feature dhaap 28/12/2026 normal.z also carries the corner (4 x its index 0-3: top left, bottom left, bottom
	// right, top right): with the offset it gives the sprite's own axes, however the particle is turned
	float corner = floor(i.normal.z * 0.25 + 1e-3);
	float nz = i.normal.z - 4.0 * corner;
	bool blend = nz >= 2.0 && nz <= 3.01;	// 2 + share of the next flipbook cell (uv1)
	// Only the exact marker 1 counts (the normal of a vertex PointGroupClass did not write is left over data).
	float valid = ((abs(nz - 1.0) < 1e-3 || blend) && corner < 3.5 && abs(i.normal.x) < 2.0 && abs(i.normal.y) < 2.0) ? 1.0 : 0.0;
	o.local = float3(i.normal.xy * valid, valid);
	float sx = corner > 1.5 ? 1.0 : -1.0;
	float sy = (corner < 0.5 || corner > 2.5) ? 1.0 : -1.0;
	o.right = 0.5 * float2(sx * i.normal.x + sy * i.normal.y, sx * i.normal.y - sy * i.normal.x) * valid + float2(1.0 - valid, 0.0);

	o.uv = i.uv;
	o.next = blend ? float3(i.uv1, nz - 2.0) : float3(i.uv, 0.0);
	o.color = i.color;
	o.air = ParticleAir(viewPos.xyz);
	return o;
}
