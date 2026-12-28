// GeneralsX @feature dhaap 28/12/2026 ModernCoverGrounding: contact shade under the ground scatter (W3DGroundCover).
// The scatter meshes (pebbles, rocks, scrub, tufts) cast no shadow and touch the ground with a hard silhouette, so they
// read as pasted on. Per mesh kind one "shade" mesh is drawn first with the same instance stream, blended
// multiplicatively over the terrain: for every stone / plant of the kind a tight contact occlusion disc around its
// footprint and a cast shadow disc whose far side is pulled away from the sun by the object's height x cot(sun
// elevation), i.e. the footprint swept along the shadow direction.
//
// Stream 0 (shade mesh): POSITION xy = local position (z unused), NORMAL xy = outward direction (0 at the centre),
//   NORMAL z = height of the object (local units), COLOR0 a = shade (1 under the object, 0 at the rim),
//   TEXCOORD0 y = 1 cast shadow / 0 contact occlusion
// Stream 1: the instance record of GroundCoverVS (TEXCOORD3 xy = terrain normal xy at the instance)
// Constants: c9 fog, c36-39 view, c40-43 projection, c44 x = range fog, c47 = towards the sun (global light 0), c54 eye,
//   c55 x = sink of the kind (GroundCover KindInfo), y = longest shadow in object heights, z = lift above the terrain
//       (world units), w = depth bias (NDC)
float4   FogParams : register(c9);
float4x4 View      : register(c36);
float4x4 Proj      : register(c40);
float4   Misc      : register(c44);
float4   SunRay    : register(c47);
float4   EyePos    : register(c54);
float4   Shade     : register(c55);

struct VSIn
{
	float3 pos    : POSITION;
	float3 normal : NORMAL;
	float4 color  : COLOR0;
	float2 uv     : TEXCOORD0;
	float3 ipos   : TEXCOORD1;
	float4 itint  : COLOR1;
	float4 iparam : TEXCOORD2;
	float3 ignd   : TEXCOORD3;
};

struct VSOut
{
	float4 pos         : POSITION;
	float4 worldPosFog : TEXCOORD0;	// xyz world, w fog factor (1 = no fog)
	float2 shade       : TEXCOORD1;	// x = shade, y = 1 cast shadow / 0 contact occlusion
};

VSOut main(VSIn i)
{
	VSOut o;
	float s = i.iparam.x;
	float c = i.iparam.y;
	float sn = i.iparam.z;
	float2 l = i.pos.xy * s;
	float2 off = float2(l.x * c - l.y * sn, l.x * sn + l.y * c);
	float2 dir = float2(i.normal.x * c - i.normal.y * sn, i.normal.x * sn + i.normal.y * c);

	// lean away from the sun by the shadow length of the object
	float3 L = normalize(SunRay.xyz);
	float lxy = length(L.xy);
	float2 away = -L.xy / max(lxy, 1e-4);
	float len = i.normal.z * s * min(lxy / max(L.z, 0.05), Shade.y);
	off += away * (len * i.uv.y * smoothstep(-0.15, 0.35, dot(dir, away)));

	// on the tangent plane of the terrain at the instance (the instance itself was sunk by sink x scale x slope)
	float2 tn = i.ignd.xy;
	float t2 = saturate(dot(tn, tn));
	float nz = sqrt(1.0 - t2);
	float z = i.ipos.z + Shade.x * s * sqrt(t2) - dot(tn, off) / max(nz, 0.5) + Shade.z;
	// Small pieces far away: a shade of a pixel or two only reads as a dark dot sprinkled on the ground, so it fades out
	// with the apparent size of the object (height over distance); rocks keep theirs at gameplay zoom, pebbles get
	// theirs when the camera is close. A fully faded disc collapses to a point (nothing to rasterise).
	float apparent = i.normal.z * s / max(length(EyePos.xyz - float3(i.ipos.xy, z)), 1.0);
	float fade = saturate((apparent - 0.0012) / 0.0016);
	float3 wp = float3(i.ipos.xy + (fade > 0.0 ? off : float2(0.0, 0.0)), z);

	float4 viewPos = mul(View, float4(wp, 1.0));
	o.pos = mul(Proj, viewPos);
	o.pos.z -= Shade.w * o.pos.w;
	float depth = lerp(abs(viewPos.z), length(viewPos.xyz), Misc.x);
	float fog = lerp(1.0, saturate((FogParams.y - depth) * FogParams.z), FogParams.w);
	o.worldPosFog = float4(wp, fog);
	o.shade = float2(i.color.a * fade, i.uv.y);
	return o;
}
