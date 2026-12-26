#pragma once
// JSON parsers for `haniya v2` CLI `atmosphere` and `pipeline` observation operations.
#include "Fields.hpp"
#include "V2Pipeline.hpp"
#include <haniya/render/Names.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <stdexcept>
#include <string>
#include <string_view>

namespace haniya::v2pipeline {

inline float reqFinite(const nlohmann::json& j, const char* key, float fallback) {
    if (!j.contains(key)) return fallback;
    const float v = j.at(key).get<float>();
    if (!std::isfinite(v)) throw std::invalid_argument(std::string(key) + " must be finite");
    return v;
}

inline render::Vec3 reqVec3(const nlohmann::json& j, const char* key, render::Vec3 fallback) {
    if (!j.contains(key)) return fallback;
    const auto& a = j.at(key);
    if (!a.is_array() || a.size() != 3) throw std::invalid_argument(std::string(key) + " must be [x, y, z]");
    render::Vec3 v{a[0].get<float>(), a[1].get<float>(), a[2].get<float>()};
    if (!std::isfinite(v.x) || !std::isfinite(v.y) || !std::isfinite(v.z))
        throw std::invalid_argument(std::string(key) + " must be finite");
    return v;
}

// The same names as RenderSettings in TypeScript.
inline script::RenderSettings jsonToSettings(const nlohmann::json& j) {
    script::RenderSettings s;
    onlyFields(j, "settings", {"antialias", "renderScale", "levelOfDetail", "shadows", "ambient", "interpolate"});
    s.renderScale = reqFinite(j, "renderScale", s.renderScale);
    s.levelOfDetail = reqFinite(j, "levelOfDetail", s.levelOfDetail);
    if (s.levelOfDetail < 0) throw std::invalid_argument("levelOfDetail must be 0 or more pixels");
    s.ambient = reqVec3(j, "ambient", s.ambient);
    s.interpolate = j.value("interpolate", s.interpolate);
    if (j.contains("antialias")) {
        const auto& a = j.at("antialias");
        onlyFields(a, "antialias", {"msaa", "taa", "fxaa"});
        s.msaa = a.value("msaa", s.msaa);
        s.taa = a.value("taa", s.taa);
        s.fxaa = a.value("fxaa", s.fxaa);
    }
    if (j.contains("shadows")) {
        const auto& v = j.at("shadows");
        onlyFields(v, "shadows", {"enabled", "distance", "cascades", "resolution", "bias", "normalBias", "lampResolution", "lampAtlas", "samples"});
        s.shadows.enabled = v.value("enabled", s.shadows.enabled);
        s.shadows.distance = reqFinite(v, "distance", s.shadows.distance);
        s.shadows.cascades = v.value("cascades", s.shadows.cascades);
        s.shadows.resolution = v.value("resolution", s.shadows.resolution);
        s.shadows.bias = reqFinite(v, "bias", s.shadows.bias);
        s.shadows.normalBias = reqFinite(v, "normalBias", s.shadows.normalBias);
        s.shadows.lampResolution = v.value("lampResolution", s.shadows.lampResolution);
        s.shadows.lampAtlas = v.value("lampAtlas", s.shadows.lampAtlas);
        s.shadows.samples = v.value("samples", s.shadows.samples);
    }
    return s;
}

template<class Tag>
inline render::Handle<Tag> parseJsonHandle(const nlohmann::json& v) {
    if (v.is_null()) return {};
    std::uint64_t packed = 0;
    if (v.is_number_unsigned()) packed = v.get<std::uint64_t>();
    else if (v.is_string()) {
        const auto& s = v.get_ref<const std::string&>();
        const auto [end, ec] = std::from_chars(s.data(), s.data() + s.size(), packed);
        if (ec != std::errc{} || end != s.data() + s.size())
            throw std::invalid_argument("handle '" + s + "' is not a uint64 decimal string");
    } else throw std::invalid_argument("handle must be uint64 or decimal string");
    if (packed == 0) return {};
    const auto gen = static_cast<std::uint32_t>(packed >> 32);
    const auto slot = static_cast<std::uint32_t>(packed & 0xFFFFFFFFu);
    if (gen == 0) throw std::invalid_argument("invalid handle (generation 0)");
    return render::Handle<Tag>{slot, gen};
}

inline renderer::Atmosphere jsonToAtmosphere(const nlohmann::json& j) {
    onlyFields(j, "atmosphere", {"op", "hdr", "toneMap", "exposure", "bloom", "fog", "sky", "ibl", "lut"});
    renderer::Atmosphere a;
    if (j.contains("hdr")) a.hdr = j.at("hdr").get<bool>();
    if (j.contains("toneMap")) {
        const auto s = j.at("toneMap").get<std::string>();
        if (s == "agx") a.toneMap = renderer::ToneMap::AgX;
        else if (s == "acesFilmic") a.toneMap = renderer::ToneMap::ACESFilmic;
        else if (s == "neutral") a.toneMap = renderer::ToneMap::Neutral;
        else if (s == "none") a.toneMap = renderer::ToneMap::None;
        else throw std::invalid_argument("unknown toneMap '" + s + "'");
    }
    a.exposure = reqFinite(j, "exposure", a.exposure);
    if (j.contains("bloom")) {
        const auto& b = j.at("bloom");
        onlyFields(b, "bloom", {"enabled", "threshold", "softKnee", "intensity", "iterations"});
        if (b.contains("enabled")) a.bloom.enabled = b.at("enabled").get<bool>();
        a.bloom.threshold = reqFinite(b, "threshold", a.bloom.threshold);
        a.bloom.softKnee = reqFinite(b, "softKnee", a.bloom.softKnee);
        a.bloom.intensity = reqFinite(b, "intensity", a.bloom.intensity);
        if (b.contains("iterations")) a.bloom.iterations = b.at("iterations").get<std::uint32_t>();
    }
    if (j.contains("fog")) {
        const auto& f = j.at("fog");
        onlyFields(f, "fog", {"enabled", "shader", "density", "start", "end", "height", "heightFalloff", "color", "sunScatter", "sunColor"});
        if (f.contains("enabled")) a.fog.enabled = f.at("enabled").get<bool>();
        a.fog.shader = f.value("shader", a.fog.shader);
        a.fog.density = reqFinite(f, "density", a.fog.density);
        a.fog.start = reqFinite(f, "start", a.fog.start);
        a.fog.end = reqFinite(f, "end", a.fog.end);
        a.fog.height = reqFinite(f, "height", a.fog.height);
        a.fog.heightFalloff = reqFinite(f, "heightFalloff", a.fog.heightFalloff);
        a.fog.color = reqVec3(f, "color", a.fog.color);
        a.fog.sunScatter = reqFinite(f, "sunScatter", a.fog.sunScatter);
        a.fog.sunColor = reqVec3(f, "sunColor", a.fog.sunColor);
    }
    if (j.contains("sky")) {
        const auto& s = j.at("sky");
        onlyFields(s, "sky", {"mode", "shader", "texture", "zenith", "horizon", "ground", "sunDirection", "sunColor", "sunIntensity", "exposure"});
        if (s.contains("mode")) {
            const auto m = s.at("mode").get<std::string>();
            if (m == "gradient") a.sky.mode = renderer::SkyMode::Gradient;
            else if (m == "rayleighMie") a.sky.mode = renderer::SkyMode::RayleighMie;
            else if (m == "none") a.sky.mode = renderer::SkyMode::None;
            else throw std::invalid_argument("unknown sky.mode '" + m + "'");
        }
        a.sky.shader = s.value("shader", a.sky.shader);
        if (s.contains("texture")) a.sky.texture = parseJsonHandle<render::TextureTag>(s.at("texture"));
        a.sky.zenith = reqVec3(s, "zenith", a.sky.zenith);
        a.sky.horizon = reqVec3(s, "horizon", a.sky.horizon);
        a.sky.ground = reqVec3(s, "ground", a.sky.ground);
        if (s.contains("sunDirection") && !s.at("sunDirection").is_null())
            a.sky.sunDirection = reqVec3(s, "sunDirection", {0, 1, 0});
        if (s.contains("sunColor") && !s.at("sunColor").is_null())
            a.sky.sunColor = reqVec3(s, "sunColor", {1, 1, 1});
        a.sky.sunIntensity = reqFinite(s, "sunIntensity", a.sky.sunIntensity);
        a.sky.exposure = reqFinite(s, "exposure", a.sky.exposure);
    }
    if (j.contains("ibl")) {
        const auto& i = j.at("ibl");
        onlyFields(i, "ibl", {"enabled", "intensity", "envSize", "irradianceSize", "prefilterSize", "irradiance", "reflections", "version"});
        if (i.contains("enabled")) a.ibl.enabled = i.at("enabled").get<bool>();
        a.ibl.intensity = reqFinite(i, "intensity", a.ibl.intensity);
        if (i.contains("envSize")) a.ibl.envSize = i.at("envSize").get<std::uint32_t>();
        if (i.contains("irradianceSize")) a.ibl.irradianceSize = i.at("irradianceSize").get<std::uint32_t>();
        if (i.contains("prefilterSize")) a.ibl.prefilterSize = i.at("prefilterSize").get<std::uint32_t>();
        if (i.contains("irradiance")) a.ibl.irradiance = parseJsonHandle<render::TextureTag>(i.at("irradiance"));
        if (i.contains("reflections")) a.ibl.reflections = parseJsonHandle<render::TextureTag>(i.at("reflections"));
        if (i.contains("version")) a.ibl.version = i.at("version").get<std::uint32_t>();
    }
    if (j.contains("lut")) {
        const auto& l = j.at("lut");
        onlyFields(l, "lut", {"texture", "intensity", "encoded"});
        if (l.contains("texture")) a.lut.texture = parseJsonHandle<render::TextureTag>(l.at("texture"));
        a.lut.intensity = reqFinite(l, "intensity", a.lut.intensity);
        a.lut.encoded = l.value("encoded", a.lut.encoded);
    }
    return a;
}

inline renderer::RenderPipelineDesc jsonToPipeline(const nlohmann::json& j) {
    onlyFields(j, "pipeline", {"op", "targets", "passes"});
    renderer::RenderPipelineDesc p;
    if (j.contains("targets")) {
        for (const auto& t : j.at("targets")) {
            onlyFields(t, "pipeline.targets", {"name", "width", "height", "scale", "format"});
            renderer::RenderTargetDesc td;
            td.name = t.at("name").get<std::string>();
            if (t.contains("width")) td.width = t.at("width").get<std::uint32_t>();
            if (t.contains("height")) td.height = t.at("height").get<std::uint32_t>();
            td.scale = reqFinite(t, "scale", td.scale);
            if (t.contains("format")) {
                const auto f = render::named<render::PixelFormat>(t.at("format").get<std::string>());
                if (!f) throw std::invalid_argument("target.format: " + render::expected<render::PixelFormat>());
                td.format = *f;
            }
            p.targets.push_back(std::move(td));
        }
    }
    if (j.contains("passes")) {
        for (const auto& jp : j.at("passes")) {
            onlyFields(jp, "pipeline.passes", {"name", "kind", "slot", "shader", "after", "before", "dispatch", "outputTarget", "outputTexture", "renderScene", "renderSky", "textures"});
            renderer::RenderPassDesc rp;
            rp.name = jp.at("name").get<std::string>();
            if (jp.contains("kind")) {
                const auto k = jp.at("kind").get<std::string>();
                if (k == "graphics") rp.kind = renderer::PassKind::Graphics;
                else if (k == "compute") rp.kind = renderer::PassKind::Compute;
                else throw std::invalid_argument("unknown pass kind '" + k + "'");
            }
            if (jp.contains("slot")) {
                const auto slot = render::named<render::PassSlot>(jp.at("slot").get<std::string>());
                if (!slot) throw std::invalid_argument("pass.slot: " + render::expected<render::PassSlot>());
                rp.slot = *slot;
            }
            if (jp.contains("shader")) rp.shader = jp.at("shader").get<std::string>();
            if (jp.contains("after")) rp.after = jp.at("after").get<std::vector<std::string>>();
            if (jp.contains("before")) rp.before = jp.at("before").get<std::vector<std::string>>();
            if (jp.contains("dispatch")) rp.dispatch = jp.at("dispatch").get<std::array<std::uint32_t, 3>>();
            if (jp.contains("outputTarget")) rp.outputTarget = jp.at("outputTarget").get<std::string>();
            if (jp.contains("outputTexture")) rp.outputTexture = parseJsonHandle<render::TextureTag>(jp.at("outputTexture"));
            if (jp.contains("renderScene")) rp.renderScene = jp.at("renderScene").get<bool>();
            if (jp.contains("renderSky")) rp.renderSky = jp.at("renderSky").get<bool>();
            if (jp.contains("textures")) {
                for (const auto& [k, v] : jp.at("textures").items()) {
                    renderer::PassTexture pt;
                    if (v.is_string()) pt.target = v.get<std::string>();
                    else if (v.is_object()) {
                        if (v.contains("target")) pt.target = v.at("target").get<std::string>();
                        if (v.contains("texture")) pt.texture = parseJsonHandle<render::TextureTag>(v.at("texture"));
                    }
                    rp.textures.emplace(k, std::move(pt));
                }
            }
            p.passes.push_back(std::move(rp));
        }
    }
    return p;
}

}  // namespace haniya::v2pipeline
