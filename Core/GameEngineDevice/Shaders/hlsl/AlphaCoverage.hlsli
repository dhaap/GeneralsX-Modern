// GeneralsX @feature dhaap 30/11/2026 ModernFoliageAA: alpha sharpening for alpha-to-coverage cut-outs.
//
// With alpha-to-coverage the hardware turns the output alpha into an MSAA sample mask instead of the hard alpha test.
// Raw texture alpha gives wide partial-coverage bands (and the GPU's coverage dither shows as a screen-door pattern
// over leaves whose alpha is not 1 inside), so the alpha is re-centred on the alpha-test reference and steepened
// to about one screen pixel: interiors become fully opaque, the edge gets a one-pixel antialiased ramp, and the
// cut-out keeps the outline the alpha test would have produced (Golus, "Anti-aliased Alpha Test", 2017).
//
// c14 (SM3_PS_ALPHA_COVERAGE, written by ShaderClass only around alpha-tested, unblended draws while the option is
// on): x = on (0|1), y = alpha reference (0..1). x = 0 returns the alpha unchanged (old path).
float4 AlphaCoverageParams : register(c14);

float CoverageAlpha(float a)
{
	if (AlphaCoverageParams.x > 0.5)
		a = saturate((a - AlphaCoverageParams.y) / max(fwidth(a), 1.0 / 255.0) + 0.5);
	return a;
}
