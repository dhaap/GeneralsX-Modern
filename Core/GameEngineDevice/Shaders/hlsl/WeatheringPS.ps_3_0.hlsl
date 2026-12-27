// GeneralsX @feature dhaap 10/12/2026 ModernWeathering (roadmap G4): buildings and props that are not painted boxes.
// Screen-space pass at the AO split (after ModernGroundBlend), 2x modulate onto the scene (DESTCOLOR, SRCCOLOR):
// out = scene x 2 x src, src = factor / 2, so the factor can lighten (worn edges) as well as darken (grime).
// Per mesh pixel (buildings / props / trees with a G-buffer; not units, terrain or the ground cover scatter):
// - edge wear / crease grime from the curvature of the depth + G-buffer normal neighbourhood: convex edges a little
//   lighter (chipped paint, dust caught on corners), concave creases darker (dirt collecting in corners)
// - rain streaks on walls: a short search straight up the wall (world z) finds what sheds water onto it: a ledge, sill
//   or roof edge (an up-facing surface in front) or a window / door recess (the surface steps back); below it, vertical
//   streaks (world noise stretched along z, broken up along the wall) fade out over ~14 world units
// - per-building grime level: low-frequency world noise, so neighbouring buildings are not equally clean
//
// s3 = opaque scene copy (foliage detection), s4 = terrain height (c17 world xy -> uv)
// s0 = camera depth (point), s1 = water mask (linear, A = water surface height byte, 0 = dry), s2 = G-buffer (point)
// c0 = reconstruction, c1 = (zfar, 1 / width, 1 / height, debug)
// c10-c12 = camera -> world rows, c13 = G-buffer params
// c14 = (edge wear, crease grime, streak strength, streak length (world)),
// c15 = (building variation, water height byte -> world (0 = no mask), terrain height byte -> world, 0), c16 = world xy -> water mask uv
#include "SceneAOCommon.hlsli"

sampler2D DepthTex : register(s0);
sampler2D WaterTex : register(s1);
sampler2D GBufTex  : register(s2);
sampler2D SceneTex : register(s3);	// opaque scene copy: foliage (green) is not weathered
sampler2D TerrTex  : register(s4);	// terrain height (A = height byte, ModernGroundBlend texture)
float4 Recon  : register(c0);
float4 Params : register(c1);
float4 GCamX  : register(c10);
float4 GCamY  : register(c11);
float4 GCamZ  : register(c12);
float4 GBufParams : register(c13);
float4 Tune   : register(c14);
float4 Tune2  : register(c15);
float4 WaterUV : register(c16);
float4 TerrUV  : register(c17);	// world xy -> terrain texture uv (x = 0: none)

float Hash21(float2 p)
{
	p = frac(p * float2(123.34, 456.21));
	p += dot(p, p + 45.32);
	return frac(p.x * p.y);
}

float ValueNoise(float2 p)
{
	float2 i = floor(p);
	float2 f = frac(p);
	f = f * f * (3.0 - 2.0 * f);
	float a = Hash21(i);
	float b = Hash21(i + float2(1.0, 0.0));
	float c = Hash21(i + float2(0.0, 1.0));
	float d = Hash21(i + float2(1.0, 1.0));
	return lerp(lerp(a, b, f.x), lerp(c, d, f.x), f.y);
}

bool MeshTexel(float4 g, float s)
{
	return s < 0.9999 && GBufValid(g, s, GBufParams) && g.w < 2.0 && g.w >= 0.65;
}

