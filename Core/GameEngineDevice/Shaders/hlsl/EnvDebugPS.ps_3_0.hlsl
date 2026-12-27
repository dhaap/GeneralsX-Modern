// GeneralsX @feature dhaap 07/12/2026 ModernReflections debug view (GX_ENV_DEBUG): the environment cube as an equirectangular
// panorama (u = azimuth around world z, v = elevation, top = up) at mip c0.x.
#include "EnvCommon.hlsli"
samplerCUBE Env : register(s0);
float4 Params : register(c0);

float4 main(float2 uv : TEXCOORD0) : COLOR
{
	float lon = (uv.x * 2.0 - 1.0) * 3.14159265;
	float lat = (0.5 - uv.y) * 3.14159265;
	float sl, cl, so, co;
	sincos(lat, sl, cl);
	sincos(lon, so, co);
	float3 w = float3(cl * co, cl * so, sl);
	float3 c = EnvCubeLod(Env, EnvCubeDir(w), Params.x).rgb;
	// horizon line marker
	c = (abs(lat) < 0.006) ? float3(1.0, 0.0, 0.0) : c;
	return float4(c, 1.0);
}
