#pragma once
// v2 runtime session: owns World, Simulation, Resources, Script Host, AudioQueue, and Recorder.
#include <haniya/extensions/Loader.hpp>
#include <haniya/render/Frame.hpp>
#include <haniya/runtime/Project.hpp>
#include <haniya/script/Host.hpp>
#include <haniya/systems/Audio.hpp>
#include <haniya/world/Replay.hpp>
#include <functional>
#include <memory>

namespace haniya::runtime {
using world::Status;

struct HostCallbacks {
    std::function<Status(world::World&, render::Resources&)> installExtra;
    std::function<Result<script::TextMetrics>(std::string_view, const script::TextStyle&)> measureText;
    std::function<Status(world::StepContext&, world::Target, const script::LabelDesc&)> setLabel;
    std::function<Status(world::World&)> updateLabels;
    std::function<void(const systems::AudioCue&)> onAudioCue;
    std::function<Status(const script::ShaderCompileRequest&)> compileShader;
    std::function<Status(const std::optional<script::AtmosphereDesc>&)> setAtmosphere;
    std::function<Status(const script::RenderPipelineDesc&)> setRenderPipeline;
};

class Session {
public:
    static Result<std::unique_ptr<Session>> open(const std::filesystem::path& projectPath, std::uint64_t seed = 1,
                                                 HostCallbacks callbacks = {}, script::Budget budget = {});
    ~Session();
    Session(const Session&) = delete;
    Session& operator=(const Session&) = delete;

    const ProjectManifest& manifest() const noexcept { return manifest_; }
    world::World& world() noexcept { return world_; }
    const world::World& world() const noexcept { return world_; }
    world::Simulation& simulation() noexcept { return *simulation_; }
    const world::Simulation& simulation() const noexcept { return *simulation_; }
    render::Resources& resources() noexcept { return resources_; }
    const render::Resources& resources() const noexcept { return resources_; }
    script::Host& host() noexcept { return *host_; }
    const script::Host& host() const noexcept { return *host_; }
    const extensions::ExtensionManager& extensions() const noexcept { return *extensions_; }

    void setInput(const script::InputState& input);
    const script::InputState& input() const noexcept;

    [[nodiscard]] Result<world::StepReport> step();
    [[nodiscard]] Result<std::shared_ptr<const render::Frame>> extract(std::uint64_t frameNumber);
    [[nodiscard]] Status reload(std::optional<std::vector<script::Source>> overrideSources = std::nullopt);

    std::vector<systems::AudioCue> drainAudio();

    [[nodiscard]] Status recordStart(std::uint64_t every = 1);
    [[nodiscard]] Result<world::Recording> recordFinish();
    [[nodiscard]] Result<world::ReplayReport> verifyReplay(const world::Recording& recording, HostCallbacks callbacks = {}) const;

    static Result<std::vector<script::Source>> loadSources(const ProjectManifest& manifest);
    static Result<std::string> dumpDts(const std::filesystem::path& projectPath);

private:
    explicit Session(ProjectManifest manifest);
    [[nodiscard]] Status syncLabels();

    ProjectManifest manifest_;
    // extensions_ MUST be declared before simulation_ and host_ so DLLs unload last.
    std::unique_ptr<extensions::ExtensionManager> extensions_;
    render::Resources resources_;
    world::World world_;
    std::unique_ptr<world::Simulation> simulation_;
    std::unique_ptr<script::Host> host_;
    render::FrameExtractor extractor_;
    systems::AudioQueue audioQueue_;
    HostCallbacks callbacks_;
    script::Budget budget_;
    std::vector<systems::AudioRequest> pendingSounds_;
    std::vector<systems::AudioCue> drainedAudio_;
    std::unique_ptr<world::Recorder> recorder_;
    std::optional<std::string> lastRecordedInput_;
};
}