float4 main(float2 uv : TEXCOORD0) : COLOR
{
	float s = SceneDepthAt(DepthTex, uv);
	float4 g = tex2Dlod(GBufTex, float4(uv, 0.0, 0.0));
	clip(MeshTexel(g, s) ? 1.0 : -1.0);

	float3 P = SceneViewPos(Recon, Params.x, uv, s);
	float3 Nw = GBufOctDecode(g.xy);
	float3 Nv = GBufWorldToView(Nw, GCamX, GCamY, GCamZ);
	if (dot(Nv, normalize(P)) > 0.0) { Nv = -Nv; Nw = -Nw; }
	float3 Pw = float3(dot(GCamX.xyz, P) + GCamX.w, dot(GCamY.xyz, P) + GCamY.w, dot(GCamZ.xyz, P) + GCamZ.w);
	float dist = length(P);
	// meshes seen through water (pond / river beds): the water surface is drawn later and shows any change through it
	if (Tune2.y > 0.0)
	{
		float wa = tex2Dlod(WaterTex, float4(Pw.xy * WaterUV.xy + WaterUV.zw, 0.0, 0.0)).a;
		clip((wa > 0.002 && Pw.z < wa * Tune2.y + 0.5) ? -1.0 : 1.0);
	}

	// ---- curvature (convex wear / concave grime) ----
	float2 px = Params.yz * 1.5;
	float conv = 0.0;
	float cnt = 0.0;
	[unroll] for (int k = 0; k < 4; ++k)
	{
		float2 o = (k == 0) ? float2(px.x, 0.0) : (k == 1) ? float2(-px.x, 0.0) : (k == 2) ? float2(0.0, px.y) : float2(0.0, -px.y);
		float2 nuv = uv + o;
		float sn = SceneDepthAt(DepthTex, nuv);
		float4 gn = tex2Dlod(GBufTex, float4(nuv, 0.0, 0.0));
		if (MeshTexel(gn, sn))
		{
			float3 Pn = SceneViewPos(Recon, Params.x, nuv, sn);
			float3 dP = Pn - P;
			float l = length(dP);
			// same surface patch only (a silhouette against something far behind is not an edge of this object)
			if (l < 0.05 * dist + 1.0)
			{
				conv += dot(dP, Nv) / max(l, 1e-3);	// < 0: the neighbour falls away behind the tangent plane (convex)
				cnt += 1.0;
			}
		}
	}
	conv = (cnt > 0.0) ? conv / cnt : 0.0;
	float wear = saturate(-conv * 2.5 - 0.15);
	float crease = saturate(conv * 2.5 - 0.15);

	// ---- rain streaks below ledges, sills, roof edges and recesses ----
	float streak = 0.0;
	float wall = 1.0 - smoothstep(0.25, 0.45, abs(Nw.z));
	[branch] if (wall > 0.0 && Tune.z > 0.0)
	{
		float3 upV = GBufWorldToView(float3(0.0, 0.0, 1.0), GCamX, GCamY, GCamZ);
		float found = 99.0;
		[unroll] for (int j = 0; j < 4; ++j)
		{
			float h = (j == 0) ? 1.5 : (j == 1) ? 3.5 : (j == 2) ? 6.5 : 10.5;
			float3 Q = P + upV * h;
			float2 quv = SceneViewToUV(Recon, Q);
			float sq = SceneDepthAt(DepthTex, quv);
			float4 gq = tex2Dlod(GBufTex, float4(quv, 0.0, 0.0));
			bool hit = false;
			if (MeshTexel(gq, sq))
			{
				float3 Pq = SceneViewPos(Recon, Params.x, quv, sq);
				float3 Nq = GBufOctDecode(gq.xy);
				float dq = length(Pq) - length(Q);	// > 0: the visible surface lies behind the wall plane (recess)
				// an up-facing ledge / sill / roof edge in front of (or at) the wall, or a step back into a recess
				hit = (Nq.z > 0.6 && dq < 1.0 && dq > -h * 1.5) || (dq > 1.2 && dq < 8.0);
			}
			if (hit && found > 98.0)
				found = h;
		}
		// every wall carries faint old streaks; below a ledge / sill / roof edge / recess they are strong
		float3 tw = normalize(float3(-Nw.y, Nw.x, 0.0) + 1e-5);
		float along = dot(Pw, tw);
		float sn1 = ValueNoise(float2(along * 0.9, Pw.z * 0.035));
		float sn2 = ValueNoise(float2(along * 2.3 + 11.0, Pw.z * 0.08));
		float lines = smoothstep(0.42, 0.8, 0.65 * sn1 + 0.35 * sn2);
		float fall = (found < 98.0) ? max(exp(-(found - 1.0) / max(Tune.w, 1.0)), 0.35) : 0.35;
		streak = wall * lines * fall;
	}

	// ---- per-building grime level ----
	float level = ValueNoise(Pw.xy / 70.0 + 3.7);
	float dirt = max(1.0 + Tune2.x * (level - 0.5) * 1.3, 0.25);
	// leaves / grass meshes are not walls: no grime or streaks on green (same test as the snow cover)
	float3 sc = tex2Dlod(SceneTex, float4(uv, 0.0, 0.0)).rgb;
	float green = saturate((sc.g - max(sc.r, sc.b)) * 8.0);
	dirt *= 1.0 - green;

	// fade with distance like the other screen-space detail (a pixel covers more than a crease far away)
	float near = 1.0 - smoothstep(1400.0, 2600.0, dist);
	// overall grime of the building (some clearly dirtier than others), then wear, creases and streaks
	float overall = 0.24 * Tune2.x * (level - 0.45) * (1.0 - green);
	// vertical grime gradient: splash-back and dust darken the lower ~25 world units of a wall, desaturated (below)
	float low = 0.0;
	if (TerrUV.x > 0.0)
	{
		float hT = tex2Dlod(TerrTex, float4(Pw.xy * TerrUV.xy + TerrUV.zw, 0.0, 0.0)).a * Tune2.z;
		float hAbove = Pw.z - hT;
		low = (1.0 - smoothstep(0.0, 25.0, hAbove)) * step(-5.0, hAbove) * (1.0 - green) * wall;
	}
	overall += 0.20 * low * dirt;
	float f = 1.0 + near * (Tune.x * wear * (1.0 - green) - Tune.y * crease * dirt - Tune.z * streak * dirt - overall);
	f = clamp(f, 0.4, 1.4);
	// slightly warm grime (dust / rust tint) instead of a neutral grey darkening
	float3 fc = f.xxx;
	if (f < 1.0)
		fc = float3(f, 1.0 - (1.0 - f) * 1.04, 1.0 - (1.0 - f) * 1.12);
	if (Params.w > 0.5)
		return float4(wear, crease, streak, 1.0);	// drawn without blending
	return float4(fc * 0.5, 1.0);
}
