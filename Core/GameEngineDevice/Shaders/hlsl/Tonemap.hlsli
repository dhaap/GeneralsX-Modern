// GeneralsX @feature dhaap 30/11/2026 ModernTonemap: shared filmic highlight shoulder for the SM3 lighting shaders
// (MeshLitPS family, MeshLitMat family, TerrainSM3PS family, WaterSM3PS family).
//
// The back buffer stays A8R8G8B8, so the curve has to run inside the lighting shaders, before the 8-bit write:
// with the option on the shaders keep the lighting headroom (no inner saturate) and compress it here, so sun-facing
// walls and roofs roll off towards white instead of clipping flat, and specular / reflection added on bright faces
// stays visible. Below the knee the curve is the identity (dark and mid tones match the old path exactly).
//
//   x <= knee : y = x
//   x >  knee : y = knee + s * g(u),  s = 1 - knee,  u = (x - knee) / s,  g(u) = u (1 + u / uw^2) / (1 + u)
//               (extended Reinhard on the excess: g(0) = 0, g'(0) = 1 so the knee is C1, g(uw) = 1 at the white
//               point W, uw = (W - knee) / s)
// Applied per channel (highlights desaturate towards white, filmic) and on the max channel (hue kept), blended.
//
// c15 (SM3_PS_TONEMAP, set once per frame by RTS3DScene::Render): x = on (0|1), y = knee, z = white point,
// w = hue preservation (0 = per channel, 1 = max channel). x = 0 gives exactly the old saturate() results.
float4 TonemapParams : register(c15);

float TonemapShoulder1(float x, float knee, float s, float invUw2)
{
	float u = max(x - knee, 0.0) / s;
	return min(x, knee) + s * (u * (1.0 + u * invUw2) / (1.0 + u));
}

float3 TonemapShoulder3(float3 x, float knee, float s, float invUw2)
{
	float3 u = max(x - knee, 0.0) / s;
	return min(x, knee) + s * (u * (1.0 + u * invUw2) / (1.0 + u));
}

float3 ApplyTonemap(float3 c)
{
	c = max(c, 0.0);
	float knee = TonemapParams.y;
	float s = 1.0 - knee;
	float uw = (TonemapParams.z - knee) / s;
	float invUw2 = 1.0 / (uw * uw);
	float3 perChannel = TonemapShoulder3(c, knee, s, invUw2);
	float m = max(c.r, max(c.g, c.b));
	float3 maxChannel = c * (TonemapShoulder1(m, knee, s, invUw2) / max(m, 1e-4));
	return saturate(lerp(perChannel, maxChannel, TonemapParams.w));
}

// Final colour of a lit surface: the curve when ModernTonemap is on, the old hard clamp otherwise.
float3 TonemapFinal(float3 c)
{
	return (TonemapParams.x > 0.5) ? ApplyTonemap(c) : saturate(c);
}

// Same, for shaders that did not clamp before fog (terrain, water): off leaves the colour untouched.
float3 TonemapOptional(float3 c)
{
	return (TonemapParams.x > 0.5) ? ApplyTonemap(c) : c;
}

// Intermediate light sums: keep headroom for the curve when on (bounded so a stray light cannot reach infinity),
// the old saturate otherwise.
float3 TonemapHeadroom(float3 c)
{
	return (TonemapParams.x > 0.5) ? clamp(c, 0.0, 4.0) : saturate(c);
}

// GeneralsX @feature dhaap 07/12/2026 ModernHDR, HDR_LINEAR shader variants (*HDRPS):
// the lighting shaders run in linear light and write a gamma-encoded HDR value into the RGBA16F scene target.
//  - colour textures are read with sRGB decode (D3D9 bridge sampler state, set by DX8Wrapper for these programs only),
//    so tex2D returns linear albedo; GXGAM() re-encodes a texel where the old heuristics (bump height, material and
//    metal estimates) expect gamma values, so they behave exactly as before
//  - every gamma-authored colour input (light / material / ambient colours, vertex colours, tints) goes through GXLIN()
//  - the result is not clamped and is stored with the sRGB encoding (extended past 1): the fixed-function and gamma-
//    shader draws that share the scene (roads, decals, water, particles, UI-less world FX) keep writing the same
//    encoding and blending exactly as authored, and the post chain decodes to linear for exposure, bloom and tonemap.
// Without HDR_LINEAR the macros are the identity and the old bytecode is unchanged.
#ifdef HDR_LINEAR
float3 HDRLin(float3 c)
{
	c = max(c, 0.0);
	return (c <= 0.04045) ? c * (1.0 / 12.92) : pow((c + 0.055) * (1.0 / 1.055), 2.4);
}
float HDRLin1(float c)
{
	c = max(c, 0.0);
	return (c <= 0.04045) ? c * (1.0 / 12.92) : pow((c + 0.055) * (1.0 / 1.055), 2.4);
}
float3 HDREncode(float3 c)
{
	c = clamp(c, 0.0, 64.0);
	return (c <= 0.0031308) ? c * 12.92 : 1.055 * pow(c, 1.0 / 2.4) - 0.055;
}
#define GXLIN(c) HDRLin(c)
#define GXLIN1(c) HDRLin1(c)
#define GXGAM(c) HDREncode(c)
#undef TonemapFinal
#undef TonemapOptional
#undef TonemapHeadroom
#define TonemapFinal(c) HDREncode(c)
#define TonemapOptional(c) HDREncode(c)
#define TonemapHeadroom(c) clamp((c), 0.0, 64.0)
#else
#define GXLIN(c) (c)
#define GXLIN1(c) (c)
#define GXGAM(c) (c)
#endif
