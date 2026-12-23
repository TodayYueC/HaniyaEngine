#pragma once
// What full-screen and compute shaders can call without declaring anything.

namespace haniya::renderer::detail {
constexpr const char* passHelpers = R"(
// The size of what is drawn into, and of one of its pixels in uv.
float2 passSize() { return float2(float(pc.width), float(pc.height)); }
float2 texel() { return float2(pc.texelX, pc.texelY); }
// Seconds of the simulation.
float passTime() { return pc.time; }
uint sceneColorSlot() { return pc.sceneColor; }
uint sceneDepthSlot() { return pc.sceneDepth; }

// The current pixel of a same-sized input is an exact copy; a scaled output samples by uv.
static float2 _haniyaPassPixel;
// The picture so far.
float4 source(float2 uv) {
    if (pc.sceneColor == 0xffffffffu) return float4(0.0, 0.0, 0.0, 0.0);
    if (all(uv == _haniyaPassPixel * float2(pc.texelX, pc.texelY))) {
        uint w, h;
        textures[NonUniformResourceIndex(pc.sceneColor)].GetDimensions(w, h);
        if (w == pc.width && h == pc.height)
            return textures[NonUniformResourceIndex(pc.sceneColor)].Load(int3(int2(_haniyaPassPixel), 0));
    }
    return textures[NonUniformResourceIndex(pc.sceneColor)].SampleLevel(samplers[NonUniformResourceIndex(pc.sampler)], uv, 0.0);
}
// 0 at the near plane, 1 where nothing was drawn. linearizeDepth() makes it a distance along the line of sight.
float sceneDepth(float2 uv) {
    if (pc.sceneDepth == 0xffffffffu) return 1.0;
    return textures[NonUniformResourceIndex(pc.sceneDepth)].SampleLevel(samplers[NonUniformResourceIndex(pc.sampler)], uv, 0.0).r;
}
)";
}
