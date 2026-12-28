// GeneralsX @feature dhaap 10/12/2026 ModernGroundCover (roadmap G1): instanced ground scatter (W3DGroundCover).
// Stream 0 = one procedural mesh (grass tuft, scrub, pebbles, small rock or twigs) in local units, z up, origin on the
// ground. Stream 1 = one record per instance (SM3 stream frequency instancing through the D3D9 bridge).
//
// Inputs (d3d8 registers -> d3d9 usage, see W3DGroundCover.cpp s_decl):
//   v0 POSITION  local position          v3 NORMAL   local normal
//   v5 COLOR0    rgb = albedo multiplier / 2, a = ambient occlusion
//   v7 TEXCOORD0 x = sway weight (0 root .. 1 tip), y = 1 hard (rock / twig) / 0 foliage
//   v8 TEXCOORD1 instance world position (on the terrain)
//   v6 COLOR1    instance tint (terrain colour under the instance, mixed per kind on the CPU)
//   v9 TEXCOORD2 instance x = scale (0 = faded out), y = cos(yaw), z = sin(yaw), w = phase (0..1)
//   v10 TEXCOORD3 instance xy = terrain normal xy, z = ground colour as r * 1024 + g * 32 + b (5 bits each)
// Constants:
//   c9      fog (start, end, 1/(end-start), enabled)          c20-22  wind (TreeWind.hlsli, ModernWind breeze)
//   c36-39  view                                              c40-43  projection
//   c44     x = range fog, y = sway gain (x the tree sway), z = flutter gain, w = ModernCoverGrounding ground tint (0 = off)
//   c45     shroud uv: xy = world offset, zw = scale (0 = no shroud)
//   c46     terrain ambient          c47-49 light ray of global light 0..2 (= -m_terrainLightPos)
//   c50-52  diffuse of global light 0..2          c53 x = hemi strength, y = foliage wrap, z = foliage transmission
//   c54     eye position
// Lighting runs per vertex (the items are a few pixels tall; this keeps the many small pixels cheap): the PS only adds
// the sun shadow, fog and shroud. HDR_LINEAR (GroundCoverHDRVS): the light sums in linear light.
#include "TreeWind.hlsli"
#include "Tonemap.hlsli"

float4   FogParams : register(c9);
float4x4 View      : register(c36);
float4x4 Proj      : register(c40);
float4   Misc      : register(c44);
float4   ShroudUV  : register(c45);
float4   Ambient   : register(c46);
float4   LightRay[3]  : register(c47);
float4   LightDiff[3] : register(c50);
float4   LightMisc : register(c53);
float4   EyePos    : register(c54);

struct VSIn
{
	float3 pos    : POSITION;
	float3 normal : NORMAL;
	float4 color  : COLOR0;
	float2 uv     : TEXCOORD0;
	float3 ipos   : TEXCOORD1;
	float4 itint  : COLOR1;
	float4 iparam : TEXCOORD2;
	float3 ignd   : TEXCOORD3;	// GeneralsX @feature dhaap 28/12/2026 ModernCoverGrounding: xy terrain normal, z ground colour (5:5:5)
};

struct VSOut
{
	float4 pos         : POSITION;
	float4 worldPosFog : TEXCOORD0;	// xyz world, w fog factor (1 = no fog)
	float4 normalHard  : TEXCOORD1;	// xyz world normal, w = 1 hard / 0 foliage
	float4 shroudAo    : TEXCOORD2;	// xy shroud uv, z = ambient occlusion, w = sway weight
	float4 albedo      : COLOR0;
	float3 ambFill     : TEXCOORD3;	// ambient + fill lights (albedo not applied)
	float3 sunLight    : TEXCOORD4;	// sun light 0 before the shadow
};

float NdotLWrap(float3 n, float3 l, float wrap)
{
	return saturate((dot(n, normalize(l)) + wrap) / (1.0 + wrap)) * length(l);
}

