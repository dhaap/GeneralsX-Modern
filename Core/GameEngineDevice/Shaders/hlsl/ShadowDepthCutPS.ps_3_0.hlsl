// GeneralsX @feature dhaap 27/12/2026 ModernVoxelDestruction: ShadowDepthPS for the meshes of a carved building. The carved
// volume (density atlas of W3DVoxelDestruction, as MeshLitMatCommon.hlsli VoxSample) is clipped, so an opening lets the sun
// through and what broke off casts no shadow. No edge noise here: the shadow filter is wider than the ragged edge.
//
// Constants:
//   c16    x = alpha test on (0/1), y = alpha reference (0..1)
//   c17    tiles across, tiles down, slices     c18    cells x, cells y
sampler2D BaseTex : register(s0);
sampler2D VoxTex  : register(s6);
float4 AlphaTest : register(c16);
float4 VoxTiles  : register(c17);
float4 VoxGrid   : register(c18);

float4 main(float2 uv : TEXCOORD0, float depth : TEXCOORD1, float3 g : TEXCOORD2) : COLOR
{
	float a = tex2D(BaseTex, uv).a;
	clip(lerp(1.0, a - AlphaTest.y, AlphaTest.x));
	float zf = clamp(g.z - 0.5, 0.0, VoxTiles.z - 1.0);
	float k0 = floor(zf);
	float k1 = min(k0 + 1.0, VoxTiles.z - 1.0);
	float2 xy = clamp(g.xy, 0.5, VoxGrid.xy - 0.5);
	float2 inv = 1.0 / (VoxTiles.xy * VoxGrid.xy);
	float r0 = floor((k0 + 0.5) / VoxTiles.x), r1 = floor((k1 + 0.5) / VoxTiles.x);
	float2 t0 = float2(k0 - r0 * VoxTiles.x, r0), t1 = float2(k1 - r1 * VoxTiles.x, r1);
	float d0 = tex2Dlod(VoxTex, float4((t0 * VoxGrid.xy + xy) * inv, 0.0, 0.0)).r;
	float d1 = tex2Dlod(VoxTex, float4((t1 * VoxGrid.xy + xy) * inv, 0.0, 0.0)).r;
	clip(0.5 - lerp(d0, d1, zf - k0));
	return float4(depth, depth, depth, 1.0);
}
