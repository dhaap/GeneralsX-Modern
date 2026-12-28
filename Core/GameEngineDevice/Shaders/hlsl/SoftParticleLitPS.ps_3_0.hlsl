// GeneralsX @feature dhaap 07/12/2026 ModernLitParticles, pixel stage of the lit soft particle program
// (SoftParticlesClass, softparticles.cpp). Used instead of SoftParticlePS for alpha-blended (SRC_ALPHA / INV_SRC_ALPHA)
// sorted billboards only: smoke, dust, exhaust. Additive / screen / multiplicative particles keep SoftParticlePS.
//
// The particle is lit like a small volume:
//  - pseudo normal: a sphere over the billboard, from its local offset (SoftParticleLitVS) bulging toward the camera;
//  - sun: wrap lighting (light passes through thin smoke), sun visibility from the sun shadow map at the fragment's world
//    position (5 spread taps = soft), the same sun / ambient balance as the terrain (c8 / c9);
//  - sky: the map's time-of-day ambient with a small up / down hemisphere term;
//  - normalised by the average unshadowed light of the map (c22.w), so a sunlit puff keeps its authored brightness on
//    average and gains shape (lit side / shadow side) instead of a new overall level;
//  - explosion / fire point lights (RTS3DScene dynamic lights, up to 4): very wrapped, stronger on the underside when the
//    light is below (glow of smoke over a fire / blast), added on top;
//  - strongly saturated texels (fire baked into alpha-blended textures, radiation / toxin clouds) stay unlit.
// Gamma path: everything in the gamma encoding, like the fixed-function particle. ModernHDR (c26.x = 1): the albedo is
// decoded, the light colours arrive linear (CPU), the sum is linear and the result is re-encoded (extended past 1).
// Then fog and the depth fade exactly like SoftParticlePS. Alpha is never changed by the lighting (see-through stays).
//
// Constants:
//   c1      fog color rgb, w = fog enabled
//   c2-c9   sun shadow receiver (ShadowCommon.hlsli, SunShadowMapClass::Apply_Receiver), only read when c26.y = 1
//   c16-c19 as SoftParticlePS (combine, fade, screen map, x = zfar / fade distance)
//   c20     rgb = ambient (sky) light, w = lighting strength (0 = unlit)
//   c21     rgb = sun light, w = wrap
//   c22     xyz = direction to the sun (world), w = 1 / average light (normalisation)
//   c23-25  camera space -> world rotation rows (normals)
//   c26     x = HDR linear (0/1), y = sun shadow map (0/1), z = point light gain, w = emissive protection (0/1)
//   c27     x = point light count, y = normal bulge (offset scale), z = hemisphere weight, w = result cap
//   c28+2i  point light i: xyz = world position, w = outer radius;  c29+2i: rgb = colour, w = 1 / outer radius
//   c39     GeneralsX @feature dhaap 28/12/2026 light vector sprites (GXSmokeFB + GXSmokeLM, make_flipbooks.py), only in the
//           variant SoftParticleLitVecPS (this file with LIGHT_VECTORS defined; a branch here cost every lit particle): x = on,
//           y = sun gain, z = sky gain, w = point light gain. The sprite stores how much light a puff sends to the viewer when
//           lit from a direction w (in its own frame: right, up, toward the viewer) as DC + b . w, baked from the gas itself
//           (self shadow, thin edges that let light through). So the sun side is bright, the far side dark, a fire below lights
//           the underside, and the picture turns with the particle: the direction is brought into the sprite's frame.
// Samplers: s0 particle texture, s4 light vectors (GXSmokeLM), s6 scene depth (R32F, point, clamp), s7 sun shadow map.
#include "ShadowCommon.hlsli"

sampler2D BaseTex    : register(s0);
sampler2D LightVec   : register(s4);
sampler2D SceneDepth : register(s6);
float4 FogColor  : register(c1);
float4 Combine   : register(c16);
float4 Fade      : register(c17);
float4 ScreenMap : register(c18);
float4 SoftParams: register(c19);
float4 LitAmbient: register(c20);
float4 LitSun    : register(c21);
float4 LitSunDir : register(c22);
float4 ViewRot0  : register(c23);
float4 ViewRot1  : register(c24);
float4 ViewRot2  : register(c25);
float4 LitFlags  : register(c26);
float4 LitMisc   : register(c27);
float4 PointLights[8] : register(c28);
float4 LightVecParams : register(c39);
float4 AirBlend  : register(c38);	// GeneralsX @bugfix dhaap 26/12/2026 (x + y * alpha) = share of the air's light added, z = on
#include "UnitReveal.hlsli"	// GeneralsX @feature dhaap 08/12/2026 ModernUnitReveal (c36-c37, s5)

