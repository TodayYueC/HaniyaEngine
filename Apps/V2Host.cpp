#include "V2Host.hpp"
#include "V2InputJson.hpp"
#include "Png.hpp"
#include "ProcessMemory.hpp"
#include "V2PipelineJson.hpp"
#include "TextureBaker.hpp"
#include <haniya/renderer/Baked.hpp>
#include <haniya/renderer/Library.hpp>
#include "ShaderMemory.hpp"
#include "V2Shaders.hpp"
#include "V2Sound.hpp"
#include "V2Command.hpp"
#include <haniya/cook/Reuse.hpp>
#include <haniya/base/Digest.hpp>
#include <haniya/base/Paths.hpp>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <iostream>
#include <random>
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
    if (!in) throw std::runtime_error("cannot read " + base::pathText(file));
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

V2Host::V2Host(const gpu::InstanceOptions& options, const std::string& gpu, bool measure)
    : instance(require(gpu::Instance::create(options))), measuring(measure) {
    wanted_.timing = wanted_.stageTiming = measure;
    wanted_.adapter = v2pipeline::adapterNamed(*instance, gpu);
    compiler = require(gpu::ShaderCompiler::create());
    materials = require(renderer::bakedMaterials());
    makeDevice({});
}

void V2Host::makeDevice(gpu::DeviceNeeds needs) {
    if (device && device->needs() == needs) return;
    debugLines.reset();
    painter.reset();
    device.reset();
    wanted_.needs = std::move(needs);
    device = require(instance->createDevice(wanted_));
    debugLines = std::make_unique<DebugLines>(*device, *compiler);
    painter = std::make_unique<BakePainter>(device.get());
}

V2Host::Scratch::~Scratch() {
    std::error_code gone;
    fs::remove_all(path, gone);
}

