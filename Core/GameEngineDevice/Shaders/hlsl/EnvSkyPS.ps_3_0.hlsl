// GeneralsX @feature dhaap 07/12/2026 ModernReflections: sky + far ground backdrop of an environment capture face, drawn
// before the scene (depth untouched) so directions that no geometry covers (sky, beyond the terrain window) hold an
// analytic sky gradient instead of a clear colour. Gamma-encoded output, like the scene drawn over it.
// c0-c2 = face major / u / v axes (cube space), c3 = zenith colour, c4 = horizon colour, c5 = far ground colour,
// c6 = xyz sun direction (towards the sun, cube space), w = sun glow strength, c7 = sun colour
#include "EnvCommon.hlsli"
float4 FaceMajor : register(c0);
float4 FaceU     : register(c1);
float4 FaceV     : register(c2);
float4 Zenith    : register(c3);
float4 Horizon   : register(c4);
float4 Ground    : register(c5);
float4 SunDir    : register(c6);
float4 SunCol    : register(c7);

float4 main(float2 uv : TEXCOORD0) : COLOR
{
	float3 d = normalize(FaceMajor.xyz + (uv.x * 2.0 - 1.0) * FaceU.xyz + (uv.y * 2.0 - 1.0) * FaceV.xyz);
	float z = d.z;	// cube space keeps world z
	float3 sky = lerp(Horizon.rgb, Zenith.rgb, sqrt(saturate(z)));
	float sd = saturate(dot(d, SunDir.xyz));
	float sd2 = sd * sd;
	float sd8 = sd2 * sd2;
	sd8 *= sd8;
	float sd64 = sd8 * sd8;
	sd64 *= sd64;
	sd64 *= sd64;
	sky += SunCol.rgb * ((sd8 * 0.12 + sd64 * 0.6) * SunDir.w);
	float3 col = (z >= 0.0) ? sky : lerp(Horizon.rgb, Ground.rgb, saturate(-z * 5.0));
	return float4(saturate(col), 1.0);
}
