// GeneralsX @feature dhaap 30/11/2026 ModernBloom downsample (dual filter): level n -> level n+1 at half the size.
// Centre (x4) + 4 diagonal bilinear taps, / 8.  c0 = (1 / source width, 1 / source height, 0, 0)
sampler2D Src : register(s0);
float4 Texel : register(c0);

float4 main(float2 uv : TEXCOORD0) : COLOR
{
	float3 c = tex2D(Src, uv).rgb * 4.0;
	c += tex2D(Src, uv + Texel.xy * float2(-1.0, -1.0)).rgb;
	c += tex2D(Src, uv + Texel.xy * float2( 1.0, -1.0)).rgb;
	c += tex2D(Src, uv + Texel.xy * float2(-1.0,  1.0)).rgb;
	c += tex2D(Src, uv + Texel.xy * float2( 1.0,  1.0)).rgb;
	return float4(c * 0.125, 1.0);
}
