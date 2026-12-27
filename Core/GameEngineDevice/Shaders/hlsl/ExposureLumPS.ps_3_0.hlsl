// GeneralsX @feature dhaap 07/12/2026 ModernHDR auto exposure, step 1: RGBA16F scene -> 64x64 weighted log2 luminance.
// Each output texel averages a 4x4 grid of bilinear taps over its screen cell. Centre-weighted metering; the bottom of
// the screen (behind the control bar) and the top edge count less.
//   c0 = (1 / 64, 1 / 64, 0, 0): output texel size in uv
//   r = weight x log2(luminance), g = weight
// GeneralsX @bugfix dhaap 24/12/2026 the fog of war is not a dark scene: the shroud's factor is taken out of the metered
// luminance and unexplored ground does not count, so panning into fogged areas no longer brightens the view.
//   s1 = scene depth, s2 = shroud texture, c1 = depth reconstruction, c2.x = zfar, c10-c12 (ShroudView.hlsli)
#include "HDRCommon.hlsli"
#include "SceneAOCommon.hlsli"
#include "ShroudView.hlsli"
sampler2D Scene : register(s0);
sampler2D DepthTex : register(s1);
sampler2D ShroudTex : register(s2);
float4 Cell : register(c0);
float4 Recon : register(c1);
float4 Depth : register(c2);

float4 main(float2 uv : TEXCOORD0) : COLOR
{
	float acc = 0.0;
	float gain = 1.0;	// undoes the shroud's factor on the encoded colour
	float known = 1.0;
	[branch] if (ShroudP.x > 0.5)
	{
		float s = SceneDepthAt(DepthTex, uv);
		if (s < 0.9999)
		{
			float shroud = ShroudLevelAt(ShroudTex, SceneViewPos(Recon, Depth.x, uv, s));
			gain = 1.0 / max(shroud, 0.1);
			known = smoothstep(0.3, 0.9, shroud * ShroudP.y);
		}
	}
	for (int y = 0; y < 4; ++y)
	{
		for (int x = 0; x < 4; ++x)
		{
			float2 o = (float2(x, y) - 1.5) * 0.25 * Cell.xy;
			float l = HDRLuma(SceneToLinear(tex2Dlod(Scene, float4(uv + o, 0.0, 0.0)).rgb * gain));
			acc += log2(max(l, 1e-4));
		}
	}
	float2 d = (uv - float2(0.5, 0.45)) * float2(1.0, 1.3);
	float w = saturate(1.0 - dot(d, d) * 1.6) + 0.05;
	w *= (uv.y > 0.78) ? 0.25 : 1.0;
	acc *= 1.0 / 16.0;
	w *= known;
	return float4(acc * w, w, 0.0, 1.0);
}
