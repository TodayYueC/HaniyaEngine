#pragma once
// v2 runtime session: owns World, Simulation, Resources, Script Host, AudioQueue, and Recorder.
#include <haniya/content/Bake.hpp>
#include <haniya/extensions/Loader.hpp>
#include <haniya/import/Import.hpp>
#include <haniya/render/Frame.hpp>
#include <haniya/runtime/Project.hpp>
#include <haniya/runtime/Scene.hpp>
#include <haniya/script/Host.hpp>
#include <haniya/systems/Audio.hpp>
#include <haniya/world/Replay.hpp>
#include <chrono>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>

namespace haniya::net { class Network; }
namespace haniya::runtime {
using world::Status;

// What the graphics device reports; the defaults hold for every desktop Vulkan 1.3 driver.
struct DeviceLimits {
    std::uint32_t textureSize = 16384, cubeSize = 16384, textureLayers = 2048;
    std::uint64_t memory = 0;  // Device-local bytes, 0 when unknown.
    std::uint32_t sampleCounts = 1 | 4;  // Bit n set: n samples per pixel.
    std::uint32_t volumeSize = 2048;
};

// Whether the device can do what the settings ask for; ctx.setRenderSettings checks this too.
[[nodiscard]] Status checkSettings(const script::RenderSettings& settings, const DeviceLimits& device);

struct HostCallbacks {
    DeviceLimits device;
    // Supplies the project's files; by default they are read below the project's folder. Assets with onDemand ask from several threads at once.
    content::FileReader readFile;
    std::function<Status(world::World&, render::Resources&)> installExtra;
    std::function<Result<script::TextMetrics>(const script::TextContent&)> measureText;
    std::function<Result<script::TextOutline>(const script::TextContent&)> textOutline;
    std::function<Result<script::TextLayout>(const script::TextContent&)> layoutText;
    std::function<Status(world::StepContext&, world::Target, const script::LabelDesc&)> setLabel;
    std::function<Status(world::World&)> updateLabels;
    // Sounds of the manifest and of asset.sound, by name, before the first cue that names them.
    std::function<void(const std::string& name, std::shared_ptr<const content::SoundAsset>)> addSound;  // Null when it is unloaded.
    // Fonts of asset.font; see script::Services::prepareFont.
    std::function<Result<std::function<void()>>(const std::string& name, const content::FontAsset&)> prepareFont;
    std::function<void(const systems::AudioCue&)> onAudioCue;
    // Sounds that scripts make of samples, and the frames that are left of each open one.
    std::function<void(script::SoundFeed)> feedSound;
    std::function<std::vector<std::pair<std::uint64_t, std::size_t>>()> soundLevels;
    std::function<void(const systems::SoundControl&)> onSoundControl;
    // Lets an extension take part in the mix until what comes back is gone, which is before the extension is.
    std::function<std::shared_ptr<void>(const extensions::Mixing&)> addMixer;
    bool keepSounds = false;  // For drainAudio and drainSoundControls; whoever sets it calls them, or they pile up.
    std::function<Status(const script::WindowRequest&)> setWindow;
    std::function<Status(const script::RumbleRequest&)> rumble;
    // What saveBindings stored when the game ran before, and where to keep it now: the controls the player chose, as JSON.
    // When it fails the game goes on with them; warn is told and the script sees ctx.input.bindingsError.
    std::string savedBindings;
    std::function<Status(const std::string& json)> saveBindings;
    // What scripts print; see script::Services::print.
    std::function<void(std::string_view level, std::string_view line)> print;
    // Something the game can go on without, for the log.
    std::function<void(const std::string&)> warn;
    std::function<Status(const script::ShaderCompileRequest&)> compileShader;
    std::function<Status(const std::optional<script::AtmosphereDesc>&)> setAtmosphere;
    std::function<Status(const script::RenderPipelineDesc&)> setRenderPipeline;
    std::function<Status(const script::RenderSettings&)> setRenderSettings;
    content::Painter painter;  // Draws images that a build would bake; a release has them.
    // Development only; see the same names in script::Services.
    std::shared_ptr<script::LoadWatch> loading;
    std::function<void(std::span<const script::DebugLine>)> debugLines;
    std::function<void(std::string_view system, std::string_view part, double milliseconds)> partTime;
    bool tests = false;
    std::string scene;  // Starts with this scene file instead of the one that project.haniya names.
    std::shared_ptr<script::Opening> opening;  // When another thread waits for Session::open. That one calls moveHere before it goes on.
    // Where ctx.files keeps what a game writes, see UserFiles. Without it nothing is kept.
    std::filesystem::path userFolder;
    // A step begins only when all that scripts asked for before is done. Runs without a clock then always go the same way,
    // unless other computers take part: while a connection is open, steps take their real time.
    bool waitForRequests = false;
    // Played again: input and seed come from it, and what scripts ask for is not carried out, because it says what came
    // of that. Steps end with it, see Session::replayed.
    std::shared_ptr<const world::Recording> replay;
    // Remember where things were a step ago, which extract needs to show the time between steps.
    bool interpolation = false;
    // Questions for the graphics card, and the answers that have come; with `wait` those to all questions so far.
    // Without them, as on a server, scripts hear that they are unavailable.
    std::function<void(script::GpuRequest)> askGpu;
    std::function<std::vector<script::Arrival>(bool wait)> gpuAnswers;
    std::function<void(const script::Arriving& what, const std::function<bool()>& stopped)> prepareGpu;  // See script::Services.
    // Pixels of a texture drawn by a shader, in the layout of job.data.
    std::function<Result<std::vector<std::uint8_t>>(const script::TextureJob& job, render::Resources& resources)> renderTexture;
};

// Accepts what scripts ask of the renderer where nothing carries it out, as in replays and on servers: scripts cannot see
// what is drawn, so it never changes what happens in the game.
void seeNothing(HostCallbacks& callbacks);

// Project limits with the engine's choice filled in for everything left open.
script::Budget scriptBudget(const ProjectLimits& limits);
// A file that BuiltContent names, checked against its digest.
Result<std::vector<std::uint8_t>> readBuiltFile(const content::FileReader& read, const std::string& path, const std::string& sha256);
Result<std::vector<std::uint8_t>> readProjectFile(const std::filesystem::path& root, std::string_view path, content::ByteLimit limit);  // Below a root, no larger than the limit.
// What scripts name: a file of the project, or one that a package brings, as "@haniya/some-package/fonts/icons.ttf".
Result<std::vector<std::uint8_t>> readProjectFile(const ProjectManifest& manifest, std::string_view path, content::ByteLimit limit);
// The picture of window.loading. Any thread.
Result<render::TextureData> loadingImage(const ProjectManifest& manifest);
render::Limits resourceLimits(const ProjectLimits& limits, const DeviceLimits& device);

class ActionMap;
class UserFiles;
class OpenScenes;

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
    // The world at `alpha` between the last two steps; 1 is its present state. Below 1 needs HostCallbacks::interpolation.
    [[nodiscard]] Result<std::shared_ptr<const render::Frame>> extract(std::uint64_t frameNumber, float alpha = 1);
    // This step's movement of an entity, and of all below it, is shown at once.
    void skipInterpolation(world::EntityHandle entity) { jumped_.push_back(entity); }
    [[nodiscard]] Status reload(std::optional<std::vector<script::Source>> overrideSources = std::nullopt);

