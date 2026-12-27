// GeneralsX @feature dhaap 30/11/2026 ModernSSR: screen-space reflections on map water (WaterSM3PS family, needs the
// ModernWaterDepth path: s6 camera depth, c30/c31). The reflected view ray (a calmer normal than the shading one) is marched
// in world space; each step is projected with the depth pass camera (c40-c42) and compared with the stored opaque depth
// (c43: world -> stored depth); a step just behind a stored surface is a hit, refined by a short binary search, and the
// opaque scene copy taken at the AO split (s4: terrain, objects, AO; no water/particles) is read there. Fades toward the
// screen edges, with ray length and for rays that leave the screen; misses keep the existing sky / reflection term.
//
// c39 x = on (0|1), y = max ray length (world), z = thickness (world), w = strength
// c40-c42 world -> clip rows x, y, w of the camera depth pass; c43 world -> stored depth (linear view depth / zfar)
// s4 = opaque scene copy (linear, clamp)
// uvDistort: offset of the colour lookup (ModernWaterSurface ripples, 0 otherwise)

sampler2D WaterOpaqueScene : register(s4);
float4 WaterSSROn   : register(c39);
float4 WaterSSRRowX : register(c40);
float4 WaterSSRRowY : register(c41);
float4 WaterSSRRowW : register(c42);
float4 WaterSSRDepth : register(c43);
// GeneralsX @feature dhaap 07/12/2026 ModernGBuffer: s5 = G-buffer (GBufCommon.hlsli layout), c48 = (on, absolute depth
// tolerance, relative tolerance, 0). A hit whose G-buffer normal faces away from the reflected ray is the back of a
// surface seen through the depth buffer (a false hit behind a hill top or roof): its confidence drops to 0. c48.x = 0: unchanged.
sampler2D WaterGBuf : register(s5);
float4 WaterGBufParams : register(c48);

float3 WaterGBufOctDecode(float2 o)
{
	float3 n = float3(o, 1.0 - abs(o.x) - abs(o.y));
	float t = saturate(-n.z);
	n.x += (n.x >= 0.0) ? -t : t;
	n.y += (n.y >= 0.0) ? -t : t;
	return normalize(n);
}

#define WATER_SSR_STEPS 16

float2 WaterSSRProject(float3 p)
{
	float4 p1 = float4(p, 1.0);
	float w = max(dot(WaterSSRRowW, p1), 1e-3);
	float2 ndc = float2(dot(WaterSSRRowX, p1), dot(WaterSSRRowY, p1)) / w;
	return ndc * WaterDepthMap.xy + WaterDepthMap.zw;
}

// Returns rgb = reflected opaque colour, a = confidence (0 = miss).
float4 WaterSSR(float3 worldPos, float3 rd, float2 pixel, float3 eye, float2 uvDistort)
{
	float jit = frac(dot(pixel, float2(0.0671, 0.00583)) * 52.9829);
	float maxDist = WaterSSROn.y;
	float zfar = WaterDepthOn.y;
	float prevT = 0.0;
	float hitT = -1.0;
	[unroll]
	for (int i = 0; i < WATER_SSR_STEPS; ++i)
	{
		float f = (i + jit) * (1.0 / WATER_SSR_STEPS);
		float t = maxDist * f * (0.25 + 0.75 * f);
		float3 p = worldPos + rd * t;
		float2 uv = WaterSSRProject(p);
		if (any(uv < 0.0) || any(uv > 1.0))
			break;
		float s = tex2Dlod(WaterSceneDepth, float4(uv, 0.0, 0.0)).r;
		float delta = (dot(WaterSSRDepth, float4(p, 1.0)) - s) * zfar;
		if (s < 0.9999 && delta > 0.0)
		{
			if (delta < WaterSSROn.z + 0.15 * t)
				hitT = t;
			break;
		}
		prevT = t;
	}
	if (hitT < 0.0)
		return float4(0.0, 0.0, 0.0, 0.0);

	// binary refinement between the last free step and the hit
	float lo = prevT, hi = hitT;
	[unroll]
	for (int j = 0; j < 4; ++j)
	{
		float mid = 0.5 * (lo + hi);
		float3 p = worldPos + rd * mid;
		float2 uv = WaterSSRProject(p);
		float s = tex2Dlod(WaterSceneDepth, float4(uv, 0.0, 0.0)).r;
		if (dot(WaterSSRDepth, float4(p, 1.0)) > s)
			hi = mid;
		else
			lo = mid;
	}
	float3 hp = worldPos + rd * hi;
	float2 huv = WaterSSRProject(hp);
	// the stored surface on the view ray through the hit: below the water plane (submerged bank, riverbed seen through
	// the water in the copy) it cannot be reflected
	float hs = tex2Dlod(WaterSceneDepth, float4(huv, 0.0, 0.0)).r;
	float hd = dot(WaterSSRDepth, float4(hp, 1.0));
	float surfZ = eye.z + (hp.z - eye.z) * (hs / max(hd, 1e-5));
	// GeneralsX @feature dhaap 30/11/2026 ModernWaterSurface: ripple distortion of the colour lookup (0 when off)
	float3 col = tex2Dlod(WaterOpaqueScene, float4(saturate(huv + uvDistort), 0.0, 0.0)).rgb;
	float2 e = min(huv, 1.0 - huv);
	float conf = saturate(min(e.x, e.y) * 10.0) * saturate((surfZ - worldPos.z - 0.5) * (1.0 / 3.0));
	float lr = hi / maxDist;
	conf *= 1.0 - lr * lr;
	[branch] if (WaterGBufParams.x > 0.5)
	{
		float4 g = tex2Dlod(WaterGBuf, float4(huv, 0.0, 0.0));
		if (g.w > 0.3 && abs(g.z - hs) < WaterGBufParams.y + WaterGBufParams.z * hs)
			conf *= saturate(0.35 - 3.0 * dot(WaterGBufOctDecode(g.xy), rd));
	}
	return float4(col, conf);
}
