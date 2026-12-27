// GeneralsX @feature dhaap 08/12/2026 ModernHeatHaze: half-res distortion mask (W3DPostProcess::applyHeatHaze).
// Sources come from W3DHeatHaze, projected on the CPU with the camera of the depth prepass. All lengths in full-res pixels.
// - Haze columns (fires, exhausts, explosions): a soft capsule from the base B along the projected world-up axis U,
//   widening a little upward, strongest low in the column and fading out at the top. Output: shimmer amplitude (px).
// - Rings (shockwaves): a smooth radial band; output: radial offset vector (px).
// Depth-aware: a pixel nearer to the camera than the source (minus a margin) is not distorted, so units / buildings in
// front of a fire stay sharp; only what is behind the hot air shimmers.
//
// s0 = scene depth (linear view depth / zfar, point, clamp)
// c0 = (full width, full height, 0, 0)
// c1 + 2i  = haze i: (B.x, B.y, U.x, U.y)          (px)
// c2 + 2i  = haze i: (half width px, amplitude px, source depth, 1 / depth margin)
// c33 + 2i = ring i: (C.x, C.y, band radius px, 1 / band half width px)
// c34 + 2i = ring i: (amplitude px, source depth, 1 / depth margin, 0)
// out: rg = ring offset / 16 px * 0.5 + 0.5, b = shimmer amplitude / 8 px, a = 1

sampler2D DepthTex : register(s0);
float4 Size     : register(c0);
float4 H[32]    : register(c1);
float4 R[8]     : register(c33);

float HazeTerm(float2 p, float depth, float4 a, float4 b)
{
	float2 v = p - a.xy;
	float L2 = dot(a.zw, a.zw) + 1e-3;
	float t = dot(v, a.zw) / L2;
	float tc = saturate(t);
	float lat = length(v - a.zw * tc);
	float w = max(b.x * (1.0 + 0.5 * tc), 1.0);
	float radial = saturate(1.0 - lat / w);
	radial *= radial;
	float along = smoothstep(-0.3, 0.12, t) * (1.0 - smoothstep(0.45, 1.0, t));
	float dz = saturate((depth - b.z) * b.w + 1.0);
	return b.y * radial * along * dz;
}

float2 RingTerm(float2 p, float depth, float4 a, float4 b)
{
	float2 q = p - a.xy;
	float dist = length(q) + 1e-3;
	float band = saturate(1.0 - abs(dist - a.z) * a.w);
	band = band * band * (3.0 - 2.0 * band);
	float dz = saturate((depth - b.y) * b.z + 1.0);
	return q * (b.x * band * dz / dist);
}

#define HAZE(i) haze += HazeTerm(p, depth, H[2 * i], H[2 * i + 1]);
#define RING(i) off += RingTerm(p, depth, R[2 * i], R[2 * i + 1]);

float4 main(float2 uv : TEXCOORD0) : COLOR
{
	float2 p = uv * Size.xy;
	float depth = tex2Dlod(DepthTex, float4(uv, 0.0, 0.0)).r;
	float haze = 0.0;
	float2 off = float2(0.0, 0.0);
	HAZE(0) HAZE(1) HAZE(2) HAZE(3) HAZE(4) HAZE(5) HAZE(6) HAZE(7)
	HAZE(8) HAZE(9) HAZE(10) HAZE(11) HAZE(12) HAZE(13) HAZE(14) HAZE(15)
	RING(0) RING(1) RING(2) RING(3)
	return float4(saturate(off / 16.0 * 0.5 + 0.5), saturate(haze / 8.0), 1.0);
}
