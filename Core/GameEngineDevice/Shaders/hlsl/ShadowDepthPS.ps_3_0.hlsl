// GeneralsX @feature dhaap 27/11/2026 Sun shadow map depth pass, pixel stage (Phase 2d, SunShadowMapClass).
// Writes the linear light depth into the R32F shadow map. Alpha-tested casters (fences, foliage cards) are
// clipped against the stage 0 texture alpha like the D3D alpha test (GREATEREQUAL reference).
//
// Constants:
//   c16    x = alpha test on (0/1), y = alpha reference (0..1)
sampler2D BaseTex : register(s0);
float4 AlphaTest : register(c16);

float4 main(float2 uv : TEXCOORD0, float depth : TEXCOORD1) : COLOR
{
	float a = tex2D(BaseTex, uv).a;
	clip(lerp(1.0, a - AlphaTest.y, AlphaTest.x));
	return float4(depth, depth, depth, 1.0);
}
