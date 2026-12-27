// GeneralsX @feature dhaap 08/12/2026 ModernLensFinish: last pass of the post chain (W3DPostProcess::renderLensFinish), from
// the final graded 8-bit image into the back buffer. The UI is drawn after it (ModernUIAfterPost) and is never touched.
// - Lateral chromatic aberration: red sampled slightly outward, blue slightly inward along the radius, growing with r^2,
//   so the centre of the screen is exact and only the corners fringe by about a pixel.
// - Soft vignette: aspect-corrected radius (1 = screen corner), smooth falloff, a small darkening only toward the corners.
// - +-0.5 LSB dither so the vignette gradient does not band in 8 bits.
// GeneralsX @feature dhaap 08/12/2026 ModernTiltShift (LensFinishTiltPS = this file with TILT_SHIFT): a gentle
// depth-of-field from the camera depth prepass, focused on the terrain under the view centre. The circle of confusion
// grows with the relative depth distance from the focus beyond an in-focus band; 12-tap disc gather, taps weighted by
// their own blur so sharp foreground (units in focus) does not bleed into the blurred background.
//
// s0 = final scene colour (linear filtering, clamp)
// s1 = scene depth (TILT_SHIFT: linear view depth / zfar, point, clamp)
// c0 = (1 / width, 1 / height, width / height, dither seed)
// c1 = (vignette strength, vignette start radius, vignette end radius, CA uv scale: corner offset in uv per unit of centred uv)
// c2 = (TILT_SHIFT: focus depth (depth texture units), in-focus half band (relative), ramp gain, max blur radius in pixels)

sampler2D SceneTex : register(s0);
float4 Px   : register(c0);
float4 Lens : register(c1);
#ifdef TILT_SHIFT
sampler2D DepthTex : register(s1);
float4 Tilt : register(c2);

float TiltCoC(float d)
{
	float rel = abs(d - Tilt.x) / max(Tilt.x, 1e-4);
	return saturate((rel - Tilt.y) * Tilt.z) * Tilt.w;
}

static const float2 TiltDisc[12] = {
	float2(-0.326, -0.406), float2(-0.840, -0.074), float2(-0.696,  0.457), float2(-0.203,  0.621),
	float2( 0.962, -0.195), float2( 0.473, -0.480), float2( 0.519,  0.767), float2( 0.185, -0.893),
	float2( 0.507,  0.064), float2( 0.896,  0.412), float2(-0.322, -0.933), float2(-0.792, -0.598)
};
#endif

float4 main(float2 uv : TEXCOORD0) : COLOR
{
	float2 p = uv - 0.5;
	float2 q = p * float2(Px.z, 1.0);
	float rn2 = dot(q, q) / (0.25 * (Px.z * Px.z + 1.0));	// 1 at the corners

	float2 caOff = p * (Lens.w * rn2);
	float3 c;
	c.r = tex2Dlod(SceneTex, float4(uv + caOff, 0.0, 0.0)).r;
	c.g = tex2Dlod(SceneTex, float4(uv, 0.0, 0.0)).g;
	c.b = tex2Dlod(SceneTex, float4(uv - caOff, 0.0, 0.0)).b;

#ifdef TILT_SHIFT
	float coc = TiltCoC(tex2Dlod(DepthTex, float4(uv, 0.0, 0.0)).r);
	if (coc > 0.35)
	{
		float3 sum = c;
		float wsum = 1.0;
		for (int i = 0; i < 12; ++i)
		{
			float2 tuv = uv + TiltDisc[i] * coc * Px.xy;
			float tc = TiltCoC(tex2Dlod(DepthTex, float4(tuv, 0.0, 0.0)).r);
			float w = saturate(tc / coc);
			sum += tex2Dlod(SceneTex, float4(tuv, 0.0, 0.0)).rgb * w;
			wsum += w;
		}
		c = sum / wsum;
	}
#endif

	float v = smoothstep(Lens.y, Lens.z, sqrt(rn2));
	c *= 1.0 - Lens.x * v * v;

	float n = frac(sin(dot(uv / Px.xy + Px.w, float2(12.9898, 78.233))) * 43758.5453);
	c += (n - 0.5) / 255.0;
	return float4(c, 1.0);
}
