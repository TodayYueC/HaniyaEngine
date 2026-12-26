#pragma once
// What the applications share between scripts and the renderer. Contains ZERO JSON and ZERO Slang dependencies so player.exe stays lightweight.
#include <haniya/gpu/Gpu.hpp>
#include <haniya/runtime/Session.hpp>
#include <haniya/renderer/Pipeline.hpp>
#include <haniya/renderer/Renderer.hpp>
#include <haniya/script/PipelineTypes.hpp>

#include <cmath>
#include <stdexcept>

namespace haniya::v2pipeline {

inline runtime::DeviceLimits deviceLimits(const gpu::Adapter& adapter) {
    return {adapter.maxTextureSize, adapter.maxCubeSize, adapter.maxTextureLayers, adapter.localMemory, adapter.sampleCounts, adapter.maxVolumeSize};
}

// By index or part of the name; nothing for the usual choice.
inline std::optional<std::uint32_t> adapterNamed(const gpu::Instance& instance, const std::string& wanted) {
    if (wanted.empty()) return {};
    std::string known;
    for (const auto& a : instance.adapters()) {
        if (wanted == std::to_string(a.index) || a.name.find(wanted) != std::string::npos) return a.index;
        known += (known.empty() ? "" : ", ") + std::to_string(a.index) + " " + a.name;
    }
    throw std::invalid_argument("--gpu " + wanted + ": no such adapter; there are " + known);
}

inline std::vector<std::uint32_t> sampleCounts(const gpu::Adapter& adapter) {
    std::vector<std::uint32_t> out;
    for (std::uint32_t n = 1; n && n <= adapter.sampleCounts; n <<= 1)
        if (adapter.sampleCounts & n) out.push_back(n);
    return out;
}

inline void apply(const script::RenderSettings& s, renderer::Options& options) {
    options.antialias.samples = s.msaa;
    options.antialias.temporal = s.taa;
    options.antialias.post = s.fxaa;
    options.renderScale = s.renderScale;
    options.levelOfDetail = s.levelOfDetail;
    options.ambient = s.ambient;
    options.shadows = s.shadows.enabled;
    options.shadowDistance = s.shadows.distance;
    options.shadowCascades = s.shadows.cascades;
    options.shadowSize = s.shadows.resolution;
    options.shadowBias = s.shadows.bias;
    options.shadowNormalBias = s.shadows.normalBias;
    options.lampShadowSize = s.shadows.lampResolution;
    options.shadowAtlas = s.shadows.lampAtlas;
    options.shadowSamples = s.shadows.samples;
}

}  // namespace haniya::v2pipeline
