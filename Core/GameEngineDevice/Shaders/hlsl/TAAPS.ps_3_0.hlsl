// GeneralsX @feature dhaap 07/12/2026 ModernTAA: temporal accumulation of the opaque scene at the AO split
// (W3DTemporalAA.cpp). The opaque world is drawn with a sub-pixel projection jitter (Halton 2,3, 8 phases); this pass blends the
// current resolved frame with the reprojected history:
//  - reprojection from the camera depth prepass + the previous frame's (unjittered) camera: the world is static, so the camera
//    motion is the whole motion (moving units are handled by the rejections below); the motion of the nearest depth in the
//    3x3 neighbourhood is used (edges of foreground objects carry their own motion);
//  - Catmull-Rom history fetch (5 bilinear taps), so the history does not blur over time;
//  - neighbourhood clip in YCoCg (mean +- gamma sigma, inside the min/max box): history colours that the current neighbourhood
//    cannot explain (a unit moved away, an explosion flash ended) are pulled to the current frame -> little ghosting;
//  - depth rejection: the history alpha stores the view depth of its pixel; a reprojected point whose expected depth does not
//    match (disocclusion, a unit that moved) restarts from the current frame;
//  - material-class rejection (ModernGBuffer): the sign of the stored depth marks mesh pixels (units, buildings) vs terrain;
//    a pixel that changes class (a unit drove onto / off it) restarts from the current frame;
//  - luminance-weighted blend (1 / (1 + luma)) so bright specular / explosion pixels do not dominate.
// Water, translucent meshes, particles and the UI are drawn after this pass without jitter and never enter the history.
//
// s0 = current scene (resolved copy, point), s1 = history (linear), s2 = camera depth (point), s3 = G-buffer (point)
// c0 = (1/width, 1/height, width, height), c1 = depth reconstruction (SceneAOCommon.hlsli)
// c2 = (zfar, history valid (0|1), current weight, current weight when the history was clipped hard)
// c3-c6 = current view position -> previous clip rows (x, y, z, w)
// c7 = (relative depth tolerance, absolute depth tolerance (world), clip gamma, debug (1 = rejection mask, 2 = motion))
// c8 = G-buffer params (GBufCommon / SceneAOCommon GBufValid; x = 0: no class rejection)
// c9 = camera viewport in the target (width / target width, height / target height, x / target width, y / target height)
#include "SceneAOCommon.hlsli"

sampler2D CurTex   : register(s0);
sampler2D HistTex  : register(s1);
sampler2D DepthTex : register(s2);
sampler2D GBufTex  : register(s3);
float4 Size   : register(c0);
float4 Recon  : register(c1);
float4 Params : register(c2);
float4 PrevX  : register(c3);
float4 PrevY  : register(c4);
float4 PrevZ  : register(c5);
float4 PrevW  : register(c6);
float4 Reject : register(c7);
float4 GBufParams : register(c8);
float4 Viewport : register(c9);	// NDC -> target uv: uv = (ndc * (0.5, -0.5) + 0.5) * xy + zw (the camera viewport inside the target)

float3 ToYCoCg(float3 c)
{
	return float3(dot(c, float3(0.25, 0.5, 0.25)), dot(c, float3(0.5, 0.0, -0.5)), dot(c, float3(-0.25, 0.5, -0.25)));
}

float3 FromYCoCg(float3 c)
{
	return float3(c.x + c.y - c.z, c.x + c.z, c.x - c.y - c.z);
}

// Catmull-Rom history fetch from 5 bilinear taps (corners dropped, weights renormalised)
float3 HistoryCR(float2 uv)
{
	float2 pos = uv * Size.zw;
	float2 t1 = floor(pos - 0.5) + 0.5;
	float2 f = pos - t1;
	float2 w0 = f * (-0.5 + f * (1.0 - 0.5 * f));
	float2 w1 = 1.0 + f * f * (-2.5 + 1.5 * f);
	float2 w2 = f * (0.5 + f * (2.0 - 1.5 * f));
	float2 w3 = f * f * (-0.5 + 0.5 * f);
	float2 w12 = w1 + w2;
	float2 t0 = (t1 - 1.0) * Size.xy;
	float2 t3 = (t1 + 2.0) * Size.xy;
	float2 t12 = (t1 + w2 / w12) * Size.xy;
	float3 c = tex2Dlod(HistTex, float4(t12.x, t0.y, 0.0, 0.0)).rgb * (w12.x * w0.y) +
		tex2Dlod(HistTex, float4(t0.x, t12.y, 0.0, 0.0)).rgb * (w0.x * w12.y) +
		tex2Dlod(HistTex, float4(t12.x, t12.y, 0.0, 0.0)).rgb * (w12.x * w12.y) +
		tex2Dlod(HistTex, float4(t3.x, t12.y, 0.0, 0.0)).rgb * (w3.x * w12.y) +
		tex2Dlod(HistTex, float4(t12.x, t3.y, 0.0, 0.0)).rgb * (w12.x * w3.y);
	float wsum = w12.x * w0.y + w0.x * w12.y + w12.x * w12.y + w3.x * w12.y + w12.x * w3.y;
	return max(c / wsum, 0.0);
}

