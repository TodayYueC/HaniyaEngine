#include "V2Host.hpp"
#include "V2InputJson.hpp"
#include "Png.hpp"
#include "ProcessMemory.hpp"
#include "V2PipelineJson.hpp"
#include "TextureBaker.hpp"
#include "V2Shaders.hpp"
#include <haniya/base/Digest.hpp>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <iostream>
#include <stdexcept>
#include <utility>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#elif defined(__linux__)
#include <unistd.h>
#endif

namespace haniya {
namespace fs = std::filesystem;
using Json = nlohmann::json;
using namespace v2host;

fs::path v2host::executableDirectory() {
#ifdef _WIN32
    wchar_t buf[MAX_PATH * 4];
    const DWORD n = GetModuleFileNameW(nullptr, buf, static_cast<DWORD>(std::size(buf)));
    if (n > 0 && n < std::size(buf)) return fs::path(buf).parent_path();
#elif defined(__linux__)
    char buf[4096];
    const ssize_t n = readlink("/proc/self/exe", buf, sizeof(buf) - 1);
    if (n > 0) { buf[n] = '\0'; return fs::path(buf).parent_path(); }
#endif
    return fs::current_path();
}

std::string v2host::readText(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    if (!in) throw std::runtime_error("cannot read " + file.string());
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

Json v2host::diag(const base::Error& e) {
    return {{"code", base::codeName(e.code)}, {"path", e.path}, {"message", e.message}};
}

void v2host::fail(const base::Error& e) {
    throw std::runtime_error(std::string(base::codeName(e.code)) + " " + e.path + ": " + e.message);
}

namespace {
Json frameMeta(const ObservedFrame& img) {
    const auto& key = img.frame->key;
    base::Hasher h;
    h.text({reinterpret_cast<const char*>(img.rgba.data()), img.rgba.size()});
    Json skipped = Json::array();
    for (const auto& s : img.frame->skipped) skipped.push_back(diag(s.error));
    return {
        {"frameKey", {{"world", key.world}, {"frame", key.frame}, {"tick", key.tick}}},
        {"colorHash", base::hex(h.value())},
        {"viewport", {img.width, img.height}},
        {"iblRebuilds", img.stats.iblRebuilds},
        {"fallbacks", img.stats.fallbacks},
        {"skipped", std::move(skipped)},
    };
}
}  // namespace

V2Host::V2Host(const gpu::InstanceOptions& options, const std::string& gpu, bool measure)
    : instance(require(gpu::Instance::create(options))), measuring(measure) {
    gpu::DeviceOptions wanted;
    wanted.timing = wanted.stageTiming = measure;
    wanted.adapter = v2pipeline::adapterNamed(*instance, gpu);
    device = require(instance->createDevice(wanted));
    compiler = require(gpu::ShaderCompiler::create());
    materials = require(renderer::Materials::create(*compiler));
    debugLines = std::make_unique<DebugLines>(*device, *compiler);
}

void V2Host::open(const fs::path& projectPath, std::uint64_t seed) {
    const auto manifest = require(runtime::loadProject(projectPath));
    check(v2shaders::loadProjectShaders(manifest, *materials));
    const fs::path exeDir = executableDirectory();
    textBridge = std::make_unique<V2TextBridge>(exeDir / "fonts/NotoSans-Regular.ttf",
                                                exeDir / "fonts/NotoSansSC-Regular.otf");
    auto callbacks = textBridge->callbacks(manifest);
    callbacks.compileShader = [this](const script::ShaderCompileRequest& req) -> world::Status {
        return materials->compile(v2shaders::requestToShaderSource(req));
    };
    callbacks.setAtmosphere = [this](const std::optional<script::AtmosphereDesc>& desc) -> world::Status {
        atmosphere_ = desc ? std::optional<renderer::Atmosphere>(v2pipeline::toRendererAtmosphere(*desc)) : std::nullopt;
        if (observation) observation->setAtmosphere(atmosphere_);
        return {};
    };
    callbacks.setRenderPipeline = [this](const script::RenderPipelineDesc& desc) -> world::Status {
        pipeline_ = v2pipeline::toRendererPipeline(desc);
        if (observation) observation->setRenderPipeline(pipeline_);
        return {};
    };
    callbacks.setRenderSettings = [this](const script::RenderSettings& settings) -> world::Status {
        settings_ = settings;
        return {};
    };
    callbacks.interpolation = true;
    callbacks.renderTexture = [this](const script::TextureJob& job, render::Resources& resources) {
        return bakeTexture(*device, *materials, resources, job.data, v2pipeline::toRendererPass(job.pass));
    };
    // No window here, so requests are granted on paper: scripts see the state they asked for
    // and the window op reports it.
    callbacks.device = v2pipeline::deviceLimits(device->adapter());
    callbacks.setWindow = [this](const script::WindowRequest& r) -> world::Status {
        v2input::merge(window_, r);
        clipboardAsked_ |= r.requestClipboard;
        return {};
    };
    callbacks.rumble = [this](const script::RumbleRequest& r) -> world::Status {
        rumbles_.push_back({{"gamepad", r.gamepad}, {"low", r.low}, {"high", r.high}, {"leftTrigger", r.leftTrigger},
                            {"rightTrigger", r.rightTrigger}, {"seconds", r.seconds}});
        return {};
    };
    if (!bindings_.empty()) callbacks.savedBindings = bindings_.dump();
    callbacks.saveBindings = [this](const std::string& json) -> world::Status {
        bindings_ = Json::parse(json);
        return {};
    };
    callbacks.warn = [](const std::string& message) { std::cerr << message << "\n"; };
    callbacks.debugLines = [this](std::span<const script::DebugLine> lines) {
        debugLines->add(lines, session->simulation().tick().value, session->manifest().tickHz);
    };
    callbacks.tests = tests;
    if (measuring) callbacks.partTime = [this](std::string_view system, std::string_view part, double ms) {
        if (onPart) onPart(system, part, ms);
    };
    session = require(runtime::Session::open(manifest.manifestPath, seed, std::move(callbacks)));
    script::InputState in = session->input();
    in.width = in.logicalWidth = width;
    in.height = in.logicalHeight = height;
    in.system.sampleCounts = v2pipeline::sampleCounts(device->adapter());
    session->setInput(in);
    resetObservation();
}

// A new observer has no render state of its own; it takes over all of the session's.
void V2Host::resetObservation() {
    observation = std::make_unique<VulkanObservation>(*device, *materials, session->resources(), width, height);
    observation->setOptions([this](renderer::Options& options) { v2pipeline::apply(settings_, options); });
    observation->setAtmosphere(atmosphere_);
    observation->setRenderPipeline(pipeline_);
    observation->setOverlay([this](gpu::CommandList& list, gpu::TextureHandle target, const render::Frame& frame) {
        return debugLines->draw(list, target, frame);
    });
}

void V2Host::checkViewport() const {
    const auto most = device->adapter().maxTextureSize;
    if (width == 0 || height == 0 || width > most || height > most)
        throw std::invalid_argument("viewport must be 1.." + std::to_string(most) + " on " + device->adapter().name);
}

float V2Host::timeAt(float alpha) const {
    return envTime_ ? *envTime_ : float((double(session->simulation().tick().value) - 1 + alpha) / session->manifest().tickHz);
}

void V2Host::ensureFrame(float alpha, bool live) {
    if (image.frame) return;
    auto frame = require(session->extract(++sequence, session->simulation().tick().value ? alpha : 1));
    observation->setEnvironment(skyShader_, fogShader_, session->simulation().tick().value ? timeAt(alpha) : envTime_.value_or(0));
    observation->setLive(live);
    check(observation->enqueue(frame));
    image = require(observation->read(frame->key));
}

std::uint64_t V2Host::gpuBytes() const {
    std::uint64_t used = 0;
    for (const auto& heap : device->memory()) used += heap.allocated;
    return used;
}

bool V2Host::quit() const { return window_.value("quit", false); }

void V2Host::step() {
    image = {};
    debugLines->begin(session->simulation().tick().value);
    (void)require(session->step());
    auto in = session->input();
    in.beginStep();
    in.mouseLocked = window_.value("mouseLocked", false) && in.focused;
    in.fullscreen = window_.value("fullscreen", session->manifest().window.fullscreen);
    in.textInput = window_.contains("textInput") && !window_.at("textInput").is_null();
    if (std::exchange(clipboardAsked_, false)) in.clipboard = window_.value("clipboard", std::string{});
    session->setInput(in);
}

void V2Host::releaseDevice() {
    image = {};
    observation.reset();
    debugLines.reset();
    materials.reset();
    (void)device->waitIdle();
    device.reset();
}

void V2Host::close() {
    image = {};
    observation.reset();  // Before the resources of the session it draws.
    session.reset();
    debugLines->clear();
    hasMouse = false;
    skyShader_.clear();
    fogShader_.clear();
    envTime_.reset();
    atmosphere_.reset();
    pipeline_ = {};
    settings_ = {};
    window_ = Json::object();
    rumbles_ = Json::array();
    bindings_ = Json::object();
    clipboardAsked_ = false;
}

Json V2Host::query(const Json& op) {
    ensureFrame();
    const auto& frame = *image.frame;
    Json result = frameMeta(image);
    result["hit"] = nullptr;
    std::size_t idx = 0;
    if (op.contains("mesh")) {
        const auto name = op.at("mesh").get<std::string>();
        for (; idx < image.ids.size(); ++idx) {
            const auto* item = frame.item(image.ids[idx]);
            if (item && frame.meshes.at(item->meshIndex).second == name) break;
        }
        if (idx == image.ids.size()) return result;
    } else {
        const auto x = op.at("x").get<std::uint32_t>();
        const auto y = op.at("y").get<std::uint32_t>();
        if (x >= width || y >= height) throw std::invalid_argument("query pixel out of viewport");
        idx = std::size_t(y) * width + x;
    }
    const auto id = image.ids.at(idx);
    result["pixel"] = {idx % width, idx / width};
    result["id"] = id;
    result["depth"] = image.depth.at(idx);
    const auto* rgba = image.rgba.data() + 4 * idx;
    result["rgba"] = {rgba[0], rgba[1], rgba[2], rgba[3]};
    if (const auto* item = frame.item(id)) {
        const std::uint64_t packed = (std::uint64_t(item->entity.generation) << 32) | item->entity.slot;
        Json hit = {
            {"entitySlot", item->entity.slot},
            {"generation", item->entity.generation},
            {"entityId", std::to_string(packed)},
            {"mesh", frame.meshes.at(item->meshIndex).second},
            {"material", frame.materialNames.at(item->materialIndex)},
            {"origin", nullptr},
        };
        if (const auto* orig = world::originOf(session->world(), item->entity)) {
            hit["origin"] = {
                {"module", orig->module}, {"system", orig->system},
                {"location", session->host().source(orig->location)}, {"tick", orig->tick.value}
            };
            if (!orig->member.empty()) hit["origin"]["member"] = orig->member;
        }
        result["hit"] = std::move(hit);
    }
    return result;
}

Json V2Host::run(const Json& op) {
    const auto kind = op.at("op").get<std::string>();
    if (kind == "describe") {
        auto doc = Json::parse(session->host().describe());
        Json m = session->host().metrics();
        for (const auto& [k, v] : session->extensions().metrics()) m[k] = v;
        doc["metrics"] = std::move(m);
        return doc;
    }
    if (kind == "dts") return {{"dts", session->host().generateDts()}};
    if (kind == "viewport") {
        width = op.at("width").get<std::uint32_t>();
        height = op.at("height").get<std::uint32_t>();
        checkViewport();
        image = {};
        resetObservation();
        auto in = session->input();
        in.width = in.logicalWidth = width;
        in.height = in.logicalHeight = height;
        session->setInput(in);
        return {{"viewport", {width, height}}};
    }
    if (kind == "input") {
        auto in = session->input();
        v2input::apply(op, in, hasMouse);
        if (op.contains("clipboard")) window_["clipboard"] = op.at("clipboard").get<std::string>();  // For requestClipboard.
        session->setInput(in);
        return {{"focused", in.focused}};
    }
    if (kind == "action") {
        check(session->simulation().actions().queue(
            session->simulation().tick(), op.at("name").get<std::string>(), op.at("value").get<float>()));
        return {{"tick", session->simulation().tick().value}};
    }
    if (kind == "step") {
        const auto count = op.value("count", std::uint64_t{1});
        const bool drawn = op.value("render", false);  // Every step, as a window running at the step rate does.
        for (std::uint64_t i = 0; i < count && !quit(); ++i) {
            step();
            if (drawn) ensureFrame(1, true);
        }
        Json m = session->host().metrics();
        for (const auto& [k, v] : session->extensions().metrics()) m[k] = v;
        return {{"tick", session->simulation().tick().value}, {"metrics", std::move(m)}};
    }
    if (kind == "capture") {
        if (op.contains("alpha")) {
            const float alpha = op.at("alpha").get<float>();
            if (!(alpha >= 0 && alpha <= 1)) throw std::invalid_argument("capture.alpha must be 0..1, from the previous step to the last one");
            image = {};
            ensureFrame(alpha);
        }
        ensureFrame();
        const std::string outPath = op.at("path").get<std::string>();
        writePng(image.rgba, outPath, static_cast<int>(width), static_cast<int>(height));
        auto meta = frameMeta(image);
        meta["image"] = outPath;
        if (op.contains("alpha")) image = {};  // What follows looks at the present state again.
        return meta;
    }
    if (kind == "query") return query(op);
    if (kind == "audio") {
        return v2input::soundsJson(session->drainAudio(), session->drainSoundControls());
    }
    if (kind == "debug") {
        debugLines->visible = op.at("visible").get<bool>();
        image = {};
        return {{"visible", debugLines->visible}};
    }
    if (kind == "profile") return profile(op);
    if (kind == "memory") {
        const auto stats = session->resources().stats();
        return {{"processBytes", processMemory()}, {"gpuBytes", gpuBytes()}, {"scriptBytes", session->host().scriptBytes()},
                {"resources", {{"meshes", stats.meshes}, {"textures", stats.textures}, {"materials", stats.materials},
                               {"buffers", stats.buffers}, {"releasing", stats.releasing}, {"bytes", stats.bytes}}}};
    }
    if (kind == "window") return {{"window", window_}, {"bindings", bindings_}, {"rumble", std::exchange(rumbles_, Json::array())}};
    if (kind == "reload") {
        std::optional<std::vector<script::Source>> sources;
        if (op.contains("modules")) {
            sources.emplace();
            for (const auto& m : op.at("modules"))
                sources->push_back({m.at("path").get<std::string>(), m.at("code").get<std::string>()});
        }
        if (auto err = session->reload(std::move(sources)))
            return {{"ok", false}, {"diagnostic", diag(*err)}};
        image = {};
        return {{"ok", true}, {"reloads", session->host().reloads()}};
    }
    if (kind == "shader") {
        const auto src = v2shaders::jsonToShaderSource(op, session->manifest().root);
        if (auto err = materials->compile(src))
            return {{"ok", false}, {"diagnostic", diag(*err)}};
        image = {};
        return {{"ok", true}, {"name", src.name}};
    }
    if (kind == "env") {
        if (op.contains("skyShader"))
            skyShader_ = op.at("skyShader").is_null() ? std::string{} : op.at("skyShader").get<std::string>();
        if (op.contains("fogShader"))
            fogShader_ = op.at("fogShader").is_null() ? std::string{} : op.at("fogShader").get<std::string>();
        if (op.contains("time")) {
            envTime_.reset();
            if (!op.at("time").is_null()) envTime_ = v2pipeline::reqFinite(op, "time", 0);
        }
        image = {};
        return {{"skyShader", skyShader_}, {"fogShader", fogShader_}, {"time", envTime_.value_or(timeAt(1))}};
    }
    if (kind == "atmosphere") {
        if (op.value("reset", false) || (op.contains("atmosphere") && op.at("atmosphere").is_null())) {
            atmosphere_.reset();
        } else {
            const auto& body = op.contains("atmosphere") ? op.at("atmosphere") : op;
            atmosphere_ = v2pipeline::jsonToAtmosphere(body);
        }
        observation->setAtmosphere(atmosphere_);
        image = {};
        return {{"ok", true}, {"enabled", atmosphere_.has_value()}};
    }
    if (kind == "settings") {
        const auto next = v2pipeline::jsonToSettings(op.contains("settings") ? op.at("settings") : Json::object());
        check(runtime::checkSettings(next, v2pipeline::deviceLimits(device->adapter())));
        settings_ = next;
        image = {};
        return {{"ok", true}};
    }
    if (kind == "pipeline") {
        if (op.value("reset", false) || (op.contains("pipeline") && op.at("pipeline").is_null())) {
            pipeline_ = {};
        } else {
            const auto& body = op.contains("pipeline") ? op.at("pipeline") : op;
            pipeline_ = v2pipeline::jsonToPipeline(body);
        }
        observation->setRenderPipeline(pipeline_);
        image = {};
        return {{"ok", true}, {"targets", pipeline_.targets.size()}, {"passes", pipeline_.passes.size()}};
    }
    if (kind == "recordStart") {
        check(session->recordStart(op.value("every", std::uint64_t{1})));
        return {{"ok", true}};
    }
    if (kind == "recordFinish") {
        auto rec = require(session->recordFinish());
        const std::string text = world::encode(rec);
        if (op.contains("path")) {
            std::ofstream out(op.at("path").get<std::string>(), std::ios::binary);
            if (!out) throw std::runtime_error("cannot write replay file");
            out << text;
        }
        return {{"ticks", rec.ticks}, {"bytes", text.size()}};
    }
    if (kind == "replay") {
        auto rec = require(world::decode(readText(op.at("path").get<std::string>())));
        auto rep = require(session->verifyReplay(rec, textBridge->callbacks(session->manifest())));
        Json out = {{"matches", rep.matches()}, {"rebound", rep.rebound()}, {"compared", rep.compared}};
        if (rep.divergedAt) {
            out["divergedAt"] = rep.divergedAt->value;
            Json parts = Json::array();
            for (const auto& p : rep.parts) parts.push_back(p.name);
            out["parts"] = std::move(parts);
        }
        if (rep.error) out["error"] = diag(*rep.error);
        if (rep.rebound()) {
            Json mm = Json::array();
            for (const auto& m : rep.mismatches) mm.push_back({{"what", m.what}, {"name", m.name}});
            out["mismatches"] = std::move(mm);
        }
        return out;
    }
    throw std::invalid_argument("unknown v2 op: " + kind);
}
}  // namespace haniya
