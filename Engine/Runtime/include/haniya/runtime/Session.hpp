#pragma once
// v2 runtime session: owns World, Simulation, Resources, Script Host, AudioQueue, and Recorder.
#include <haniya/extensions/Loader.hpp>
#include <haniya/import/Import.hpp>
#include <haniya/render/Frame.hpp>
#include <haniya/runtime/Project.hpp>
#include <haniya/script/Host.hpp>
#include <haniya/systems/Audio.hpp>
#include <haniya/world/Replay.hpp>
#include <functional>
#include <memory>
#include <optional>

namespace haniya::runtime {
using world::Status;

// What the graphics device reports; the defaults hold for every desktop Vulkan 1.3 driver.
struct DeviceLimits {
    std::uint32_t textureSize = 16384, cubeSize = 16384, textureLayers = 2048;
    std::uint64_t memory = 0;  // Device-local bytes, 0 when unknown.
};

struct HostCallbacks {
    DeviceLimits device;
    // Supplies the project's files; by default they are read below the project's folder.
    content::FileReader readFile;
    std::function<Status(world::World&, render::Resources&)> installExtra;
    std::function<Result<script::TextMetrics>(std::string_view, const script::TextStyle&)> measureText;
    std::function<Result<script::TextOutline>(std::string_view, const script::TextStyle&)> textOutline;
    std::function<Status(world::StepContext&, world::Target, const script::LabelDesc&)> setLabel;
    std::function<Status(world::World&)> updateLabels;
    // Sounds of the manifest and of asset.sound, by name, before the first cue that names them.
    std::function<void(const std::string& name, std::shared_ptr<const content::SoundAsset>)> addSound;
    // Fonts of asset.font; see script::Services::prepareFont.
    std::function<Result<std::function<void()>>(const std::string& name, const content::FontAsset&)> prepareFont;
    std::function<void(const systems::AudioCue&)> onAudioCue;
    std::function<void(const systems::SoundControl&)> onSoundControl;
    std::function<Status(const script::WindowRequest&)> setWindow;
    std::function<Status(const script::RumbleRequest&)> rumble;
    std::function<Status(const script::ShaderCompileRequest&)> compileShader;
    std::function<Status(const std::optional<script::AtmosphereDesc>&)> setAtmosphere;
    std::function<Status(const script::RenderPipelineDesc&)> setRenderPipeline;
    // Pixels of a texture drawn by a shader, in the layout of job.data.
    std::function<Result<std::vector<std::uint8_t>>(const script::TextureJob& job, render::Resources& resources)> renderTexture;
};

// Project limits with the engine's choice filled in for everything left open.
script::Budget scriptBudget(const ProjectLimits& limits);
render::Limits resourceLimits(const ProjectLimits& limits, const DeviceLimits& device);

class Session {
public:
    // Without a budget the project's own limits apply.
    static Result<std::unique_ptr<Session>> open(const std::filesystem::path& projectPath, std::uint64_t seed = 1,
                                                 HostCallbacks callbacks = {}, std::optional<script::Budget> budget = {});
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
    std::vector<systems::SoundControl> drainSoundControls();

    [[nodiscard]] Status recordStart(std::uint64_t every = 1);
    [[nodiscard]] Result<world::Recording> recordFinish();
    [[nodiscard]] Result<world::ReplayReport> verifyReplay(const world::Recording& recording, HostCallbacks callbacks = {}) const;

    static Result<std::vector<script::Source>> loadSources(const ProjectManifest& manifest);
    static Result<std::string> dumpDts(const std::filesystem::path& projectPath);

private:
    explicit Session(ProjectManifest manifest);
    Result<std::vector<std::uint8_t>> readFile(std::string_view path) const;  // Below the project root.
    Result<std::vector<std::uint8_t>> findFile(std::string_view path) const;  // The extension may be missing.
    [[nodiscard]] Status loadSounds();  // Those of the manifest.
    [[nodiscard]] Status syncLabels();
    [[nodiscard]] Status renderTextures();  // Carries out ctx.renderTexture calls of the last step.

    ProjectManifest manifest_;
    // extensions_ MUST be declared before simulation_ and host_ so DLLs unload last.
    std::unique_ptr<extensions::ExtensionManager> extensions_;
    std::shared_ptr<const assets::Importers> importers_;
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
    std::vector<systems::SoundControl> pendingControls_, drainedControls_;
    std::unique_ptr<world::Recorder> recorder_;
    std::optional<std::string> lastRecordedInput_;
};
}