void V2Host::open(const fs::path& projectPath, std::uint64_t seed) {
    const auto manifest = require(runtime::loadProject(projectPath));
    const auto plan = require(native::plan(manifest.extensions, *instance, wanted_.adapter));
    makeDevice(plan.needs);
    // A release is to run here as it does for players, who get what is compiled and nothing else.
    renderer::attachCompiler(*materials, manifest.built && !manifest.built->shaderCompiler ? nullptr : compiler.get());
    if (!manifest.built) rememberShaders(*compiler, manifest);
    compiler->setFiles(v2shaders::includes(manifest.shadersDir, v2shaders::projectFiles(manifest)));
    check(v2shaders::loadProjectShaders(manifest, *materials));
    const fs::path exeDir = executableDirectory();
    textBridge = std::make_unique<V2TextBridge>(exeDir / "fonts/NotoSans-Regular.ttf",
                                                exeDir / "fonts/NotoSansSC-Regular.otf");
    auto callbacks = textBridge->callbacks(manifest);
    callbacks.compileShader = [this](const script::ShaderCompileRequest& req) -> world::Status {
        return materials->compile(req);
    };
    callbacks.setAtmosphere = [this](const std::optional<script::AtmosphereDesc>& desc) -> world::Status {
        atmosphere_ = desc;
        if (observation) observation->setAtmosphere(atmosphere_);
        return {};
    };
    callbacks.setRenderPipeline = [this](const script::RenderPipelineDesc& desc) -> world::Status {
        pipeline_ = desc;
        if (observation) observation->setRenderPipeline(pipeline_);
        return {};
    };
    callbacks.setRenderSettings = [this](const script::RenderSettings& settings) -> world::Status {
        settings_ = settings;
        return {};
    };
    callbacks.interpolation = true;
    callbacks.keepSounds = true;  // The operation audio lists them.
    callbacks.painter = painter->painter(manifest.shadersDir);
    reads = std::make_unique<GpuReads>(*device);
    callbacks.askGpu = [this](script::GpuRequest request) { reads->ask(std::move(request)); };
    // Without a clock a step waits for the answers, and is drawn for them when nobody else had a picture taken of it.
    callbacks.gpuAnswers = [this](bool wait) {
        if (reads->waiting()) {
            image = {};
            ensureFrame(1, true);
            image = {};
        }
        return reads->take(wait);
    };
    callbacks.renderTexture = [this](const script::TextureJob& job, render::Resources& resources) {
        return bakeTexture(*device, *materials, resources, job.data, job.pass);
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
    if (data.empty()) scratch.reset(new Scratch{fs::temp_directory_path() / ("haniya-data-" + std::to_string(std::random_device{}()) + std::to_string(std::random_device{}()))});
    heard = {};
    heard.mixer = std::make_unique<systems::Mixer>(manifest.limits.voices);
    connect(callbacks, *heard.mixer);
    callbacks.userFolder = data.empty() ? scratch->path : data;
    callbacks.waitForRequests = true;  // There is no clock here either.
    if (!bindings_.empty()) callbacks.savedBindings = bindings_.dump();
    callbacks.saveBindings = [this](const std::string& json) -> world::Status {
        bindings_ = Json::parse(json);
        return {};
    };
    callbacks.warn = [this](const std::string& message) {
        if (std::find(warnings.begin(), warnings.end(), message) == warnings.end()) warnings.push_back(message);
    };
    callbacks.print = [this](std::string_view level, std::string_view line) { log.push_back((level == "log" ? "" : std::string(level) + ": ") + std::string(line)); };
    callbacks.debugLines = [this](std::span<const script::DebugLine> lines) {
        debugLines->add(lines, session->simulation().tick().value, session->manifest().tickHz);
    };
    callbacks.tests = tests;
    callbacks.scene = scene;
    if (measuring) callbacks.partTime = [this](std::string_view system, std::string_view part, double ms) {
        if (onPart) onPart(system, part, ms);
    };
    callbacks.replay = replay;
    // Static content whose code did not change comes from the build cache, as in a preview.
    if (!manifest.built) {
        auto reused = cook::reuseGenerators(manifest, textHost(), [this](std::vector<std::string> lines) { slowContent = std::move(lines); });
        if (auto* error = std::get_if<base::Error>(&reused)) std::cerr << "static content is made anew every time: " << error->path << ": " << error->message << "\n";
        else callbacks.loading = std::get<0>(std::move(reused));
    }
    session = require(runtime::Session::open(manifest.manifestPath, seed, std::move(callbacks)));
    native = require(native::Parts::start(*device, session->extensions(), plan));
    script::InputState in = session->input();
    in.width = in.logicalWidth = width;
    in.height = in.logicalHeight = height;
    in.system.sampleCounts = v2pipeline::sampleCounts(device->adapter());
    if (native) in.system.native = native->problems();
    in.system.server = server;
    in.system.arguments = arguments;
    session->setInput(in);
    resetObservation();
}

// A new observer has no render state of its own; it takes over all of the session's.
void V2Host::resetObservation() {
    observation = std::make_unique<VulkanObservation>(*device, *materials, session->resources(), width, height);
    observation->setOptions([this](renderer::Options& options) {
        v2pipeline::apply(settings_, options);
        options.mergeDraws = session->manifest().optimize.mergeDraws;
        if (native) options.native = native->recorder();
    });
    observation->setAtmosphere(atmosphere_);
    observation->setRenderPipeline(pipeline_);
    observation->setOverlay([this](gpu::CommandList& list, gpu::TextureHandle target, const render::Frame& frame) {
        return debugLines->draw(list, target, frame);
    });
    observation->setCompanion({[this](renderer::Options& options) { reads->before(options); },
                               [this](renderer::Renderer& renderer, gpu::CommandList& list, const std::shared_ptr<const render::Frame>& frame, const renderer::Options& options,
                                      renderer::Stats& stats) { return reads->after(renderer, list, frame, options, width, height, stats); },
                               [this](gpu::Ticket ticket) { reads->submitted(ticket); }});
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
    hear();
    auto in = session->input();
    in.beginStep();
    in.mouseLocked = window_.value("mouseLocked", false) && in.focused;
    in.fullscreen = window_.value("fullscreen", session->manifest().window.fullscreen);
    in.textInput = window_.contains("textInput") && !window_.at("textInput").is_null();
    if (std::exchange(clipboardAsked_, false)) in.clipboard = window_.value("clipboard", std::string{});
    session->setInput(in);
}

void V2Host::checkDrawn() {
    const auto frame = require(session->extract(++sequence));
    for (std::size_t i = 0; i < frame->materials.size(); ++i) check(materials->inputsOf(frame->materials[i].second, frame->materialNames[i], frame->uniforms));
}

Json V2Host::takeLog() {
    if (log.empty()) return nullptr;
    std::string text;
    for (const auto& line : std::exchange(log, {})) (text += text.empty() ? "" : "\n") += line;
    return text;
}

void V2Host::releaseDevice() {
    image = {};
    observation.reset();
    reads.reset();
    native.reset();
    debugLines.reset();
    materials.reset();
    painter.reset();
    (void)device->waitIdle();
    device.reset();
}

void V2Host::close() {
    image = {};
    observation.reset();  // Before the resources of the session it draws.
    reads.reset();
    native.reset();
    session.reset();
    scratch.reset();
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
}  // namespace haniya
