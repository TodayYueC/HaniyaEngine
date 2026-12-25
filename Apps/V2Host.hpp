#pragma once
// A v2 project without a window: runs it, answers the operations of `haniya v2` and draws pictures of it.
#include "BakePainter.hpp"
#include "DebugLines.hpp"
#include "GpuReads.hpp"
#include "V2Text.hpp"
#include "VulkanObservation.hpp"
#include <haniya/native/Native.hpp>
#include <haniya/systems/Mixer.hpp>
#include <haniya/runtime/Session.hpp>
#include <nlohmann/json.hpp>
#include <filesystem>
#include <stdexcept>

namespace haniya {
struct V2Host {
    using Json = nlohmann::json;

    std::uint32_t width = 320, height = 180;
    std::unique_ptr<gpu::Instance> instance;
    std::unique_ptr<gpu::Device> device;
    std::unique_ptr<gpu::ShaderCompiler> compiler;
    std::unique_ptr<renderer::Materials> materials;
    std::unique_ptr<DebugLines> debugLines;
    std::unique_ptr<BakePainter> painter;  // Before the session, which asks it.
    std::unique_ptr<V2TextBridge> textBridge;
    // What ctx.files keeps. A folder that lasts, set before open; otherwise a new one for every game, gone when it is closed.
    std::filesystem::path data;
    struct Scratch {
        std::filesystem::path path;
        ~Scratch();
    };
    // The sound of the steps, which nobody hears. `audio` measures it, and keeps it for a file when asked to.
    struct Heard {
        std::unique_ptr<systems::Mixer> mixer;
        std::vector<float> block, kept;
        double owed = 0, squares = 0;
        float peak = 0;
        std::uint64_t frames = 0, starved = 0;
        bool keep = false;
    } heard;
    std::unique_ptr<Scratch> scratch;  // Before the session, which writes until it ends.
    std::unique_ptr<runtime::Session> session;
    std::unique_ptr<native::Parts> native;
    std::unique_ptr<GpuReads> reads;  // What the game asks about its pictures.
    std::unique_ptr<VulkanObservation> observation;
    ObservedFrame image;
    std::vector<std::string> log;  // What the scripts printed; whoever reports it empties it.
    std::vector<std::string> slowContent;  // What the last open made again though nothing changed, and why.
    std::vector<std::string> warnings;     // Of the engine, each once, for the end of a run.
    Json takeLog();  // As one text, or null.
    bool server = false;                 // Set these before open.
    std::vector<std::string> arguments;
    std::shared_ptr<const world::Recording> replay;  // Played by the steps instead of input. Set before open.
    std::string scene;       // The one to start with, by name; otherwise what project.haniya says. Set before open.
    bool tests = false;      // Load *.test.js modules. Set before open.
    bool measuring = false;  // The device has timestamps, so `profile` works.
    std::function<void(std::string_view system, std::string_view part, double ms)> onPart;
    Json bindings_ = Json::object();  // What rebind stored; set it before open for those of an earlier run.

    // `gpu` is an adapter's index or part of its name; empty for the usual choice.
    V2Host(const gpu::InstanceOptions& options, const std::string& gpu, bool measure);
    void makeDevice(gpu::DeviceNeeds needs);
    void releaseDevice();  // While the instance can still report what goes wrong.
    void open(const std::filesystem::path& project, std::uint64_t seed);
    void close();  // Back to before open; the device and compiled shaders stay.
    Json run(const Json& op);
    void step();
    bool quit() const;  // The game asked to end.
    void checkViewport() const;
    std::uint64_t gpuBytes() const;

    void checkDrawn();  // What drawing would refuse of the materials in the picture, without drawing: tests do not draw.
private:
    void hear();  // One step.
    Json audio(const Json& op);
    void resetObservation();
    float timeAt(float alpha) const;
    void ensureFrame(float alpha = 1, bool live = false);
    Json query(const Json& op);
    Json profile(const Json& op);  // V2Profile.cpp

    gpu::DeviceOptions wanted_;
    std::uint64_t sequence{};
    bool hasMouse{false};
    std::string skyShader_, fogShader_;
    std::optional<float> envTime_;  // Otherwise the time of the last step, as in the player.
    std::optional<renderer::Atmosphere> atmosphere_;
    renderer::RenderPipelineDesc pipeline_;
    script::RenderSettings settings_;
    Json window_ = Json::object(), rumbles_ = Json::array();
    bool clipboardAsked_ = false;
};

namespace v2host {
std::filesystem::path executableDirectory();
std::string readText(const std::filesystem::path& file);
nlohmann::json diag(const base::Error& error);
[[noreturn]] void fail(const base::Error& error);
inline void check(const std::optional<base::Error>& error) {
    if (error) fail(*error);
}
template<class T> T require(base::Result<T> result) {
    if (auto* error = std::get_if<base::Error>(&result)) fail(*error);
    return std::get<T>(std::move(result));
}
}  // namespace v2host
}  // namespace haniya
