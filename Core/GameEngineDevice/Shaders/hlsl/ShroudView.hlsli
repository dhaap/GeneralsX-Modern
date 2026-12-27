// GeneralsX @bugfix dhaap 24/12/2026 fog of war level at a view-space point, for the post passes that add light in front of the
// scene (haze, height fog, sun shafts) or meter it (auto exposure). They run after the shroud pass, so without this the added
// light was at full strength over fogged and unexplored ground and the exposure brightened the fog of war away.
// Bound by W3DPostProcess::bindShroud. ShroudP.x = 0: no shroud (everything clear).
float4 ShroudU : register(c10);	// view position -> shroud texture u
float4 ShroudV : register(c11);	// ... v
float4 ShroudP : register(c12);	// (on, 1 / fogged level, 0, 0)

// 1 = clear, about 0.5 = fogged, 0 = unexplored: the factor the shroud pass multiplied the encoded scene with
float ShroudLevelAt(sampler2D tex, float3 Pview)
{
	float4 p = float4(Pview, 1.0);
	float3 c = tex2Dlod(tex, float4(dot(ShroudU, p), dot(ShroudV, p), 0.0, 0.0)).rgb;
	return lerp(1.0, max(c.r, max(c.g, c.b)), ShroudP.x);
}
