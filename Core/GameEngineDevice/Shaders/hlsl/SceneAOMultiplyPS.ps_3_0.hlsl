// GeneralsX @feature dhaap 30/11/2026 ModernAO applied inside the scene: SceneAOCompositePS without the scene read, output
// (AO x cavity) / 2 for a 2x modulate blend onto the scene target (W3DPostProcess::applySceneAOInScene, from RTS3DScene::Flush
// after the opaque geometry, so water, translucent meshes, particles and smudges are not darkened).
// SceneAOCompositePS bytecode is unchanged.
#define SCENE_AO_MULTIPLY 1
#include "SceneAOCompositePS.ps_3_0.hlsl"
