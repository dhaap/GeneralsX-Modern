// GeneralsX @feature dhaap 08/12/2026 ModernReadability (W3DPostProcess::applyReadability): one full-res pass on the graded
// 8-bit image, after TAA / exposure / grade and before the lens finish. The UI is drawn after the post chain
// (ModernUIAfterPost) and is never touched.
// - Contrast-adaptive sharpening (AMD FidelityFX CAS, 3x3 cross filter): the negative lobe weight per channel scales with
//   the local headroom min(min, 2 - max) / max, so flat areas and already strong edges get little and soft detail gets the
//   most. Output is a convex-style normalised filter: no halos beyond the local min / max ring.
// - Unit contour: the G-buffer marks unit meshes (class + 4, MeshLitMat with ModernUnitContact). The unit coverage is read
//   bilinear (soft, sub-pixel) and compared with 8 taps on a ring of ~1.5 px (1080p): pixels on the inner side of a unit
//   silhouette get a small lift (multiplicative + a cool additive term that grows on dark pixels), so units read in
//   shadow, under smoke and at night without a cartoon outline. Buildings, terrain and trees carry no unit flag.
//
// s0 = graded scene colour (point, clamp)
// s1 = resolved G-buffer (w = class; units >= 4) (linear, clamp) – unbound when c0.w = 0
// c0 = (1 / width, 1 / height, CAS on (0/1), contour on (0/1))
// c1 = (resolution scale = height / 1080, rim variant, 0, 0)
//
// GeneralsX @feature dhaap 09/12/2026 rim variant selector (comparison aid, c1.y; env GX_RIM / GX_DEV `rim <n>`):
// 0 none (CAS only), 1 E4 rim, 2 contrast-adaptive (fades where the unit already differs from the background just
// outside its silhouette), 3 = 2 + fades in bright surroundings (mostly night / shadow / smoke), 4 thin and weak (half radius
// and strength of 1), 5 dark contact edge (soft darkening just outside the silhouette instead of a light rim), 6 fill light
// (no outline: whole unit gets a soft exposure gain when its surroundings are dark, like a little extra fill light).
// Default 3 (user pick 09/12/2026).

sampler2D SceneTex : register(s0);
sampler2D GBufTex  : register(s1);
float4 Px  : register(c0);
float4 Res : register(c1);

// tuning (literal so the GX_DEV shader hot reload can tune them)
static const float CAS_SHARPNESS   = 0.35;	// 0 = mild (peak -1/8) .. 1 = strong (peak -1/5)
static const float CAS_MIX         = 0.80;	// share of the sharpened result
static const float RIM_RADIUS_PX   = 1.6;	// ring radius at 1080p
static const float RIM_GAIN        = 2.2;	// coverage difference -> edge
static const float RIM_MULT        = 0.28;	// multiplicative lift on the edge
static const float RIM_ADD         = 0.10;	// additive lift on the edge (display units)
static const float RIM_DARK_BOOST  = 2.0;	// extra additive lift on dark pixels: x (1 + boost * (1 - luma)^2)
static const float3 RIM_COLOR      = float3(0.86, 0.93, 1.0);
static const float RIM_BG_PX       = 3.0;	// variants 2/3: background / unit probe distance from the edge (1080p)
static const float RIM_CONTRAST_LO = 0.12;	// variants 2/3: Weber contrast unit vs background where the rim starts to fade
static const float RIM_CONTRAST_HI = 0.40;	// ... and where it is gone
static const float RIM_BRIGHT_LO   = 0.30;	// variant 3: local scene luminance where the rim starts to fade
static const float RIM_BRIGHT_HI   = 0.55;	// ... and where it is gone
static const float RIM_AREA_PX     = 18.0;	// variant 3: radius of the local brightness probe (1080p)
static const float RIM_THIN_SCALE  = 0.5;	// variant 4: radius and strength scale
static const float DROP_STRENGTH   = 0.30;	// variant 5: darkening on the outer edge
static const float DROP_RADIUS_PX  = 1.8;	// variant 5: ring radius (1080p)
static const float FILL_GAIN       = 0.55;	// variant 6: max exposure gain on unit pixels in dark surroundings
static const float FILL_DARK_LO    = 0.12;	// variant 6: local scene luminance with the full gain
static const float FILL_DARK_HI    = 0.40;	// ... and with none