float4 main(float2 uv : TEXCOORD0) : COLOR
{
	// --- current neighbourhood statistics (YCoCg) and the nearest depth of the 3x3
	float3 cur = tex2Dlod(CurTex, float4(uv, 0.0, 0.0)).rgb;
	float3 cy = ToYCoCg(cur);
	float3 m1 = cy;
	float3 m2 = cy * cy;
	float3 bmin = cy;
	float3 bmax = cy;
	float sC = SceneDepthAt(DepthTex, uv);
	float sNear = sC;
	float2 uvNear = uv;
	[unroll] for (int k = 0; k < 8; ++k)
	{
		float2 o = (k == 0) ? float2(-1.0, 0.0) : (k == 1) ? float2(1.0, 0.0) : (k == 2) ? float2(0.0, -1.0) :
			(k == 3) ? float2(0.0, 1.0) : (k == 4) ? float2(-1.0, -1.0) : (k == 5) ? float2(1.0, -1.0) :
			(k == 6) ? float2(-1.0, 1.0) : float2(1.0, 1.0);
		float2 uvk = uv + o * Size.xy;
		float3 y = ToYCoCg(tex2Dlod(CurTex, float4(uvk, 0.0, 0.0)).rgb);
		m1 += y;
		m2 += y * y;
		bmin = min(bmin, y);
		bmax = max(bmax, y);
		float sk = SceneDepthAt(DepthTex, uvk);
		if (sk < sNear)
		{
			sNear = sk;
			uvNear = uvk;
		}
	}

	// --- reprojection of the nearest surface (camera motion only: the world is static)
	float3 Pn = SceneViewPos(Recon, Params.x, uvNear, sNear);
	float4 pn = float4(Pn, 1.0);
	float4 clipN = float4(dot(PrevX, pn), dot(PrevY, pn), dot(PrevZ, pn), dot(PrevW, pn));
	float2 prevN = (clipN.xy / max(clipN.w, 1e-4) * float2(0.5, -0.5) + 0.5) * Viewport.xy + Viewport.zw;
	float2 prevUV = uv + (prevN - uvNear);

	// expected previous view depth of this pixel's own surface
	float3 Pc = SceneViewPos(Recon, Params.x, uv, sC);
	float4 pc = float4(Pc, 1.0);
	float expD = dot(PrevW, pc);
	float dC = -Pc.z;

	// mesh / not-mesh class of this pixel (G-buffer, when present)
	float meshNow = 0.0;
	[branch] if (GBufParams.x > 0.5)
	{
		float4 g = tex2Dlod(GBufTex, float4(uv, 0.0, 0.0));
		meshNow = (GBufValid(g, sC, GBufParams) && g.w > 0.6) ? 1.0 : 0.0;
	}

	bool onScreen = all(prevUV >= 0.0) && all(prevUV <= 1.0) && clipN.w > 0.0;
	// the 2x2 history texels around the reprojected point (point-fetched: the stored depth / class is not filtered); the
	// history is kept when any of them matches the expected depth of this pixel's surface or of the nearest surface of the 3x3
	// (with the jitter an edge pixel alternates between the two; testing only one made static edges flicker)
	float expN = clipN.w;
	float2 t00 = (floor(prevUV * Size.zw - 0.5) + 0.5) * Size.xy;
	bool depthOk = false;
	bool classOk = GBufParams.x < 0.5;
	[unroll] for (int j = 0; j < 4; ++j)
	{
		float2 tj = t00 + float2((j == 1 || j == 3) ? Size.x : 0.0, (j >= 2) ? Size.y : 0.0);
		float a = tex2Dlod(HistTex, float4(tj, 0.0, 0.0)).a;
		float hd = abs(a);
		bool dOk = abs(hd - expD) < Reject.x * expD + Reject.y || abs(hd - expN) < Reject.x * expN + Reject.y;
		depthOk = depthOk || dOk;
		classOk = classOk || (dOk && ((a < 0.0) == (meshNow > 0.5)));
	}
	bool useHist = Params.y > 0.5 && onScreen && depthOk && classOk && sC < 0.9999;

	float3 hist = HistoryCR(prevUV);

	// --- neighbourhood clip (variance box inside the min/max box), towards the box centre
	float3 mean = m1 * (1.0 / 9.0);
	float3 sigma = sqrt(max(m2 * (1.0 / 9.0) - mean * mean, 0.0));
	float3 lo = max(bmin, mean - Reject.z * sigma);
	float3 hi = min(bmax, mean + Reject.z * sigma);
	float3 hy = ToYCoCg(hist);
	float3 centre = 0.5 * (lo + hi);
	float3 ext = max(0.5 * (hi - lo), 1e-4);
	float3 dv = hy - centre;
	float3 a = abs(dv / ext);
	float ma = max(a.x, max(a.y, a.z));
	float3 hyc = (ma > 1.0) ? centre + dv / ma : hy;
	// a history colour far outside the neighbourhood (moving object, flash) also takes more of the current frame
	float wCur = lerp(Params.z, Params.w, saturate((ma - 1.0) * 0.5));
	float3 histC = FromYCoCg(hyc);

	wCur = useHist ? wCur : 1.0;
	float wc = wCur / (1.0 + cy.x);
	float wh = (1.0 - wCur) / (1.0 + ToYCoCg(histC).x);
	float3 outC = (cur * wc + histC * wh) / max(wc + wh, 1e-5);

	if (Reject.w > 0.5)
	{
		// debug: 1 = rejection (red: depth, blue: class, magenta: off screen / no history, green = accumulated), 2 = motion
		if (Reject.w < 1.5)
			outC = lerp(outC * 0.5, useHist ? float3(0.0, 0.6, 0.0) :
				(!depthOk ? float3(1.0, 0.0, 0.0) : (!classOk ? float3(0.0, 0.2, 1.0) : float3(0.8, 0.0, 0.8))), 0.5);
		else
			outC = float3(0.5 + (prevUV - uv) * Size.zw * 0.05, 0.0);
	}
	// alpha: this pixel's view depth, negative on meshes (read back next frame for the rejections)
	return float4(outC, (meshNow > 0.5) ? -dC : dC);
}
