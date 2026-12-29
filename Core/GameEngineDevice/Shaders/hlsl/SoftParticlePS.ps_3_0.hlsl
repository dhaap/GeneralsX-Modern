// GeneralsX @feature dhaap 30/11/2026 ModernSoftParticles, pixel stage (SoftParticlesClass, softparticles.cpp).
// Reproduces the particle fixed-function result (stage 0: texture, vertex diffuse or texture * diffuse; the vertex fog
// that ShaderClass sets up for the blend mode), then fades it where the particle meets the opaque world:
//   f = saturate((sceneDepth - particleDepth) * zfar / fadeDistance)
// sceneDepth is the camera depth prepass (SceneDepthClass: linear view depth / zfar, 1 = nothing). The fade moves the
// output toward the blend's neutral value so the quad disappears smoothly instead of being cut by the depth test:
// additive / screen: rgb -> 0; alpha blend: a -> 0; premultiplied: rgba -> 0; multiplicative: rgb -> 1.
//
// Constants:
//   c1      fog color rgb (D3DRS_FOGCOLOR as set by ShaderClass), w = fog enabled
//   c16     x = use texture, y = use vertex diffuse, z = burning gas (heat + density sprite, premultiplied blend)
//   c17     x = rgb fade (0/1), y = rgb neutral, z = alpha fade (0/1), w = alpha neutral
//   c18     clip -> depth target uv: uv = ndc.xy * c18.xy + c18.zw
//   c19     x = zfar / fade distance, y = ModernBloom emissive mask (additive ONE/ONE only): alpha = brightest channel of the
//           faded contribution, so the destination alpha (BloomPrefilterPS) only marks where the effect actually glows;
//           z = mask floor (brightness below it marks nothing), < 1,
//           w = ModernHDR emissive gain for additive ONE / ONE (0 = off): hot texels x (1 + w), the bloom mask is divided by
//           the same factor so the glow keeps its old strength (more bloom only blurred the brighter fireball into a haze)
// Samplers: s0 particle texture, s6 scene depth (R32F, point, clamp).
sampler2D BaseTex    : register(s0);
sampler2D SceneDepth : register(s6);
float4 FogColor  : register(c1);
float4 Combine   : register(c16);
float4 Fade      : register(c17);
float4 ScreenMap : register(c18);
float4 SoftParams: register(c19);
float4 AirBlend  : register(c38);	// GeneralsX @bugfix dhaap 26/12/2026 (x + y * alpha) = share of the air's light added, z = on
#include "UnitReveal.hlsli"	// GeneralsX @feature dhaap 08/12/2026 ModernUnitReveal (c36-c37, s5)

struct PSIn
{
	float2 uv       : TEXCOORD0;
	float4 clipPos  : TEXCOORD1;
	float2 depthFog : TEXCOORD2;
	float3 next     : TEXCOORD3;
	float4 air      : TEXCOORD4;	// GeneralsX @bugfix dhaap 26/12/2026 (ParticleAir.hlsli)
	float4 color    : COLOR0;
};

// GeneralsX @feature dhaap 26/12/2026 burning gas (GXBlastFB): tex.a = heat, tex.g = opacity. Glowing soot: black-brown when
// cold, deep red, orange, a small pale yellow-white core. Hides what is behind it, so layers do not add up to a flat yellow disc.
// Tint: green / red = temperature (1 = as authored, lower = cooler), red = brightness; the last of it fades the gas out.
float3 BlastRamp(float t)
{
	float3 c = float3(0.060, 0.053, 0.048);
	c = lerp(c, float3(0.09, 0.050, 0.035), saturate(t * 10.0));
	c = lerp(c, float3(0.36, 0.075, 0.02), saturate((t - 0.10) / 0.15));
	c = lerp(c, float3(0.86, 0.27, 0.05), saturate((t - 0.25) / 0.17));
	c = lerp(c, float3(1.0, 0.52, 0.15), saturate((t - 0.42) / 0.18));
	c = lerp(c, float3(1.0, 0.78, 0.40), saturate((t - 0.60) / 0.20));
	return lerp(c, float3(1.0, 0.95, 0.78), saturate((t - 0.80) / 0.20));
}

