// GeneralsX @feature dhaap 30/11/2026 ModernAO: composite of ambient occlusion and depth cavity (W3DPostProcess,
// full resolution, before the colour grade).
// - AO: 4x4 bilateral upsample/blur of the half-res SceneAOPS result (box x depth similarity, so it does
//   not bleed across silhouettes); applied as lerp(1, ao, strength), a bit weaker on bright (sunlit) pixels.
// - Cavity: curvature from the depth Laplacian. 1/depth is linear in screen space across a plane, so per axis
//   (s_c/s_l - 1) + (s_c/s_r - 1) is 0 on planes, < 0 on convex edges and > 0 in concave creases; normalised by
//   the pixel angle it is independent of distance. Axes with a depth jump (silhouette) are ignored. Convex edges
//   get a subtle highlight, creases darken (Blender-style cavity), giving boxy models a worn/bevelled edge.
//
// s0 = scene colour (full res), s1 = scene depth (full res, point), s2 = AO (half res, point)
// c0 = (1/full width, 1/full height, half width, half height)
// c1 = (AO strength, cavity highlight, cavity darkening, debug: 1 = AO x cavity only, 2 = AO only, 3 = cavity only)
// c2 = (cavity step in full-res texels (integer: point taps on texel centres), 1 / (step * pixel angle), fade start depth (stored units), 1/fade range)
// c3 = (bilateral depth sharpness, cavity dead zone, cavity gain, wide cavity step in full-res texels (integer))
// GeneralsX @feature dhaap 30/11/2026 SCENE_AO_MULTIPLY (SceneAOMultiplyPS): no scene read; outputs (AO x cavity) / 2 for a
// 2x modulate blend (DESTCOLOR, SRCCOLOR) straight onto the (MSAA) scene target, drawn by RTS3DScene::Flush after the
// opaque geometry and before water/translucent/particles. No luma weighting there (c1.x is pre-weakened instead).
// GeneralsX @feature dhaap 30/11/2026 ModernContactShadows (SCENE_AO_MULTIPLY only): c4 = (contact strength, on (0|1), 0, 0);
// the half-res target's G channel (ContactShadowPS, 2x2 jitter) gets a 2x2 bilateral box (the inner texels of the AO
// 4x4 loop) and multiplies the result. c4.y = 0: the old AO multiply.
#include "SceneAOCommon.hlsli"

sampler2D SceneTex : register(s0);
sampler2D DepthTex : register(s1);
sampler2D AOTex    : register(s2);
float4 Size    : register(c0);
float4 Params  : register(c1);
float4 Params2 : register(c2);
float4 Params3 : register(c3);
#ifdef SCENE_AO_MULTIPLY
float4 ContactParams : register(c4);
#endif
// GeneralsX @feature dhaap 07/12/2026 ModernGBuffer: s3 = G-buffer, c5-c7 camera -> world rows, c8 = G-buffer params
// (SceneAOCommon.hlsli), c9 = (normal cavity gain, bilateral normal power, 0, 0). Where the centre and the four crisp cavity
// taps hold valid G-buffer normals, the crisp cavity scale is the divergence of the view-space normals (hard and bevelled
// model edges, thin parts the depth step cannot resolve) instead of the depth Laplacian; the AO upsample also weights the
// half-res taps by normal similarity (no AO bleeding across creases at equal depth). c8.x = 0: the old program's result.
sampler2D GBufTex : register(s3);
float4 GCamX : register(c5);
float4 GCamY : register(c6);
float4 GCamZ : register(c7);
float4 GBufParams : register(c8);
float4 GBufCavity : register(c9);

float CavityAxis(float sc, float sa, float sb, float scale)
{
	float ea = (sc / sa - 1.0) * scale;
	float eb = (sc / sb - 1.0) * scale;
	// a large one-sided step is a silhouette, not curvature
	return (max(abs(ea), abs(eb)) > 6.0) ? 0.0 : (ea + eb);
}