struct PSIn
{
	float2 uv       : TEXCOORD0;
	float4 clipPos  : TEXCOORD1;
	float2 depthFog : TEXCOORD2;
	float3 worldPos : TEXCOORD3;
	float3 local    : TEXCOORD4;
	float3 next     : TEXCOORD5;
	float4 air      : TEXCOORD6;	// GeneralsX @bugfix dhaap 26/12/2026 (ParticleAir.hlsli)
	float2 right    : TEXCOORD7;	// GeneralsX @feature dhaap 28/12/2026 the sprite's +u axis in camera space
	float4 color    : COLOR0;
};

// GeneralsX @feature dhaap 28/12/2026 a world direction in the sprite's frame (right, up, toward the viewer)
float3 ToSprite(float3 w, float2 right)
{
	float3 c = float3(dot(float3(ViewRot0.x, ViewRot1.x, ViewRot2.x), w), dot(float3(ViewRot0.y, ViewRot1.y, ViewRot2.y), w),
		dot(float3(ViewRot0.z, ViewRot1.z, ViewRot2.z), w));
	return float3(dot(c.xy, right), dot(c.xy, float2(-right.y, right.x)), c.z);
}
static const float3 PlainLight = float3(0.0, 0.8924, 0.4512);	// OMEGA0 of make_flipbooks.py

float3 PLin(float3 c)
{
	c = max(c, 0.0);
	return (c <= 0.04045) ? c * (1.0 / 12.92) : pow((c + 0.055) * (1.0 / 1.055), 2.4);
}
float3 PEnc(float3 c)
{
	c = clamp(c, 0.0, 64.0);
	return (c <= 0.0031308) ? c * 12.92 : 1.055 * pow(c, 1.0 / 2.4) - 0.055;
}

float SunTap(float2 uv, float z)
{
	return step(z, tex2Dlod(SunShadowMap, float4(uv, 0.0, 0.0)).r);
}

// Soft sun visibility of a point in the air (no surface normal): 5 taps spread over ~3 texels, larger bias.
float ParticleSunShadow(float3 P)
{
	float4 p = float4(P, 1.0);
	float3 sp = float3(dot(SunShadowRowU, p), dot(SunShadowRowV, p), dot(SunShadowRowZ, p));
	float z = sp.z - 3.0 * SunShadowParams.y;
	float d = 1.5 * SunShadowParams.x;
	float s = SunTap(sp.xy, z) * 2.0
		+ SunTap(sp.xy + float2(-d, -d), z) + SunTap(sp.xy + float2(d, -d), z)
		+ SunTap(sp.xy + float2(-d, d), z) + SunTap(sp.xy + float2(d, d), z);
	s *= (1.0 / 6.0);
	float2 e = min(sp.xy, 1.0 - sp.xy);
	float fade = saturate(min(e.x, e.y) * SunShadowFade.x) * step(sp.z, 1.0);
	// GeneralsX @feature dhaap 08/12/2026 ModernCloudShadows: same cloud shade as the ground below
	return (1.0 - SunShadowParams.w * fade * (1.0 - s)) * CloudShade(P);
}

