// GeneralsX @bugfix dhaap 26/12/2026 haze and height fog in front of a particle (vertex stage of the soft particle programs).
// The full-screen haze (AtmospherePS / AtmosphereFogPS) knows only the depth of the opaque world. Drawn over the finished picture it
// painted the haze of a far building onto smoke close to the camera: a hard-edged hole in the smoke along the building's
// outline. The haze is now drawn before the particles, and each particle gets the haze of its own distance here (same formulas).
//   c49  (camera height above the haze reference, 1 / scale height, extinction, start distance)
//   c50  (world up in view space, 1 / start ramp)      c51  (direction to the sun in view space, HG g)
//   c52  (haze colour, max haze)                       c53  (sun colour, lobe weight)
//   c54  (height factor min, max, map fog start, 1 / map fog range)
//   c55  = c8 and c56 = c9 of AtmosphereFogPS          c57  (on, map fog on, 0, 0)
float4 Air[9] : register(c49);

// rgb = light added by the air, a = share of the particle's own light that gets through
float4 ParticleAir(float3 P)
{
	float dist = length(P);
	float up = dot(Air[1].xyz, P);
	float d = max(dist - Air[0].w, 0.0);
	float hf = clamp(exp(-(Air[0].x + up) * Air[0].y), Air[5].x, Air[5].y);
	float left = 1.0 - Air[8].y * saturate((-P.z - Air[5].z) * Air[5].w);
	float haze = (1.0 - exp(-Air[0].z * d * hf * saturate(d * Air[1].w))) * Air[3].w * left;
	float c = dot(P, Air[2].xyz) / max(dist, 1e-3);
	float g = Air[2].w;
	float hg = (1.0 - g * g) / pow(max(1.0 + g * g - 2.0 * g * c, 1e-3), 1.5);

	float k = Air[6].y;
	float hc = max(Air[6].x, -0.75 / k);
	float hp = max(Air[6].x + up, -0.75 / k);
	// mean density between the two heights, exp(-lower) * (1 - exp(-t)) / t. Not the difference form of AtmosphereFogPS: selecting between
	// that quotient and its limit went wrong in the vertex stage for particles level with a low camera (huge values: black / red cards).
	float t = max(abs(hc - hp) * k, 0.01);
	float odf = Air[6].z * dist * exp(-min(hc, hp) * k) * (1.0 - exp(-t)) / t;
	odf *= 0.4 + 0.6 * saturate((dist - 0.7 * Air[0].w) * (1.0 / 600.0));
	float fog = clamp(1.0 - exp(-odf), 0.0, Air[6].w) * left;

	float3 add = (Air[7].rgb + Air[4].rgb * (Air[7].w * hg)) * (fog * (1.0 - haze)) + (Air[3].rgb + Air[4].rgb * (Air[4].w * hg)) * haze;
	return lerp(float4(0.0, 0.0, 0.0, 1.0), float4(add, (1.0 - fog) * (1.0 - haze)), Air[8].x);
}
