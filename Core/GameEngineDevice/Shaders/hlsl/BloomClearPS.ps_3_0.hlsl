// GeneralsX @feature dhaap 30/11/2026 ModernBloom: clears the scene's destination alpha (drawn with an alpha-only colour
// write mask) at the start of the effects part of the scene. Additive draws then accumulate the emissive mask there
// (ShaderClass::Set_Emissive_Capture, SoftParticlePS).
float4 main(float2 uv : TEXCOORD0) : COLOR
{
	return float4(0.0, 0.0, 0.0, 0.0);
}
