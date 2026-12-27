// GeneralsX @feature dhaap 30/11/2026 ModernAO camera depth prepass, vertex stage (SceneDepthClass): ShadowDepthVS
// with the camera matrix (c0-3) and a linear view depth row (c4). Paired with ShadowDepthPS (alpha-tested casters clip).
#define CAMERA_DEPTH
#include "ShadowDepthVS.vs_3_0.hlsl"