float4 main(float2 uv : TEXCOORD0) : COLOR
{
#ifdef SCENE_AO_MULTIPLY
	float sc = SceneDepthAt(DepthTex, uv);
	if (sc >= 0.9999)
		return float4(0.5, 0.5, 0.5, 1.0);
#else
	float3 c = tex2Dlod(SceneTex, float4(uv, 0.0, 0.0)).rgb;
	float sc = SceneDepthAt(DepthTex, uv);
	if (sc >= 0.9999)
		return float4(Params.w > 0.0 ? float3(1.0, 1.0, 1.0) : c, 1.0);
#endif

	// ---- AO: 4x4 bilateral upsample ----
	float2 invHalf = 2.0 * Size.xy;
	float2 hp = uv * Size.zw - 0.5;		// half-res texel coordinates (integers = texel centres)
	float2 base = floor(hp) - 1.0;
	float aoSum = 0.0;
	float wSum = 0.0;
	// GeneralsX @feature dhaap 07/12/2026 ModernGBuffer: centre normal for the bilateral weights
	bool gbufOn = GBufParams.x > 0.5;
	float3 gNc = float3(0.0, 0.0, 0.0);
	bool gValidC = false;
	[branch] if (gbufOn)
	{
		float4 g = tex2Dlod(GBufTex, float4(uv, 0.0, 0.0));
		gValidC = GBufValid(g, sc, GBufParams);
		gNc = GBufOctDecode(g.xy);
	}
#ifdef SCENE_AO_MULTIPLY
	float csSum = 0.0;
	float cwSum = 0.0;
#endif
	[unroll]
	for (int y = 0; y < 4; ++y)
	{
		[unroll]
		for (int x = 0; x < 4; ++x)
		{
			float2 t = base + float2(x, y);
			float2 tuv = (t + 0.5) * invHalf;
			float4 at = tex2Dlod(AOTex, float4(tuv, 0.0, 0.0));
			float a = at.r;
			float sd = SceneDepthAt(DepthTex, tuv - 0.5 * Size.xy);
			// box weights: the 4x4 block always holds each of SceneAOPS's 16 rotations once, so they cancel exactly
			float rel = abs(sd - sc) / sc * Params3.x;
			float w = 1.0 / (1.0 + rel * rel) + 1e-5;
			[branch] if (gValidC)
			{
				float4 gt = tex2Dlod(GBufTex, float4(tuv - 0.5 * Size.xy, 0.0, 0.0));
				if (GBufValid(gt, sd, GBufParams))
					w *= pow(saturate(dot(gNc, GBufOctDecode(gt.xy)) * 0.5 + 0.5), GBufCavity.y) + 1e-4;
			}
			aoSum += a * w;
			wSum += w;
#ifdef SCENE_AO_MULTIPLY
			if (x >= 1 && x <= 2 && y >= 1 && y <= 2)
			{
				float rel2 = rel * 2.0;	// sharper: crisp contact lines
				float cw = 1.0 / (1.0 + rel2 * rel2) + 1e-5;
				csSum += at.g * cw;
				cwSum += cw;
			}
#endif
		}
	}
	float ao = aoSum / wSum;

	// ---- cavity from the depth Laplacian ----
	// two scales: a crisp edge line plus a wider soft band that reads as a rounded bevel
	float2 st = Params2.x * Size.xy;
	float sl = SceneDepthAt(DepthTex, uv - float2(st.x, 0.0));
	float sr = SceneDepthAt(DepthTex, uv + float2(st.x, 0.0));
	float su = SceneDepthAt(DepthTex, uv - float2(0.0, st.y));
	float sdn = SceneDepthAt(DepthTex, uv + float2(0.0, st.y));
	float curv = -(CavityAxis(sc, sl, sr, Params2.y) + CavityAxis(sc, su, sdn, Params2.y));	// > 0 convex
	// GeneralsX @feature dhaap 07/12/2026 ModernGBuffer: normal divergence (view x right, y up; uv y down) when all taps are valid
	[branch] if (gValidC)
	{
		float4 gl = tex2Dlod(GBufTex, float4(uv - float2(st.x, 0.0), 0.0, 0.0));
		float4 gr = tex2Dlod(GBufTex, float4(uv + float2(st.x, 0.0), 0.0, 0.0));
		float4 gu = tex2Dlod(GBufTex, float4(uv - float2(0.0, st.y), 0.0, 0.0));
		float4 gd = tex2Dlod(GBufTex, float4(uv + float2(0.0, st.y), 0.0, 0.0));
		if (GBufValid(gl, sl, GBufParams) && GBufValid(gr, sr, GBufParams) && GBufValid(gu, su, GBufParams) && GBufValid(gd, sdn, GBufParams))
		{
			float3 nl = GBufWorldToView(GBufOctDecode(gl.xy), GCamX, GCamY, GCamZ);
			float3 nr = GBufWorldToView(GBufOctDecode(gr.xy), GCamX, GCamY, GCamZ);
			float3 nu = GBufWorldToView(GBufOctDecode(gu.xy), GCamX, GCamY, GCamZ);
			float3 nd = GBufWorldToView(GBufOctDecode(gd.xy), GCamX, GCamY, GCamZ);
			curv = ((nr.x - nl.x) + (nu.y - nd.y)) * GBufCavity.x;
		}
	}
	float2 st2 = Params3.w * Size.xy;
	float scale2 = Params2.y * Params2.x / Params3.w;
	float wl = SceneDepthAt(DepthTex, uv - float2(st2.x, 0.0));
	float wr = SceneDepthAt(DepthTex, uv + float2(st2.x, 0.0));
	float wu = SceneDepthAt(DepthTex, uv - float2(0.0, st2.y));
	float wd = SceneDepthAt(DepthTex, uv + float2(0.0, st2.y));
	curv = 0.55 * curv - 0.7 * (CavityAxis(sc, wl, wr, scale2) + CavityAxis(sc, wu, wd, scale2));
	float cav = clamp(curv * Params3.z, -1.0, 1.0);
	cav = sign(cav) * saturate((abs(cav) - Params3.y) / (1.0 - Params3.y));	// dead zone: mild terrain facets stay flat
	float fade = 1.0 - saturate((sc - Params2.z) * Params2.w);
	cav *= fade;
	float cavMul = 1.0 + (cav > 0.0 ? cav * Params.y : cav * Params.z);

#ifdef SCENE_AO_MULTIPLY
	float aoMul = lerp(1.0, ao, Params.x);
	float csMul = 1.0;
	if (ContactParams.y > 0.0)
		csMul = 1.0 - ContactParams.x * (1.0 - csSum / cwSum);
	return float4(0.5 * (aoMul * cavMul * csMul).xxx, 1.0);
#else
	float luma = dot(c, float3(0.2126, 0.7152, 0.0722));
	float aoMul = lerp(1.0, ao, Params.x * (1.0 - 0.35 * saturate(luma)));
	if (Params.w > 0.0)
	{
		float dbg = (Params.w > 2.5) ? cavMul : ((Params.w > 1.5) ? aoMul : aoMul * cavMul);
		return float4(saturate(float3(0.75, 0.75, 0.75) * dbg), 1.0);
	}
	return float4(c * (aoMul * cavMul), 1.0);
#endif
}
