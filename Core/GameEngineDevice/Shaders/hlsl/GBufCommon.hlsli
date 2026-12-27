// GeneralsX @feature dhaap 07/12/2026 ModernGBuffer: G-buffer-lite output of the SM3 lighting shaders.
// The *GBuf twins (#define GBUF_OUT) also write COLOR1 into the RGBA16F normal target that W3DPostProcess binds as
// render target 1 (D3D9 bridge) while the opaque world renders:
//   xy = octahedral world-space normal of the rasterized triangle (cross(ddx(P), ddy(P)), turned to the vertex normal's
//        side): the true facet the depth buffer holds, also on 1-2 pixel thin parts and at edges, where a normal rebuilt
//        from neighbouring depth texels mixes surfaces. Not the smoothed vertex normal (ModernMeshSmoothing tilts it on flat
//        walls, which made the flat neighbourhood look occluding) and not the detail bump.
//   z  = stored scene depth of the pixel (linear view depth / zfar, SceneDepthClass convention), so consumers can tell
//        whether the normal still belongs to the surface in the camera depth prepass (a later fixed-function draw on top
//        leaves a stale normal with another depth -> depth-reconstructed normal instead)
//   w  = material class: 0 = no normal (clear value), 0.4 = terrain, 0.7 = mesh, up to 1.0 = metal mesh (MeshLitMat)
// Without GBUF_OUT the macros expand to the old "float4 main(PSIn i) : COLOR ... return c;" (binaries unchanged).
#ifdef GBUF_OUT
float4 GBufDepthRow : register(c13);	// world -> stored depth row (W3DPostProcess::beginGBuffer, sent per draw by DX8Wrapper)

struct GXPSOut
{
	float4 c0 : COLOR0;
	float4 c1 : COLOR1;
};

float2 GBufOctEncode(float3 n)
{
	n *= 1.0 / max(abs(n.x) + abs(n.y) + abs(n.z), 1e-6);
	float2 s = float2(n.x >= 0.0 ? 1.0 : -1.0, n.y >= 0.0 ? 1.0 : -1.0);
	return (n.z >= 0.0) ? n.xy : (1.0 - abs(n.yx)) * s;
}

float4 GBufEncode(float3 Nw, float3 Pw, float cls)
{
	float3 Nf = cross(ddx(Pw), ddy(Pw));
	float l2 = dot(Nf, Nf);
	Nf = (l2 > 1e-12) ? Nf * rsqrt(l2) : Nw;
	Nf = (dot(Nf, Nw) < 0.0) ? -Nf : Nf;
	return float4(GBufOctEncode(Nf), dot(GBufDepthRow, float4(Pw, 1.0)), cls);
}

#define GX_PS_MAIN GXPSOut main(PSIn i)
#define GX_PS_RETURN(c, N, P, cls) { GXPSOut o_; o_.c0 = (c); o_.c1 = GBufEncode((N), (P), (cls)); return o_; }
#else
#define GX_PS_MAIN float4 main(PSIn i) : COLOR
#define GX_PS_RETURN(c, N, P, cls) return (c);
#endif
