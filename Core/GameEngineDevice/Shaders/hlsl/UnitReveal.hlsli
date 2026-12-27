// GeneralsX @feature dhaap 08/12/2026 ModernUnitReveal: soft particles (smoke, fire, flashes, dust) thin out where they
// cover a unit, so a vehicle hit by an explosion stays readable. The unit mask is the G-buffer (GBufCommon.hlsli): MeshLitMat
// draws of unit textures store class + 4 in w. Five taps (centre + 4 diagonals, c37.xy apart) give a soft silhouette; a tap
// counts only when its stored depth matches the camera depth prepass at the centre (a later non-writer on top = stale).
// The particle output moves toward its blend's neutral value (SoftParticlePS Fade, c17) by c36.x x coverage.
//   c36  x = strength (0 = off: the old path), y = absolute depth tolerance (stored-depth units), z = relative tolerance
//   c37  xy = tap offset (uv)
//   s5   G-buffer (RGBA16F, point, clamp)
sampler2D UnitMask   : register(s5);
float4 RevealParams  : register(c36);
float4 RevealTaps    : register(c37);

float UnitRevealTap(float2 uv, float scene, float tol)
{
	float4 g = tex2Dlod(UnitMask, float4(uv, 0.0, 0.0));
	return (g.w > 2.0 && abs(g.z - scene) < tol) ? 1.0 : 0.0;
}

float UnitReveal(float2 uv, float scene)
{
	float m = 0.0;
	[branch] if (RevealParams.x > 0.0 && scene < 0.9999)
	{
		float tol = RevealParams.y + RevealParams.z * scene;
		float2 o = RevealTaps.xy;
		m = 0.4 * UnitRevealTap(uv, scene, tol) +
			0.15 * (UnitRevealTap(uv + float2(o.x, o.y), scene, tol) + UnitRevealTap(uv + float2(-o.x, o.y), scene, tol) +
				UnitRevealTap(uv + float2(o.x, -o.y), scene, tol) + UnitRevealTap(uv + float2(-o.x, -o.y), scene, tol));
		m *= RevealParams.x;
	}
	return m;
}

// Moves a particle colour toward its blend's neutral value (fade = SoftParticlePS c17) by m.
float4 UnitRevealApply(float4 c, float4 fade, float m)
{
	c.rgb = lerp(c.rgb, fade.yyy, fade.x * m);
	c.a = lerp(c.a, fade.w, fade.z * m);
	return c;
}
