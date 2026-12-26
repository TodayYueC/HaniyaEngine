#pragma once
// "haniya/scene.slang": the camera, the lights and the engine's lighting for shaders that draw no surfaces themselves.
#include "ShaderLayers.hpp"
#include "ShaderLighting.hpp"
#include "ShaderShadows.hpp"
#include "Shaders.hpp"

#include <string>

namespace haniya::renderer::detail {
constexpr const char* sceneLibraryName = "haniya/scene.slang";

// Hook and raw shaders have all of it already, so a file that they share with passes may include it too.
inline std::string sceneLibrary() {
    return std::string("#pragma once\n#ifdef _HANIYA_BAKED\n#error a baked image does not know the camera and the lights, so it cannot use haniya/scene.slang\n#endif\n#ifdef _HANIYA_PASS\n") + lightTypes + R"(
struct _HaniyaPassView {
    float4 viewRow0, viewRow1, viewRow2, viewRow3;
    float4 back0, back1, back2, back3;  // from clip space to the world
    float4 eye;
    float4 rect;  // of the view, in parts of the picture: x, y, width, height
    uint frame, hasShadowMap, shadowMap, views, view, clusters, pad0, pad1;
};
static _HaniyaPassView _haniyaScene = buffers[NonUniformResourceIndex(pc.view)].Load<_HaniyaPassView>(0);
#define pc _haniyaScene
)" + sceneTypes + layeredShading + shadowing + lighting + R"(
#undef pc
float3 cameraPosition() { return _haniyaScene.eye.xyz; }

// The point that a pixel with this depth shows, uv being its place in the picture.
float3 worldPosition(float2 uv, float depth) {
    float2 at = (uv - _haniyaScene.rect.xy) / _haniyaScene.rect.zw;
    float4 clip = float4(at.x * 2.0 - 1.0, 1.0 - at.y * 2.0, depth, 1.0);  // clip space has y up
    float4 p = float4(dot(_haniyaScene.back0, clip), dot(_haniyaScene.back1, clip), dot(_haniyaScene.back2, clip), dot(_haniyaScene.back3, clip));
    return p.xyz / p.w;
}

// The other way round: the uv, and the depth to compare with sceneDepth(). z is above 1 or below 0 where the camera does not see it.
float3 screenPosition(float3 world) {
    float4 w = float4(world, 1.0);
    float4 clip = float4(dot(_haniyaScene.viewRow0, w), dot(_haniyaScene.viewRow1, w), dot(_haniyaScene.viewRow2, w), dot(_haniyaScene.viewRow3, w));
    if (clip.w <= 0.0)
        return float3(-1.0, -1.0, -1.0);
    return float3((clip.xy / clip.w * float2(0.5, -0.5) + 0.5) * _haniyaScene.rect.zw + _haniyaScene.rect.xy, clip.z / clip.w);
}
#endif
)";
}
}  // namespace haniya::renderer::detail
