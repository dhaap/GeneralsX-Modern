// GeneralsX @feature dhaap 30/11/2026 ModernWaterDepth: water thickness from the camera depth prepass (WaterSM3PS family).
//
// The opaque world (terrain, objects) is in the SceneDepthClass target (linear view depth / zfar, 1 = nothing) before
// water is drawn. With the water pixel's own view depth w (clip w), the view-axis gap times (eye height / w) is the
// vertical depth of the water column under the pixel (flat water surface), in world units:
//   thickness = (sceneDepth * zfar - w) * (eye.z - water.z) / w
// It drives (all branches are uniform on c30.x, 0 = the old water unchanged):
//   absorption  per-channel Beer-Lambert transmittance exp(-t * sigma) between a sandy/turquoise shallow and a deep
//               teal multiplier on the water colour
//   alpha       map water with a destination-alpha soft edge: opacity = deepOpacity * (1 - exp(-t * k)) (the blend
//               becomes SRCALPHA); rivers / plain alpha water: authored alpha x a short contact ramp
//   wet band    soaked darker sand just inside the waterline
//   shore foam  thin broken animated line a little way out from the waterline (noise texture, lapping bands)
//   waves       the normal slopes fade with view distance (less repeating ripple towards the horizon)
//
// Registers (W3DWater.cpp setModernWaterDepth):
//   c30  x = on (0|1), y = zfar of the depth pass, z = alpha mode (0: authored alpha x ramp, 1: thickness opacity),
//        w = maximum opacity
//   c31  clip ndc -> depth target uv: uv = ndc.xy * c31.xy + c31.zw
//   c32  x = opacity per unit of thickness (k), y = contact ramp width, z = wave fade start (view depth), w = 1 / range
//   c33  rgb = absorption per unit of thickness, w = wave slope scale at full distance
//   c34  rgb = deep water multiplier, w = foam strength
//   c35  rgb = shore light (ambient + sun), w = time phase (0..1, wraps)
//   c36  rgb = shallow water multiplier, w = foam band outer thickness
//   c37  rgb = wet sand colour (times the shore light), w = wet band strength
//   c38  x = opacity of deep water (destination-alpha water), y = debug view (1: thickness bands), zw unused
// Sampler s6 = camera depth (R32F, point, clamp); s1 = water noise (wrap) from WaterSM3PS.

sampler2D WaterSceneDepth : register(s6);
float4 WaterDepthOn     : register(c30);
float4 WaterDepthMap    : register(c31);
float4 WaterDepthParams : register(c32);
float4 WaterAbsorb      : register(c33);
float4 WaterDeepCol     : register(c34);
float4 WaterShoreLight  : register(c35);
float4 WaterShallowCol  : register(c36);
float4 WaterWetCol      : register(c37);
float4 WaterDepthMisc   : register(c38);

struct WaterDepthInfo
{
	float thickness;	// world units (large when there is nothing behind the water)
	float waveScale;	// normal slope multiplier
};

WaterDepthInfo WaterDepthSample(float4 screen, float3 worldPos, float3 eye)
{
	WaterDepthInfo o;
	o.thickness = 1000.0;
	o.waveScale = 1.0;
	if (WaterDepthOn.x > 0.5)
	{
		float w = max(screen.z, 1.0);
		float2 ndc = screen.xy / w;
		float scene = tex2Dlod(WaterSceneDepth, float4(ndc * WaterDepthMap.xy + WaterDepthMap.zw, 0.0, 0.0)).r;
		float h = max(eye.z - worldPos.z, 1.0);
		o.thickness = scene >= 0.9999 ? 1000.0 : max(scene * WaterDepthOn.y - w, 0.0) * h / w;
		o.waveScale = lerp(1.0, WaterAbsorb.w, saturate((w - WaterDepthParams.z) * WaterDepthParams.w));
	}
	return o;
}

// Multiplier on the water colour (replaces the per-vertex shallow/deep tint).
float3 WaterAbsorbTint(float t)
{
	float3 T = exp(-t * WaterAbsorb.rgb);
	return lerp(WaterDeepCol.rgb, WaterShallowCol.rgb, T);
}

float WaterDepthAlpha(float alpha, float t)
{
	float ramp = saturate(t / WaterDepthParams.y);
	ramp = ramp * ramp * (3.0 - 2.0 * ramp);
	float thick = WaterDepthMisc.x * ramp * (1.0 - exp(-t * WaterDepthParams.x));
	return lerp(alpha * ramp, thick, WaterDepthOn.z);
}

// Composites a layer of colour col and coverage a over the water (both straight alpha).
void WaterLayerOver(inout float3 c, inout float alpha, float3 col, float a)
{
	float na = a + alpha * (1.0 - a);
	c = (col * a + c * alpha * (1.0 - a)) / max(na, 1e-4);
	alpha = na;
}

void WaterDepthShore(inout float3 c, inout float alpha, float t, float3 worldPos, float shroud)
{
	float3 light = WaterShoreLight.rgb * shroud;
	float phase = WaterShoreLight.w;

	// wet band: soaked sand reads darker and richer right inside the waterline (alpha rises from 0 at the line itself)
	float outer = WaterShallowCol.w;
	float wetIn = saturate(t * 8.0);
	float wet = wetIn * (1.0 - smoothstep(0.05, outer * 0.7, t)) * WaterWetCol.w;
	WaterLayerOver(c, alpha, WaterWetCol.rgb * light, wet);

	// shore foam: lapping bands that move towards the shore, broken up by two scrolling noise layers
	float band = smoothstep(0.08, 0.45, t) * (1.0 - smoothstep(outer * 0.4, outer, t));
	float n1 = tex2D(NoiseTex, worldPos.xy * (1.0 / 110.0) + float2(phase, phase * 0.7)).r;
	float n2 = tex2D(NoiseTex, worldPos.xy * (1.0 / 47.0) - float2(phase * 0.6, phase * 1.3)).r;
	float lap = 0.5 + 0.5 * sin((t / outer) * 7.0 - phase * 6.2831853 * 4.0 + n1 * 4.0);
	float breakup = smoothstep(0.25, 0.75, n1 * 0.7 + n2 * 0.3);
	float f = band * (0.35 + 0.65 * breakup) * (0.55 + 0.45 * lap) * WaterDeepCol.w;
	WaterLayerOver(c, alpha, light, f);

	if (WaterDepthMisc.y > 0.5)
	{	// debug: red = 4-unit thickness bands, green = thickness / 30
		c = float3(frac(t * 0.25), saturate(t / 30.0), 0.0);
		alpha = 1.0;
	}
}