float4 main(PSIn i) : COLOR
{
	float4 tex = lerp(tex2D(BaseTex, i.uv), tex2D(BaseTex, i.next.xy), i.next.z);	// GeneralsX @feature dhaap 26/12/2026 flipbook blending
	float4 c = lerp(float4(1.0, 1.0, 1.0, 1.0), tex, Combine.x) * lerp(float4(1.0, 1.0, 1.0, 1.0), i.color, Combine.y);

	// Pseudo normal (camera space: +z toward the camera), then world.
	float2 o = i.local.xy * LitMisc.y;
	float r2 = dot(o, o);
	float3 nv = normalize(float3(o, sqrt(saturate(1.0 - r2)) + 0.2 + (1.0 - i.local.z) * 4.0));
	float3 N = float3(dot(ViewRot0.xyz, nv), dot(ViewRot1.xyz, nv), dot(ViewRot2.xyz, nv));

	// Sun (wrap) + sky.
	float wrap = LitSun.w;
	float sunNdl = saturate((dot(N, LitSunDir.xyz) + wrap) / (1.0 + wrap));
	float vis = 1.0;
	if (LitFlags.y > 0.5)
		vis = ParticleSunShadow(i.worldPos);
	float hemi = 1.0 + LitMisc.z * N.z;
	float3 base = (LitAmbient.rgb * hemi + LitSun.rgb * (sunNdl * vis)) * LitSunDir.w;
	float3 light = lerp(float3(1.0, 1.0, 1.0), base, LitAmbient.w);

#ifdef LIGHT_VECTORS
	// GeneralsX @feature dhaap 28/12/2026 light vector sprite: lit from the real sun, the sky above and the ground below
	bool vec = i.local.z > 0.5;	// (the program is only bound for the smoke flipbook)
	float2 right = normalize(i.right + float2(1e-5, 0.0));
	float3 b = 0.0;
	float dc = 1.0;
	if (vec) {
		float4 lm = lerp(tex2D(LightVec, i.uv), tex2D(LightVec, i.next.xy), i.next.z);
		b = float3(lm.g, lm.a, lm.r) - 0.5;
		dc = tex.r - dot(b, PlainLight);
		float es = max(dc + dot(b, ToSprite(LitSunDir.xyz, right)), 0.03);
		// ModernHDR: the light is linear there and the sprite's values are picture values (the plain picture has a mean of 0.74,
		// which the unlit path decodes to 0.5): decode the sun's share the same way, or the smoke comes out half as bright again
		// (blind pairs: "cream cotton balls brighter than the sunlit sand")
		// Thin edges are lit from every side and came out as bright rim lines around each puff (blind pairs: "hollow bubbles"):
		// where there is little gas the directional part is taken back and the light capped.
		float body = saturate(tex.a * 2.5);
		es = min(lerp(min(es, 0.62), es, body), 0.95);
		if (LitFlags.x > 0.5)
			es = pow(es, 1.6) * 0.86;	// 0.74 -> 0.53 (the decoded mean); 2.2 crushed the shadow side of dark smoke to black
		float3 up = ToSprite(float3(0.0, 0.0, 1.0), right);
		float sky = max(dc + 0.6 * dot(b, up), 0.03);
		float ground = max(dc - 0.6 * dot(b, up), 0.03);
		light = (LitAmbient.rgb * (sky * LightVecParams.z + ground * 0.35 * LightVecParams.z) + LitSun.rgb * (es * vis * LightVecParams.y)) * LitSunDir.w;
		c.rgb = lerp(float3(1.0, 1.0, 1.0), i.color.rgb, Combine.y);	// the texture's brightness is in the light now
	}
#endif

	// Explosion / fire point lights.
	float3 pts = 0.0;
	for (int k = 0; k < 4; ++k) {
		if (k < LitMisc.x) {
			float3 Lv = PointLights[2 * k].xyz - i.worldPos;
			float dist = length(Lv);
			float3 L = Lv / max(dist, 1e-3);
			float att = saturate(1.0 - dist * PointLights[2 * k + 1].w);
			att *= att;
			float ndl = 0.35 + 0.65 * saturate(dot(N, L) * 0.5 + 0.5);
			float under = 1.0 + 0.75 * saturate(-L.z);
			float amount = ndl * under;
#ifdef LIGHT_VECTORS
			if (vec)
				amount = pow(max(dc + dot(b, ToSprite(L, right)), 0.0), lerp(1.0, 1.6, LitFlags.x)) * LightVecParams.w;
#endif
			pts += PointLights[2 * k + 1].rgb * (att * amount);
		}
	}
	light += pts * LitFlags.z;

	// Emissive protection: strongly saturated colours (fire baked into an alpha texture, radiation / toxin clouds) are not
	// relit; grey smoke and sandy dust (saturation < ~0.45) are. The radiation cloud turned dark brown in building shadows
	// with a brightness-gated version.
	float mx = max(c.r, max(c.g, c.b));
	float mn = min(c.r, min(c.g, c.b));
	float sat = (mx - mn) / max(mx, 1e-3);
	float e = saturate((sat - 0.45) * 4.0) * saturate((mx - 0.15) * 5.0) * LitFlags.w;
	light = lerp(light, float3(1.0, 1.0, 1.0), e);
	light = min(light, LitMisc.w);

	if (LitFlags.x > 0.5)
		c.rgb = PEnc(PLin(c.rgb) * light);
	else
		c.rgb = c.rgb * light;

	float fog = lerp(1.0, i.depthFog.y, FogColor.w);
	c.rgb = lerp(FogColor.rgb, c.rgb, fog);
	c.rgb = lerp(c.rgb, c.rgb * i.air.a + i.air.rgb * (AirBlend.x + AirBlend.y * c.a), AirBlend.z);

	float2 ndc = i.clipPos.xy / i.clipPos.w;
	float scene = tex2Dlod(SceneDepth, float4(ndc * ScreenMap.xy + ScreenMap.zw, 0.0, 0.0)).r;
	float f = saturate((scene - i.depthFog.x) * SoftParams.x);
	f = f * f * (3.0 - 2.0 * f);

	c.rgb = lerp(c.rgb, lerp(Fade.yyy, c.rgb, f), Fade.x);
	c.a = lerp(c.a, lerp(Fade.w, c.a, f), Fade.z);
	c = UnitRevealApply(c, Fade, UnitReveal(ndc * ScreenMap.xy + ScreenMap.zw, scene));	// GeneralsX @feature dhaap 08/12/2026 ModernUnitReveal
	return c;
}
