// GeneralsX @feature dhaap 08/12/2026 ModernWind: natural sway for the batched trees / palms / bushes
// (W3DTreeBuffer). Shared by the main tree pass (TreeWindVS, vs_2_0 + fixed-function pixel stages), the sun shadow
// map pass (TreeWindShadowDepthVS) and the camera depth prepass (CameraTreeWindDepthVS), so all three displace every
// vertex identically (same constants, same world position input).
//
// Vertex encoding while ModernWind is on (W3DTreeBuffer::loadTreesInVertexAndIndexBuffers):
//   normal.x = sway type + 0.4 * phase   (phase in [0,1) hashed from the tree position; floor / round still give the type)
//   normal.y = colour scale + 2 * H      (H = plant height in world units, integer; 0 = no wind, e.g. toppling trees)
//   normal.z = base z of the plant
// Constants (set once per frame from the map breeze, W3DTreeBuffer::getWindConstants):
//   c20 WindA: wind dir xy (unit), time in seconds (wrapped), sway amplitude (fraction of plant height)
//   c21 WindB: lean (fraction of height), gust strength, period scale, flutter amplitude (world units at the top)
//   c22 WindC: x = 1 upright geometry / 0 terrain-draped silhouette shadow (horizontal only)
float4 WindA : register(c20);
float4 WindB : register(c21);
float4 WindC : register(c22);

float TreeWindColorScale(float ny)
{
	return ny - 2.0 * floor(ny * 0.5);
}

float3 TreeWindOffset(float3 pos, float3 nrm)
{
	const float TWO_PI = 6.2831853;
	float phase = frac(nrm.x) * 2.5;
	float H = floor(nrm.y * 0.5);
	float on = step(0.5, H);
	H = max(H, 1.0);
	float hn = saturate((pos.z - nrm.z) / H);
	float hn2 = hn * hn;	// stiff trunk, the crown carries the motion
	float2 dir = WindA.xy;
	float t = WindA.z;

	// Gusts: two slow waves rolling downwind (~100 world units / s), warped across the wind so the fronts are not
	// straight lines. The plant footprint is small next to the wavelength, so every vertex of one plant sees almost
	// the same gust.
	float along = dot(pos.xy, dir);
	float across = dot(pos.xy, float2(-dir.y, dir.x));
	float g = 0.5 + 0.32 * sin(along * 0.0045 - t * 0.47 + 2.0 * sin(across * 0.0031 + 0.7))
	              + 0.22 * sin(along * 0.0019 - t * 0.21 + across * 0.0023 + 1.3);
	g = saturate(g) * WindB.y + (1.0 - WindB.y) * 0.5;

	// Per-plant oscillation: period 2.0 - 4.2 s (x period scale), own phase, a weaker overtone for irregularity.
	float rnd = frac(phase * 7.31 + 0.17);
	float w = TWO_PI / (lerp(2.0, 4.2, rnd) * WindB.z);
	float osc = sin(t * w + phase * TWO_PI) + 0.35 * sin(t * w * 2.3 + phase * 12.9);
	float bend = WindB.x * (0.35 + 1.1 * g) + WindA.w * (0.45 + 0.9 * g) * osc;	// fraction of H at the top

	float3 off;
	off.xy = dir * (bend * H * hn2);
	off.z = -0.5 * bend * bend * H * hn2 * WindC.x;	// the crown dips a little as it leans (keeps its length)

	// Leaf flutter: small, fast, per vertex (vertices of one card move a little apart, like leaves).
	float fl = WindB.w * hn2 * (0.4 + g) * sin(t * 7.3 + dot(pos, float3(0.31, 0.27, 0.23)) + phase * TWO_PI);
	off += fl * float3(0.6, -0.5, 0.4 * WindC.x);
	return off * on;
}
