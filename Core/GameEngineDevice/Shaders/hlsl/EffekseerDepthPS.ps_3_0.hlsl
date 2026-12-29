// GeneralsX @feature dhaap 29/12/2026 ModernEffekseer stage 2: the camera depth (linear, 0..1 of zfar) as the projected depth
// z / w that Effekseer's stock soft-particle code expects (W3DPostProcess::effekseerDepth).
sampler2D DepthTex : register(s0);
float4 Proj : register(c0);	// zfar, a, b: z / w = a + b / d

float4 main(float2 uv : TEXCOORD0) : COLOR
{
	float d = max(tex2Dlod(DepthTex, float4(uv, 0.0, 0.0)).r * Proj.x, 0.01);
	return float4(Proj.y + Proj.z / d, 0.0, 0.0, 1.0);
}