    std::vector<systems::AudioCue> drainAudio();
    std::vector<systems::SoundControl> drainSoundControls();

    [[nodiscard]] Status recordStart(std::uint64_t every = 1);
    [[nodiscard]] Result<world::Recording> recordFinish();
    bool replayed() const noexcept;  // HostCallbacks::replay is over: at its end, or where the game broke. One that differs from the recording goes on with its inputs.
    world::ReplayReport replayReport() const;
    [[nodiscard]] Result<world::ReplayReport> verifyReplay(const world::Recording& recording, HostCallbacks callbacks = {}) const;

    // *.test.js modules belong to `haniya test` alone.
    static Result<std::vector<script::Source>> loadSources(const ProjectManifest& manifest, bool tests = false);
    // The scene the project started with, and what stands for its objects and the members of their models.
    const std::optional<Scene>& scene() const noexcept { return scene_; }
    std::optional<world::EntityHandle> sceneEntity(std::string_view object, std::string_view member = {}) const;
    // Everything the scene file holds of changes by hand, and how the code stands to it now.
    const std::vector<EditState>& edits() const noexcept;
    // An object of the scene (by id or name) or a member of it with everything below it, as a model. Not in releases.
    [[nodiscard]] Result<Taken> take(std::string_view object, std::string_view member = {});
    // For editing, not in releases either. Fields are those of MemberEdit.
    [[nodiscard]] Result<FieldState> field(std::string_view object, std::string_view member, const std::string& name);
    // One object, without its members, by id, name or the map it shows; and where a member stands in the space of the object's parent.
    [[nodiscard]] Result<PlacedThing> thing(std::string_view object) const;
    [[nodiscard]] Result<world::Transform> placeOf(std::string_view object, std::string_view member);
    [[nodiscard]] Result<std::vector<PlacedThing>> placed();  // Everything the scene and maps of modules place.
    // Shows another state of the scene, with the assets it names. What did not change stays as the game left it.
    // After an error everything is as before.
    [[nodiscard]] Status changeScene(std::optional<Scene> scene, std::vector<SceneEntry> scenes, std::vector<AssetEntry> assets);
    // Reads the other scene files again and shows what is different about them.
    [[nodiscard]] Status refreshScenes();
    // Loads a scene and looks up everything in it without placing it: what is wrong with it, and how its changes by hand stand.
    [[nodiscard]] Result<std::vector<EditState>> examineScene(const std::string& name);
    static Result<std::string> dumpDts(const std::filesystem::path& projectPath);
    static Result<std::string> dumpDts();  // What every project has.

private:
    explicit Session(ProjectManifest manifest);
    Result<std::vector<std::uint8_t>> readFile(std::string_view path) const;  // Below the project root.
    Result<std::vector<std::uint8_t>> findFile(std::string_view path) const;  // The extension may be missing.
    [[nodiscard]] Status loadBuilt(script::Services&) const;
    static Result<std::string> declarationsOf(const ProjectManifest*);
    [[nodiscard]] Status showScenes();
    [[nodiscard]] Status loadSounds();  // Those of the manifest.
    void restoreBindings();
    void saveBindings();
    void recordInput();
    [[nodiscard]] Status playBack();
    Result<world::Binding> applyRecorded(const world::Change& change);
    [[nodiscard]] Status receive();  // What came of the requests of earlier steps.
    [[nodiscard]] Status syncLabels();
    [[nodiscard]] Status renderTextures();  // Carries out ctx.renderTexture calls of the last step.

