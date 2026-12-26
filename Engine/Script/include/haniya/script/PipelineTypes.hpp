#pragma once
// What scripts say about rendering, in the types the renderer takes, and the settings of the whole image.
#include <haniya/render/Pipeline.hpp>
#include <haniya/render/Shading.hpp>

namespace haniya::script {

using ToneMapKind = render::ToneMap;
using SkyModeKind = render::SkyMode;
using PassSlotKind = render::PassSlot;
using BufferAccessKind = render::BufferAccess;
using StorageAccessKind = render::StorageAccess;
using PassKind = render::PassKind;
using AtmosphereDesc = render::Atmosphere;
using RenderTargetDesc = render::RenderTargetDesc;
using RenderPassDesc = render::RenderPassDesc;
using RenderPipelineDesc = render::RenderPipelineDesc;

// How the 3D image is drawn, apart from what is in it.
struct RenderSettings {
    std::uint32_t msaa = 1;
    bool taa = false, fxaa = false;
    float renderScale = 1;
    float levelOfDetail = 1;
    render::Vec3 ambient{.25f, .25f, .28f};
    struct Shadows {
        bool enabled = true;
        float distance = 60;
        std::uint32_t cascades = 3, resolution = 1024;
        float bias = 1e-4f, normalBias = 1.5f;
        std::uint32_t lampResolution = 1024, lampAtlas = 4096, samples = 16;
    } shadows;
    bool interpolate = true;
};

}  // namespace haniya::script
