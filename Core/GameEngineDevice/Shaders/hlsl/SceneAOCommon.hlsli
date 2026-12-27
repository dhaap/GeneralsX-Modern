// GeneralsX @feature dhaap 30/11/2026 ModernAO shared helpers (SceneAOPS, SceneAOCompositePS).
// Depth: SceneDepthClass R32F target, linear view depth / zfar (1 = nothing drawn), sampled with point filtering.
// View position from a target uv and stored depth s: d = s * zfar, P = ((uv.x * R.x + R.y) * d, (uv.y * R.z + R.w) * d, -d).

float SceneDepthAt(sampler2D tex, float2 uv)
{
	return tex2Dlod(tex, float4(uv, 0.0, 0.0)).r;
}

float3 SceneViewPos(float4 recon, float zfar, float2 uv, float s)
{
	float d = s * zfar;
	return float3((uv.x * recon.x + recon.y) * d, (uv.y * recon.z + recon.w) * d, -d);
}

// GeneralsX @feature dhaap 30/11/2026 ModernContactShadows / ModernSSGI: view-space normal from the depth (per axis the
// neighbour with the smaller depth step, as SceneAOPS), facing the camera. px = one full-res texel in uv.
float3 SceneViewNormal(sampler2D tex, float4 recon, float zfar, float2 uv, float3 P, float2 px)
{
	float2 dx = float2(px.x, 0.0);
	float2 dy = float2(0.0, px.y);
	float3 Pr = SceneViewPos(recon, zfar, uv + dx, SceneDepthAt(tex, uv + dx));
	float3 Pl = SceneViewPos(recon, zfar, uv - dx, SceneDepthAt(tex, uv - dx));
	float3 Pd = SceneViewPos(recon, zfar, uv + dy, SceneDepthAt(tex, uv + dy));
	float3 Pu = SceneViewPos(recon, zfar, uv - dy, SceneDepthAt(tex, uv - dy));
	float3 ex = (abs(Pr.z - P.z) < abs(P.z - Pl.z)) ? (Pr - P) : (P - Pl);
	float3 ey = (abs(Pd.z - P.z) < abs(P.z - Pu.z)) ? (Pd - P) : (P - Pu);
	float3 N = normalize(cross(ex, ey));
	return (dot(N, P) > 0.0) ? -N : N;
}

// View position -> target uv (inverse of SceneViewPos).
float2 SceneViewToUV(float4 recon, float3 Q)
{
	float id = 1.0 / max(-Q.z, 1e-3);
	return float2((Q.x * id - recon.y) / recon.x, (Q.y * id - recon.w) / recon.z);
}

// GeneralsX @feature dhaap 07/12/2026 ModernGBuffer: real normals from the G-buffer (GBufCommon.hlsli
// layout, resolved RGBA16F, point sampled at the same uv as the depth). A texel is used only when a G-buffer writer covered
// it (w > 0.3) and its stored depth matches the camera depth prepass (otherwise a later non-writer draw covers it, or
// the pixel is water / fixed function / an MSAA edge mix): then the caller keeps the depth-reconstructed normal.
// gp = (on (0|1), absolute depth tolerance (stored units), relative tolerance, lowest accepted class (0.3 all, 0.55 meshes only))
// camX/Y/Z = camera -> world rows (xyz rotation); world -> view is the transpose.
float3 GBufOctDecode(float2 o)
{
	float3 n = float3(o, 1.0 - abs(o.x) - abs(o.y));
	float t = saturate(-n.z);
	n.x += (n.x >= 0.0) ? -t : t;
	n.y += (n.y >= 0.0) ? -t : t;
	return normalize(n);
}

bool GBufValid(float4 g, float s, float4 gp)
{
	return gp.x > 0.5 && g.w > max(0.3, gp.w) && abs(g.z - s) < gp.y + gp.z * s;
}

float3 GBufWorldToView(float3 nw, float4 camX, float4 camY, float4 camZ)
{
	return normalize(nw.x * camX.xyz + nw.y * camY.xyz + nw.z * camZ.xyz);
}

// View-space normal: the G-buffer's (facet normal) when valid, turned toward the camera like the reconstructed one (back
// faces of two-sided meshes), else Nfb.
float3 SceneGBufNormal(sampler2D gtex, float2 uv, float s, float3 P, float3 Nfb, float4 camX, float4 camY, float4 camZ, float4 gp)
{
	[branch] if (gp.x > 0.5)
	{
		float4 g = tex2Dlod(gtex, float4(uv, 0.0, 0.0));
		if (GBufValid(g, s, gp))
		{
			float3 N = GBufWorldToView(GBufOctDecode(g.xy), camX, camY, camZ);
			return (dot(N, P) > 0.0) ? -N : N;
		}
	}
	return Nfb;
}
