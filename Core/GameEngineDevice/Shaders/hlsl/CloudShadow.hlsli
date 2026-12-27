// GeneralsX @feature dhaap 08/12/2026 ModernCloudShadows: moving cloud shadows, one shared lookup for every sun receiver.
// Included by ShadowCommon.hlsli (SunShadow() = shadow map visibility x CloudShade, so terrain, roads / bridges, MeshLit /
// MeshLitMat, water glint and the contact shadow suppression all agree), SoftParticleLitPS (ParticleSunShadow) and
// SunShaftsMaskPS (the shafts fade under a cloud). Only the sun term is shaded: ambient / sky light is untouched.
//
// The texture (W3DCloudShadows, generated at init) is a tiling cloud density field (0 = clear, 1 = cloud core), bound on the
// d3d9-only sampler s8 by the D3D9 bridge (the d3d8 stage cache ends at stage 7), wrap, trilinear. A point P is shaded by the
// cloud the sun ray through P meets on a horizontal layer at height h: xy = P.xy + (sun.xy / sun.z) * (h - P.z).
// c60 x = texture uv per world unit, yz = scroll offset (uv, wind), w = strength (0 = off: the factor is exactly 1)
// c61 xy = sun.xy / sun.z (horizontal shift per unit of height), z = layer height (world z), w = 0
// c62 x / y = coverage smoothstep (density -> shade), z = gap sun enhancement (ModernCloudGaps, 0 = off), w = 0
// (SunShadowMapClass::Apply_Receiver / Apply_Cloud_Shadow write them; nothing else uses c60-c62 or s8.)
sampler2D CloudShadowTex : register(s8);
#define CLOUD_SHADOW_TEX CloudShadowTex	// GeneralsX @feature dhaap 08/12/2026 ModernSky (SkyCommon.hlsli shares the sampler)
float4 CloudShadowA : register(c60);
float4 CloudShadowB : register(c61);
float4 CloudShadowC : register(c62);

// Fraction of the sun that reaches P (1 = clear sky, 1 - strength = under a cloud core). tex2Dlod: callers may sit in
// dynamic branches; the field is a few texels per hundred world units, magnified at every RTS zoom (no mips needed).
float CloudShade(float3 P)
{
	float2 xy = P.xy + CloudShadowB.xy * (CloudShadowB.z - P.z);
	float n = tex2Dlod(CloudShadowTex, float4(xy * CloudShadowA.x + CloudShadowA.yz, 0.0, 0.0)).r;
	float c = smoothstep(CloudShadowC.x, CloudShadowC.y, n);
	// GeneralsX @feature dhaap 11/12/2026 ModernCloudGaps: under a broken deck the gaps get a little more than clear-sky sun
	// (cloud-edge irradiance enhancement: light scattered off the surrounding cloud sides); z = 0 leaves the stock result
	return 1.0 - CloudShadowA.w * c + CloudShadowC.z * (1.0 - c);
}

// GeneralsX @feature dhaap 11/12/2026 ModernCloudGaps: cloud cover (0 = clear / gap, 1 = deck) over P along the sun ray,
// the same lookup as CloudShade without the strength (SunShaftsMaskPS applies its own air strength).
float CloudCover(float3 P)
{
	float2 xy = P.xy + CloudShadowB.xy * (CloudShadowB.z - P.z);
	float n = tex2Dlod(CloudShadowTex, float4(xy * CloudShadowA.x + CloudShadowA.yz, 0.0, 0.0)).r;
	return smoothstep(CloudShadowC.x, CloudShadowC.y, n);
}