float Luma(float3 c)
{
	return dot(c, float3(0.2126, 0.7152, 0.0722));
}

float3 Scene(float2 uv)
{
	return tex2Dlod(SceneTex, float4(uv, 0, 0)).rgb;
}

float UnitCover(float2 uv)
{
	// class: 0 none, 0.4 terrain, 0.7..1.0 meshes, units + 4 -> linear in the bilinear-averaged class
	return saturate((tex2Dlod(GBufTex, float4(uv, 0, 0)).w - 1.0) * (1.0 / 3.4));
}

float4 main(float2 uv : TEXCOORD0) : COLOR
{
	float2 px = Px.xy;
	float4 e4 = tex2Dlod(SceneTex, float4(uv, 0, 0));
	float3 e = e4.rgb;
	float3 col = e;

	if (Px.z > 0.5)
	{
		float3 a = tex2Dlod(SceneTex, float4(uv + float2(-px.x, -px.y), 0, 0)).rgb;
		float3 b = tex2Dlod(SceneTex, float4(uv + float2(0.0, -px.y), 0, 0)).rgb;
		float3 c = tex2Dlod(SceneTex, float4(uv + float2(px.x, -px.y), 0, 0)).rgb;
		float3 d = tex2Dlod(SceneTex, float4(uv + float2(-px.x, 0.0), 0, 0)).rgb;
		float3 f = tex2Dlod(SceneTex, float4(uv + float2(px.x, 0.0), 0, 0)).rgb;
		float3 g = tex2Dlod(SceneTex, float4(uv + float2(-px.x, px.y), 0, 0)).rgb;
		float3 h = tex2Dlod(SceneTex, float4(uv + float2(0.0, px.y), 0, 0)).rgb;
		float3 i = tex2Dlod(SceneTex, float4(uv + float2(px.x, px.y), 0, 0)).rgb;
		float3 mn = min(min(min(d, e), min(f, b)), h);
		float3 mx = max(max(max(d, e), max(f, b)), h);
		mn += min(mn, min(min(a, c), min(g, i)));
		mx += max(mx, max(max(a, c), max(g, i)));
		float3 amp = saturate(min(mn, 2.0 - mx) / max(mx, 1e-4));
		amp = sqrt(amp);
		float3 w = amp * (-1.0 / lerp(8.0, 5.0, CAS_SHARPNESS));
		float3 cas = saturate(((b + d + f + h) * w + e) / (1.0 + 4.0 * w));
		col = lerp(e, cas, CAS_MIX);
	}

	const float variant = Res.y;
	if (Px.w > 0.5 && variant > 0.5)
	{
		float cover = UnitCover(uv);
		if (variant > 5.5)
		{
			// 6: fill light. Gain on unit pixels only (soft coverage), by how dark the surroundings are; multiplicative, so
			// it brightens like extra light on the albedo instead of drawing a line. Slight shoulder keeps highlights.
			if (cover > 0.004)
			{
				float2 a = px * (RIM_AREA_PX * Res.x);
				float lArea = 0.25 * (Luma(Scene(uv + float2(a.x, 0.0))) + Luma(Scene(uv - float2(a.x, 0.0))) +
					Luma(Scene(uv + float2(0.0, a.y))) + Luma(Scene(uv - float2(0.0, a.y))));
				float amt = cover * (1.0 - smoothstep(FILL_DARK_LO, FILL_DARK_HI, lArea));
				float3 lit = col * (1.0 + FILL_GAIN * amt);
				col = lit / (1.0 + 0.25 * amt * lit);
			}
		}
		else if (variant > 4.5)
		{
			// 5: dark contact edge on the outer side of the silhouette (pixels not covered, unit on the ring)
			if (cover < 0.996)
			{
				float2 r = px * (DROP_RADIUS_PX * Res.x);
				float2 r2 = r * 0.7071;
				float ring = UnitCover(uv + float2(r.x, 0.0)) + UnitCover(uv - float2(r.x, 0.0)) +
					UnitCover(uv + float2(0.0, r.y)) + UnitCover(uv - float2(0.0, r.y)) +
					UnitCover(uv + r2) + UnitCover(uv - r2) +
					UnitCover(uv + float2(r2.x, -r2.y)) + UnitCover(uv + float2(-r2.x, r2.y));
				float outer = saturate((ring * 0.125 - cover) * RIM_GAIN) * (1.0 - cover);
				col *= 1.0 - DROP_STRENGTH * outer;
			}
		}
		else if (cover > 0.004)
		{
			const bool thin = variant > 3.5;
			float2 r = px * (RIM_RADIUS_PX * Res.x * (thin ? RIM_THIN_SCALE : 1.0));
			float2 r2 = r * 0.7071;
			float cR = UnitCover(uv + float2(r.x, 0.0));
			float cL = UnitCover(uv - float2(r.x, 0.0));
			float cD = UnitCover(uv + float2(0.0, r.y));
			float cU = UnitCover(uv - float2(0.0, r.y));
			float cDR = UnitCover(uv + r2);
			float cUL = UnitCover(uv - r2);
			float cUR = UnitCover(uv + float2(r2.x, -r2.y));
			float cDL = UnitCover(uv + float2(-r2.x, r2.y));
			float ring = cR + cL + cD + cU + cDR + cUL + cUR + cDL;
			float edge = saturate((cover - ring * 0.125) * RIM_GAIN) * cover;
			float strength = thin ? RIM_THIN_SCALE : 1.0;

			if (variant > 1.5 && variant < 3.5 && edge > 0.001)
			{
				// outward direction = falling unit coverage
				float2 g = float2(cR - cL + 0.7071 * (cDR - cUL + cUR - cDL), cD - cU + 0.7071 * (cDR - cUL - cUR + cDL));
				float2 n = -g / max(length(g), 1e-3);
				float2 d = px * (RIM_BG_PX * Res.x);
				float2 bo1 = uv + n * d;
				float2 bo2 = uv + n * d * 2.0;
				float w1 = 1.0 - UnitCover(bo1);
				float w2 = 1.0 - UnitCover(bo2);
				float lBg = (Luma(Scene(bo1)) * w1 + Luma(Scene(bo2)) * w2 + 1e-4 * Luma(e)) / (w1 + w2 + 1e-4);
				float lUnit = 0.5 * (Luma(e) + Luma(Scene(uv - n * d)));
				float contrast = abs(lUnit - lBg) / (max(lUnit, lBg) + 0.05);
				strength *= 1.0 - smoothstep(RIM_CONTRAST_LO, RIM_CONTRAST_HI, contrast);
				if (variant > 2.5)
				{
					float2 a = px * (RIM_AREA_PX * Res.x);
					float lArea = 0.2 * (lBg + Luma(Scene(uv + float2(a.x, 0.0))) + Luma(Scene(uv - float2(a.x, 0.0))) +
						Luma(Scene(uv + float2(0.0, a.y))) + Luma(Scene(uv - float2(0.0, a.y))));
					strength *= 1.0 - smoothstep(RIM_BRIGHT_LO, RIM_BRIGHT_HI, lArea);
				}
			}

			edge *= strength;
			float luma = Luma(col);
			float dark = 1.0 - luma;
			col = col * (1.0 + RIM_MULT * edge) + RIM_COLOR * (edge * RIM_ADD * (1.0 + RIM_DARK_BOOST * dark * dark));
		}
	}
	return float4(saturate(col), e4.a);
}