    ProjectManifest manifest_;
    // extensions_ MUST be declared before simulation_ and host_ so DLLs unload last.
    std::unique_ptr<extensions::ExtensionManager> extensions_;
    std::vector<std::shared_ptr<void>> mixing_;  // From the first step on.
    std::shared_ptr<const assets::Importers> importers_;
    render::Resources resources_;
    world::World world_;
    std::unique_ptr<world::Simulation> simulation_;
    // After resources_, which labels give back to, and before host_, whose threads read files to the end.
    HostCallbacks callbacks_;
    script::ClockLog clock_;
    std::unique_ptr<script::Host> host_;
    render::FrameExtractor extractor_;
    render::Motion motion_;
    std::vector<world::EntityHandle> jumped_;
    systems::AudioQueue audioQueue_;
    std::unique_ptr<ActionMap> actionMap_;
    std::map<std::uint64_t, std::size_t> levels_;  // What the scripts know of soundLevels.
    std::unique_ptr<net::Network> net_;
    std::chrono::steady_clock::time_point lastStep_{};  // While waitForRequests is set.
    std::unique_ptr<UserFiles> files_;  // None in a replay, whose recording says what came of every request.
    std::optional<std::string> bindingsError_;
    script::Budget budget_;
    std::vector<systems::AudioRequest> pendingSounds_;
    std::set<std::string> sounds_;  // Those of the content, by key; for playSound to know a wrong name.
    std::vector<script::SoundFeed> pendingFeeds_;
    std::vector<script::Arrival> refused_;  // Questions for a graphics card that is not there.
    std::vector<systems::AudioCue> drainedAudio_;
    std::vector<systems::SoundControl> pendingControls_, drainedControls_;
    std::unique_ptr<world::Recorder> recorder_;
    std::optional<world::Playback> playback_;
    std::optional<Scene> scene_;
    Scenes sceneFiles_;  // As the files have them; none in a release.
    std::unique_ptr<OpenScenes> scenes_;
    std::optional<std::string> lastRecordedInput_, lastRecordedSystem_;
};
}
