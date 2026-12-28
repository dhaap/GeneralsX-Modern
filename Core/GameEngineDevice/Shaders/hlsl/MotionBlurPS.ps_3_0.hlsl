// GeneralsX @feature dhaap 27/12/2026 ModernMotionBlur: camera + fast-object motion blur on the linear HDR scene, before the
// exposure / tonemap (W3DMotionBlur.cpp, W3DPostProcess::applyMotionBlur). One full-res pass, skipped on the CPU when nothing moves.
//
// Camera part: the velocity of a pixel is its reprojection into the previous frame's camera (camera depth prepass; the world is
// taken as static), scaled to the shutter. The threshold is taken off the length (a dead zone: slow scrolling stays sharp and
// the blur starts from zero without a step), the rest is capped. CAM_SAMPLES taps along the velocity, centred on the pixel, dithered per pixel and frame.
// Each tap is weighted by its own velocity and depth: a tap nearer than the pixel only counts as far as its own blur reaches,
// so a slow foreground never bleeds onto a fast background.
//
// Object part: up to MAX_OBJ fast objects (aircraft, missiles, shells, debris in the air) from the CPU, each a screen disc
// with a depth range and its own screen velocity. A pixel inside an object's swept capsule picks the nearest such object:
//  - pixels of the object itself take the object's velocity instead of the camera's (sharp while the camera follows it,
//    streaked when it crosses the view);
//  - background pixels keep their own (camera-blurred) colour and get the object's colour for the share of the taps along
//    the object's velocity that land on it (a translucent streak);
//  - the camera gather skips taps on the object, so a followed aircraft does not smear onto the blurred ground.
// "On the object" = inside its disc, within its depth range and (ModernGBuffer) a mesh pixel, so terrain never streaks.
//
// s0 = scene colour (linear filter, clamp), s1 = camera depth (point), s2 = G-buffer (point)
// c0 = (1/width, 1/height, width, height), c1 = depth reconstruction of this frame, c2 = of the previous frame
// c3 = (zfar, threshold px, slope, cap px): camera blur length = min((length - threshold) x slope, cap)
// c4-c6 = current view position -> previous view position rows (xyz rotation, w translation)
// c7 = (shutter scale: blur length = frame motion x this, dither phase, object count, debug (1 = velocity, 2 = object zones))
// c8 = G-buffer params (SceneAOCommon GBufValid; x = 0: no class test)
// c9 = bounding rectangle of all object capsules (min x, min y, max x, max y; pixels)
// c10 + 2i = (disc centre x, y px, disc radius px, view depth), c11 + 2i = (blur vector x, y px, depth tolerance, capsule radius px)
#include "SceneAOCommon.hlsli"

sampler2D SceneTex : register(s0);
sampler2D DepthTex : register(s1);
sampler2D GBufTex  : register(s2);
float4 Size      : register(c0);
float4 Recon     : register(c1);
float4 PrevRecon : register(c2);
float4 Params    : register(c3);
float4 M0        : register(c4);
float4 M1        : register(c5);
float4 M2        : register(c6);
float4 Misc      : register(c7);
float4 GBufParams : register(c8);
float4 ObjRect   : register(c9);
float4 O[32]     : register(c10);

#define CAM_SAMPLES 12
#define OBJ_SAMPLES 12
#define MAX_OBJ 16

// blur vector (pixels) of the static world at this uv / stored depth
float2 CamVelocity(float2 uv, float s)
{
	float3 P = SceneViewPos(Recon, Params.x, uv, s);
	float3 Q = float3(dot(M0.xyz, P) + M0.w, dot(M1.xyz, P) + M1.w, dot(M2.xyz, P) + M2.w);
	float2 prevUV = SceneViewToUV(PrevRecon, Q);
	float2 v = (uv - prevUV) * Size.zw * Misc.x;
	float len = length(v);
	float eff = min(max(len - Params.y, 0.0) * Params.z, Params.w);
	return (Q.z < -1.0) ? v * (eff / max(len, 1e-4)) : float2(0.0, 0.0);
}

float Dither(float2 px)
{
	// interleaved gradient noise, moved every frame
	float2 p = px + Misc.y * float2(5.588238, 3.117);
	return frac(52.9829189 * frac(dot(p, float2(0.06711056, 0.00583715))));
}

bool MeshAt(float2 uv, float s)
{
	if (GBufParams.x < 0.5)
		return true;
	float4 g = tex2Dlod(GBufTex, float4(uv, 0.0, 0.0));
	return GBufValid(g, s, GBufParams) && g.w > 0.6;
}

