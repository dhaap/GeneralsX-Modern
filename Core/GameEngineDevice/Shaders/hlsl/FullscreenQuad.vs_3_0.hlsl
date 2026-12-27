// GeneralsX @feature dhaap 27/11/2026 Fullscreen-quad vertex shader for SM3 post-processing passes.
// Input: clip-space position (x,y in -1..1) and UV. c0.xy = D3D9 half-pixel offset (-1/w, +1/h).
float4 HalfPixel : register(c0);

struct VSOut
{
	float4 pos : POSITION;
	float2 uv  : TEXCOORD0;
};

VSOut main(float4 pos : POSITION, float2 uv : TEXCOORD0)
{
	VSOut o;
	o.pos = float4(pos.xy + HalfPixel.xy, 0.0, 1.0);
	o.uv = uv;
	return o;
}
