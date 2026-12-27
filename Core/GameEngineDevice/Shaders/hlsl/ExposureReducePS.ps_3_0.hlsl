// GeneralsX @feature dhaap 07/12/2026 ModernHDR auto exposure, step 2: 8x reduction (64x64 -> 8x8). 16 bilinear taps on
// texel corners (each averages 2x2 texels) cover the 8x8 source block of this output texel; the sums are kept as averages.
//   c0 = (1 / source width, 1 / source height, 0, 0)
sampler2D Src : register(s0);
float4 Texel : register(c0);

float4 main(float2 uv : TEXCOORD0) : COLOR
{
	float2 acc = 0.0;
	for (int y = 0; y < 4; ++y)
	{
		for (int x = 0; x < 4; ++x)
		{
			acc += tex2D(Src, uv + (float2(x, y) * 2.0 - 3.0) * Texel.xy).rg;
		}
	}
	return float4(acc * (1.0 / 16.0), 0.0, 1.0);
}