#define OBJ(i) if (i < n) { \
		float4 a = O[2 * i]; \
		float4 b = O[2 * i + 1]; \
		float2 pa = px - (a.xy - 0.5 * b.xy); \
		float t = saturate(dot(pa, b.xy) / max(dot(b.xy, b.xy), 1e-4)); \
		float2 dv = pa - b.xy * t; \
		if (dot(dv, dv) < b.w * b.w && a.w < oa.w) { oa = a; ob = b; } }

float4 main(float2 uv : TEXCOORD0) : COLOR
{
	float4 c0 = tex2Dlod(SceneTex, float4(uv, 0.0, 0.0));
	float s = SceneDepthAt(DepthTex, uv);
	float dC = s * Params.x;
	float2 px = uv * Size.zw;

	// --- nearest fast object whose swept capsule covers this pixel
	float4 oa = float4(0.0, 0.0, 0.0, 1e30);
	float4 ob = float4(0.0, 0.0, 0.0, 0.0);
	int n = (int)(Misc.z + 0.5);
	[branch] if (n > 0 && px.x > ObjRect.x && px.y > ObjRect.y && px.x < ObjRect.z && px.y < ObjRect.w)
	{
		OBJ(0) OBJ(1) OBJ(2) OBJ(3) OBJ(4) OBJ(5) OBJ(6) OBJ(7)
		OBJ(8) OBJ(9) OBJ(10) OBJ(11) OBJ(12) OBJ(13) OBJ(14) OBJ(15)
	}
	bool inZone = oa.w < 1e29;
	float r2 = oa.z * oa.z;
	bool centreObj = false;
	[branch] if (inZone)
	{
		float2 dc = px - oa.xy;
		centreObj = dot(dc, dc) < r2 && abs(dC - oa.w) < ob.z && MeshAt(uv, s);
	}

	float noise = Dither(px);

	// --- camera blur
	float3 cam = c0.rgb;
	float2 vC = CamVelocity(uv, s);
	float lC = length(vC);
	[branch] if (lC > 0.5 && !centreObj)
	{
		float3 acc = c0.rgb * 0.01;
		float wsum = 0.01;
		float soft = 1.0 / (0.03 * dC + 2.0);
		[unroll] for (int j = 0; j < CAM_SAMPLES; ++j)
		{
			float t = (j + noise) * (1.0 / CAM_SAMPLES) - 0.5;
			float2 pj = px + vC * t;
			float2 uvj = pj * Size.xy;
			float sj = SceneDepthAt(DepthTex, uvj);
			float dj = sj * Params.x;
			float lj = length(CamVelocity(uvj, sj));
			float dist = abs(t) * lC;
			float zf = saturate(0.5 + (dC - dj) * soft);	// 1: the tap is in front of this pixel
			float w = (1.0 - zf) + zf * saturate(0.5 * lj - dist + 1.0);
			float2 dj2 = pj - oa.xy;
			if (inZone && dot(dj2, dj2) < r2 && abs(dj - oa.w) < ob.z)
				w = 0.0;
			acc += tex2Dlod(SceneTex, float4(uvj, 0.0, 0.0)).rgb * w;
			wsum += w;
		}
		cam = acc / wsum;
	}

	// --- object blur
	float3 outc = cam;
	float lO = length(ob.xy);
	[branch] if (inZone && lO > 0.5)
	{
		float3 acc = float3(0.0, 0.0, 0.0);
		[unroll] for (int k = 0; k < OBJ_SAMPLES; ++k)
		{
			float t = (k + noise) * (1.0 / OBJ_SAMPLES) - 0.5;
			float2 pk = px + ob.xy * t;
			float2 uvk = pk * Size.xy;
			float sk = SceneDepthAt(DepthTex, uvk);
			float2 dk = pk - oa.xy;
			bool onObj = dot(dk, dk) < r2 && abs(sk * Params.x - oa.w) < ob.z && MeshAt(uvk, sk);
			float3 ck = tex2Dlod(SceneTex, float4(uvk, 0.0, 0.0)).rgb;
			acc += (onObj || centreObj) ? ck : cam;
		}
		outc = acc * (1.0 / OBJ_SAMPLES);
	}

	if (Misc.w > 0.5)
	{
		if (Misc.w < 1.5)
			outc = float3(0.5 + vC * 0.02, lC > 0.5 ? 0.6 : 0.0) * 0.5;
		else
			outc = lerp(c0.rgb * 0.4, centreObj ? float3(1.0, 0.1, 0.1) : (inZone ? float3(0.1, 0.4, 1.0) : c0.rgb * 0.4), 0.6);
	}
	return float4(outc, c0.a);
}
