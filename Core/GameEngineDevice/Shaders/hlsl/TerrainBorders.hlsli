// GeneralsX @feature dhaap 28/12/2026 ModernTerrainBorders: natural borders between ground types.
//
// The stock blend is a vertex alpha, a straight ramp across one 10-unit cell, so every border runs along the cell grid
// in ruler-straight pieces (ModernTerrainTransitions can only roughen it inside that one cell). Here the blend mask is
// read at a world-space warped position instead: the cell map (s5, TerrainShaderSM3::updateBorderMap) gives the atlas
// block of the base and of the blend texture class and the corner alphas of ANY cell, and a texture class tiles by cell
// position, so "the two layers of the warped cell, sampled at this pixel's own position" is well defined. The border
// line bends at four scales (about 85, 25, 6.5 and 2.4 world units) while the painted tile content, the height map and the
// material sets stay where they are. The warp is limited to permission x amplitude (under 3 cells); the permission (alpha of
// the normal map, bilinear over the cell) is 0 on cliff-mapped cells, custom edges, 3-way blends and built ground
// (asphalt, concrete, cobble) and next to them, so everything drawn straight on purpose keeps its shape.
//
// c46 x = 0 off, else the fray gain of the edge (TerrainTransitions.hlsli), yzw = warp amplitude of the three octaves
//     (world units)
// c47 x = 1 / cell map width, y = 1 / cell map height, z = v offset of the blend half, w = 1 / largest wavelength
// c48 atlas: xy = class grid pitch (uv), zw = one tile (uv)
sampler2D TBorderMap : register(s5);

float4 TBorderP : register(c46);
float4 TBorderT : register(c47);
float4 TBorderA : register(c48);

// Two decorrelated hash values from one evaluation
float2 TBorderHash2(float2 p)
{
	float3 p3 = frac(p.xyx * float3(0.1031, 0.1030, 0.0973));
	p3 += dot(p3, p3.yzx + 33.33);
	return frac((p3.xx + p3.yz) * p3.zy);
}

// Smooth value noise, two decorrelated channels in [-1, 1]
float2 TBorderNoise2(float2 p)
{
	float2 i = floor(p);
	float2 f = frac(p);
	f = f * f * (3.0 - 2.0 * f);
	float2 a = TBorderHash2(i);
	float2 b = TBorderHash2(i + float2(1.0, 0.0));
	float2 c = TBorderHash2(i + float2(0.0, 1.0));
	float2 d = TBorderHash2(i + float2(1.0, 1.0));
	return lerp(lerp(a, b, f.x), lerp(c, d, f.x), f.y) * 2.0 - 1.0;
}

// Atlas uv of a texture class (cell map texel: r = column, g = row, b = width in tiles) at a position given in height
// map cells: a tile covers two cells, tile (i, j) of the block sits at column i, row width - 1 - j, v runs against y.
float2 TBorderClassUV(float4 t, float2 cellf)
{
	float3 crw = floor(t.rgb * 255.0 + 0.5);
	float2 tp = frac(cellf / (2.0 * crw.z)) * crw.z;
	float2 o = (crw.xy + 4.0 / 264.0) * TBorderA.xy;
	return float2(o.x + tp.x * TBorderA.z, o.y + (crw.z - tp.y) * TBorderA.w);
}

struct TBorderResult
{
	float  on;		// 1: uv / alpha below replace the interpolated ones
	float4 uv;		// xy base layer, zw blend layer
	float  alpha;
	float2 warp;	// world units (debug)
};

// f = position in height map vertices (world xy / cell size + border), perm = warp permission 0..1 at this pixel,
// px = world units per pixel.
TBorderResult TerrainBorder(float2 f, float2 world, float perm, float px)
{
	TBorderResult r;
	r.on = 0.0;
	r.uv = float4(0.0, 0.0, 0.0, 0.0);
	r.alpha = 0.0;
	r.warp = float2(0.0, 0.0);
	[branch] if (TBorderP.x > 0.5 && perm > 0.004)
	{
		float2 p = world * TBorderT.w;
		// an octave fades out before its features are smaller than about 3 pixels
		float fp = px * TBorderT.w * 3.0;
		float w2 = TBorderP.z * saturate(2.0 - fp * 3.4);
		float w3 = TBorderP.w * saturate(2.0 - fp * 13.0);
		float w4 = TBorderP.w * 0.35 * saturate(2.0 - fp * 35.0);
		float2 n = TBorderP.y * TBorderNoise2(p) + w2 * TBorderNoise2(p * 3.4 + 11.5) + w3 * TBorderNoise2(p * 13.0 + 3.7);
		// the finest octave folds the mask a little (its slope is near 1): at close range the edge frays into tongues
		// and small detached patches instead of one clean cut line
		[branch] if (w4 > 0.0)
			n += w4 * TBorderNoise2(p * 35.0 + 7.9);
		r.warp = n * perm;
		float2 fw = f + r.warp * NormalParams.x;
		float2 cell = floor(fw);
		float2 fr = fw - cell;
		float2 muv = (cell + 0.5) * TBorderT.xy;
		float4 t0 = tex2Dlod(TBorderMap, float4(muv, 0.0, 0.0));
		float bits = floor(t0.a * 255.0 + 0.5);
		[branch] if (bits > 15.5)
		{
			float4 t1 = tex2Dlod(TBorderMap, float4(muv.x, muv.y + TBorderT.z, 0.0, 0.0));
			// corner alphas: bit 0 (x, y), 1 (x + 1, y), 2 (x + 1, y + 1), 3 (x, y + 1)
			float4 q = frac(bits * float4(0.5, 0.25, 0.125, 0.0625));
			float4 a = step(0.5, q);
			// As the terrain triangles interpolate it (the cell diagonal is flipped to run across the ramp): one corner
			// set = a straight diagonal ramp around that corner, three set = the same around the empty corner, two
			// neighbours = a ramp across the cell.
			float cnt = a.x + a.y + a.z + a.w;
			float4 d = float4(fr.x + fr.y, 1.0 - fr.x + fr.y, 2.0 - fr.x - fr.y, fr.x + 1.0 - fr.y);	// L1 distance to each corner
			float bil = lerp(lerp(a.x, a.y, fr.x), lerp(a.w, a.z, fr.x), fr.y);
			r.alpha = cnt < 1.5 ? saturate(cnt - dot(a, d)) : (cnt > 2.5 && cnt < 3.5 ? saturate(dot(1.0 - a, d)) : bil);
			r.uv = float4(TBorderClassUV(t0, f), TBorderClassUV(t1, f));
			r.on = 1.0;
		}
	}
	return r;
}
