// GeneralsX @feature dhaap 08/12/2026 ModernSky: gradient atmosphere sky + moving cloud layer, one shared model for the
// sky behind the world (SkyPS, drawn by W3DPostProcess::renderModernSky right after the opaque world, only where nothing
// was drawn) and the sky reflected by the SM3 water (WaterSM3PS). Colours are gamma-encoded like the map's lighting
// colours (the HDR scene stores sRGB-encoded values too). Constants from W3DModernSky (one set per frame):
// c63 rgb = zenith colour, w = on (0 = off)
// c64 rgb = horizon colour (the haze / fog colour, so the far terrain melts into it), w = below-horizon darkening
// c65 xyz = direction to the sun (world), w = sun halo strength
// c66 rgb = sun glow colour, w = horizon glow strength toward the sun azimuth
// c67 x = cloud uv per world unit, yz = cloud uv scroll (the ModernCloudShadows field and wind), w = cloud opacity
// c68 x / y = coverage smoothstep (same as the cloud shadows), z = cloud layer height (world z), w = 1 / fade distance
// c69 rgb = sunlit cloud colour, w = uv step toward the sun (cloud self-shading)
// c70 rgb = shaded cloud colour (cloud base), w = star strength (ModernTimeOfDay night, 0 = none)
// The cloud texture is the ModernCloudShadows density field on the d3d9-only sampler s8 (W3DCloudShadows / GXBridge).
#ifndef SKY_COMMON_HLSLI
#define SKY_COMMON_HLSLI

#ifndef CLOUD_SHADOW_TEX
sampler2D SkyCloudTex : register(s8);
#define CLOUD_SHADOW_TEX SkyCloudTex
#endif
float4 SkyZenith    : register(c63);
float4 SkyHorizon   : register(c64);
float4 SkySun       : register(c65);
float4 SkySunCol    : register(c66);
float4 SkyCloudA    : register(c67);
float4 SkyCloudB    : register(c68);
float4 SkyCloudLit  : register(c69);
float4 SkyCloudDark : register(c70);

// Sky seen from origin (world) along the unit direction d.
float3 ModernSkyColor(float3 origin, float3 d)
{
	float e = d.z;
	// gradient: a bright band at the horizon, deeper toward the zenith (most of the change in the first ~25 degrees: an RTS
	// camera sees only the lower sky)
	float t = 1.0 - exp(-max(e, 0.0) * 5.0);
	float3 sky = lerp(SkyHorizon.rgb, SkyZenith.rgb, t);
	// below the horizon (beyond the terrain window): horizon colour, slightly darker downwards
	sky *= lerp(1.0, SkyHorizon.w, saturate(-e * 3.0));

	// sun: soft halo + a warm glow along the horizon toward the sun's azimuth
	float cs = saturate(dot(d, SkySun.xyz));
	float cs2 = cs * cs;
	float cs8 = cs2 * cs2;
	cs8 *= cs8;
	float cs64 = cs8 * cs8;
	cs64 *= cs64;
	cs64 *= cs64;
	float2 dh = d.xy * rsqrt(max(dot(d.xy, d.xy), 1e-6));
	float2 sh = SkySun.xy * rsqrt(max(dot(SkySun.xy, SkySun.xy), 1e-6));
	float az = saturate(dot(dh, sh) * 0.5 + 0.5);
	az *= az * az;
	float band = exp(-abs(e) * 7.0);
	sky += SkySunCol.rgb * ((cs8 * 0.35 + cs64 * 0.65) * SkySun.w + band * az * SkySunCol.w);
	// GeneralsX @feature dhaap 08/12/2026 ModernTimeOfDay: sparse stars at night (hashed cells on the sky dome, faded
	// toward the horizon haze; the clouds below cover them)
	[branch] if (SkyCloudDark.w > 0.0)
	{
		float2 sp = d.xy / max(e, 0.08) * 60.0;
		float2 cell = floor(sp);
		float h = frac(sin(dot(cell, float2(12.9898, 78.233))) * 43758.5453);
		float2 f = frac(sp) - 0.5 - (frac(h * float2(7.3, 13.1)) - 0.5) * 0.6;
		float st = step(0.975, h) * saturate(1.0 - dot(f, f) * 40.0) * saturate(e * 3.0 - 0.15);
		sky += st * SkyCloudDark.w * lerp(0.35, 1.0, frac(h * 91.7));
	}

	// cloud layer: the view ray meets the layer at height z (origin below it); same field / scroll / coverage as the
	// cloud shadows, so the clouds overhead and their shade on the ground move together
	float dz = max(e, 0.015);
	float above = SkyCloudB.z - origin.z;
	float dist = min(max(above, 0.0) / dz, 80000.0);
	float2 uv = (origin.xy + d.xy * dist) * SkyCloudA.x + SkyCloudA.yz;
	float n = tex2D(CLOUD_SHADOW_TEX, uv).r;
	float ns = tex2D(CLOUD_SHADOW_TEX, uv + SkySun.xy * SkyCloudLit.w).r;
	float cov = smoothstep(SkyCloudB.x - 0.06, SkyCloudB.y + 0.06, n);
	// thin toward the horizon (haze, mip blur) and with distance; none when the camera is above the layer
	float fade = saturate(e * 5.0) * exp(-dist * SkyCloudB.w) * step(0.0, above);
	// denser toward the sun -> the side facing the viewer is shaded; thin rims toward the sun light up
	float lit = saturate(0.65 + (n - ns) * 4.0);
	float3 cloud = lerp(SkyCloudDark.rgb, SkyCloudLit.rgb, lit);
	// forward scattering toward the sun, strongest in the thin parts
	cloud += SkySunCol.rgb * (cs8 * (1.2 - cov) * 0.7 * SkySun.w);
	return lerp(sky, cloud, cov * fade * SkyCloudA.w);
}

#endif
