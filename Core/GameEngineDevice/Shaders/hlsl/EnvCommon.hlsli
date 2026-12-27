// GeneralsX @feature dhaap 07/12/2026 ModernReflections: environment cubemap conventions.
// The per-map environment cube (W3DPostProcess env probe, W3DEnvProbe.cpp) is stored in "cube space" = world space with y
// mirrored: D3D / Vulkan cube faces are a left-handed frame, the world is right-handed, and the capture camera (a normal
// right-handed WW3D camera, so the regular, non-mirror scene render path is used) only lines up with a cube face in the
// mirrored frame. Every lookup therefore goes through EnvCubeDir(world direction).
// Face texel (u, v) -> cube-space direction: major + (2u - 1) * faceU + (2v - 1) * faceV (the standard cube face table,
// sent by the CPU per face as c0-c2 of the env passes).
float3 EnvCubeDir(float3 w)
{
	return float3(w.x, -w.y, w.z);
}

// Explicit-LOD cube lookup (vkd3d has no texCUBElod): texCUBEgrad with isotropic gradients one texel of mip lod wide
// (face uv spans 2 over size texels; uv = sc / |major|, hence the major-axis factor).
#define ENV_CUBE_SIZE 64.0
float4 EnvCubeLod(samplerCUBE s, float3 d, float lod)
{
	d = normalize(d);
	float3 a = (abs(d.z) < 0.9) ? float3(0.0, 0.0, 1.0) : float3(1.0, 0.0, 0.0);
	float3 t = normalize(cross(a, d));
	float3 b = cross(d, t);
	float ma = max(abs(d.x), max(abs(d.y), abs(d.z)));
	float l = exp2(lod + 1.0) / ENV_CUBE_SIZE * ma;
	return texCUBEgrad(s, d, t * l, b * l);
}
