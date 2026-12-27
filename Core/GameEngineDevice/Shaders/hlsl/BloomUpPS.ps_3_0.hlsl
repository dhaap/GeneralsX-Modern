// GeneralsX @feature dhaap 30/11/2026 ModernBloom upsample: 3x3 tent of level n+1, added (ONE/ONE blend) onto level n.
//   c0 = (1 / source width, 1 / source height, 0, 0), c1.x = weight of the coarser level
sampler2D Src : register(s0);
float4 Texel : register(c0);
float4 Up    : register(c1);

float4 main(float2 uv : TEXCOORD0) : COLOR
{
	float2 t = Texel.xy;
	float3 c = tex2D(Src, uv).rgb * 4.0;
	c += (tex2D(Src, uv + float2(-t.x, 0.0)).rgb + tex2D(Src, uv + float2(t.x, 0.0)).rgb +
		  tex2D(Src, uv + float2(0.0, -t.y)).rgb + tex2D(Src, uv + float2(0.0, t.y)).rgb) * 2.0;
	c += tex2D(Src, uv + float2(-t.x, -t.y)).rgb + tex2D(Src, uv + float2(t.x, -t.y)).rgb +
		 tex2D(Src, uv + float2(-t.x,  t.y)).rgb + tex2D(Src, uv + float2(t.x,  t.y)).rgb;
	return float4(c * (Up.x / 16.0), 1.0);
}