// Gusts as TreeWindOffset (same rolling waves, so grass and trees move together), plant-sized oscillation.
float3 GrassSway(float3 base, float h, float w, float phase)
{
	const float TWO_PI = 6.2831853;
	float2 dir = WindA.xy;
	float t = WindA.z;
	float along = dot(base.xy, dir);
	float across = dot(base.xy, float2(-dir.y, dir.x));
	float g = 0.5 + 0.32 * sin(along * 0.0045 - t * 0.47 + 2.0 * sin(across * 0.0031 + 0.7))
	              + 0.22 * sin(along * 0.0019 - t * 0.21 + across * 0.0023 + 1.3);
	g = saturate(g) * WindB.y + (1.0 - WindB.y) * 0.5;
	float per = lerp(1.1, 1.9, frac(phase * 7.31 + 0.17)) * WindB.z;	// grass swings faster than a tree crown
	float osc = sin(t * TWO_PI / per + phase * TWO_PI) + 0.3 * sin(t * 2.7 * TWO_PI / per + phase * 11.0);
	float bend = (WindB.x * (0.35 + 1.1 * g) + WindA.w * (0.45 + 0.9 * g) * osc) * Misc.y;
	float w2 = w * w;
	float3 off;
	off.xy = dir * (bend * h * w2);
	off.z = -0.5 * bend * bend * h * w2;
	off.xy += float2(-dir.y, dir.x) * (WindB.w * Misc.z * w2 * (0.4 + g) * sin(t * 6.1 + phase * TWO_PI * 3.0));
	return off;
}

VSOut main(VSIn i)
{
	VSOut o;
	float s = i.iparam.x;
	float c = i.iparam.y;
	float sn = i.iparam.z;
	float3 lp = i.pos * s;
	float3 wp = float3(lp.x * c - lp.y * sn, lp.x * sn + lp.y * c, lp.z) + i.ipos;
	float3 n = float3(i.normal.x * c - i.normal.y * sn, i.normal.x * sn + i.normal.y * c, i.normal.z);
	float hard = i.uv.y;
	if (hard < 0.5)
		wp += GrassSway(i.ipos, s, i.uv.x, i.iparam.w);

	float4 viewPos = mul(View, float4(wp, 1.0));
	o.pos = mul(Proj, viewPos);
	float depth = lerp(abs(viewPos.z), length(viewPos.xyz), Misc.x);
	float fog = lerp(1.0, saturate((FogParams.y - depth) * FogParams.z), FogParams.w);
	o.worldPosFog = float4(wp, fog);
	o.normalHard = float4(n, hard);
	o.shroudAo = float4((wp.xy + ShroudUV.xy) * ShroudUV.zw, i.color.a, i.uv.x);
	o.albedo = float4(saturate(i.color.rgb * 2.0 * i.itint.rgb), 1.0);
	// GeneralsX @feature dhaap 28/12/2026 ModernCoverGrounding (c44.w > 0): the foot of a stone or plant takes the colour of
	// the ground it sits in (dust and sand piled against it), fading out over the lower part of the mesh, so the piece
	// does not end in a hard silhouette of another colour. Stones by local height, plants by the root-to-tip weight.
	if (Misc.w > 0.0)
	{
		float g = i.ignd.z;
		float gb = fmod(g, 32.0);
		float g1 = floor(g / 32.0);
		float gg = fmod(g1, 32.0);
		float3 ground = float3(floor(g1 / 32.0), gg, gb) / 31.0;
		float foot = hard > 0.5 ? saturate(1.0 - i.pos.z / 0.28) : saturate(1.0 - i.uv.x * 2.5);
		o.albedo.rgb = lerp(o.albedo.rgb, ground * 0.95, foot * foot * Misc.w);
	}

	float3 N = normalize(n);
	float foliage = 1.0 - hard;
	float wrap = LightMisc.y * foliage;
	float ao = i.color.a;
	float hemi = 1.0 - LightMisc.x * (1.0 - saturate(N.z));
	float3 V = normalize(EyePos.xyz - wp);
	float trans = LightMisc.z * foliage * i.uv.x * pow(saturate(dot(-V, normalize(LightRay[0].xyz))), 3.0);
	float directAo = lerp(1.0, ao, 0.6);	// dense tufts also shade the direct light near the roots
	o.ambFill = GXLIN(Ambient.rgb) * hemi * ao +
		(GXLIN(LightDiff[1].rgb) * NdotLWrap(N, LightRay[1].xyz, wrap) + GXLIN(LightDiff[2].rgb) * NdotLWrap(N, LightRay[2].xyz, wrap)) * directAo;
	o.sunLight = GXLIN(LightDiff[0].rgb) * (NdotLWrap(N, LightRay[0].xyz, wrap) + trans) * directAo;
	return o;
}