float4 Blast(float4 tex, float4 tint)
{
	float r = max(tint.r, 1e-3);
	float blue = saturate((tint.b / r - 1.05) * 5.0);	// GeneralsX @bugfix dhaap 29/12/2026 black napalm
	float k = saturate(tint.g / r);
	float t = saturate(tex.a * lerp(0.55, 1.08, k));
	float3 c = BlastRamp(t) * lerp(tint.rgb / r, float3(1.0, 1.0, 1.0), smoothstep(0.08, 0.35, k));	// heroic red fire stays red
	// GeneralsX @tweak dhaap 29/12/2026 the late ball looked like lava: dark crust with sharp orange veins. Cooling gas loses its
	// contrast instead: the soot between the last flames thins out into the smoke behind it, the flames sink into dull red-brown.
	float cool = (1.0 - smoothstep(0.60, 0.92, k)) * step(tint.a, 0.98);	// alpha 1 = the nuclear and fuel-air balls: they bring their own soot (W3DParticleSys)
	float body = smoothstep(0.16, 0.50, t);
	c = lerp(c, lerp(float3(0.085, 0.070, 0.062), float3(0.50, 0.185, 0.060), body * body), 0.62 * cool * (1.0 - smoothstep(0.55, 0.85, t)));
	c = lerp(c, float3(0.42 * c.r + 0.45 * c.b, 0.35 * c.r + 0.60 * c.g, 1.1 * c.r + 0.05), blue * smoothstep(0.06, 0.2, t));
	r *= 1.0 + 0.33 * blue;
	c *= r * (1.0 + 0.8 * SoftParams.w * smoothstep(0.58, 0.95, t));
	float a = tex.g * saturate(r * 3.0) * tint.a * (1.0 - 0.55 * cool * (1.0 - body));	// additive systems do not animate their alpha (W3DParticleSys sets 1, or the fade of a stock flame)
	return float4(c * a, a * lerp(1.0, a, 0.85));	// thin edges glow more than they hide: a flame's edge, not a cut-out
}

float4 main(PSIn i) : COLOR
{
	float4 tex = lerp(tex2D(BaseTex, i.uv), tex2D(BaseTex, i.next.xy), i.next.z);	// GeneralsX @feature dhaap 26/12/2026 flipbook blending
	float4 c = lerp(float4(1.0, 1.0, 1.0, 1.0), tex, Combine.x) * lerp(float4(1.0, 1.0, 1.0, 1.0), i.color, Combine.y);

	// GeneralsX @bugfix dhaap 09/12/2026 ModernHDR emissive gain (c19.w, additive ONE/ONE only, 0 = old look): the HDR
	// tonemap maps encoding 1.0 below white, so additive fire / flash cores that clipped to white in the 8-bit path read
	// dimmer than stock. Hot texels are pushed into the scene headroom (HDRCommon SceneToLinear), dim layers stay as authored.
	float hot = max(c.r, max(c.g, c.b));
	float gain = 1.0 + SoftParams.w * smoothstep(0.15, 0.8, hot);
	c.rgb *= gain;
	if (Combine.z > 0.5)
		c = Blast(tex, i.color);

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
	// GeneralsX @feature dhaap 30/11/2026 ModernBloom emissive mask (alpha has no effect on a ONE/ONE blend's colour)
	// GeneralsX @bugfix dhaap 03/12/2026 the mask starts at c19.z: the ONE/ONE blend also sums the alpha, so many faint,
	// large layers (ECM jammer / propaganda waves, dim glows) added up to a full mask and bloomed the ground under them
	// as a bright box. Only the hot part of each layer (explosion and flash cores) marks it now.
	// GeneralsX @bugfix dhaap 09/12/2026 mask from the brightness before the emissive gain, scaled down by it
	if (SoftParams.y > 0.5)
		c.a = saturate((max(c.r, max(c.g, c.b)) / gain - SoftParams.z) / (1.0 - SoftParams.z)) / gain;
	return c;
}
