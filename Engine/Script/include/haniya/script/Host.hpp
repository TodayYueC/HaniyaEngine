#pragma once
// v2 TypeScript runtime host (D-006 / D-007). Public header leaks zero JS runtime or JSON types.
#include <haniya/script/Types.hpp>
#include <memory>

namespace haniya::script {
class Host {
public:
    // Load ES2020+ JS modules (transpiled from TS) into a Simulation before Simulation::start().
    // Host should outlive Simulation::step() calls; if destroyed earlier, registered systems return world.locked.
    static Result<std::unique_ptr<Host>> load(Simulation& simulation, std::vector<Source> sources,
                                              std::string entry = {}, Budget budget = {}, Services services = {});
    ~Host();
    Host(const Host&) = delete;
    Host& operator=(const Host&) = delete;

    // Transactional hot reload between steps. Any error leaves the active runtime and world untouched.
    [[nodiscard]] Status reload(std::vector<Source> sources, std::string entry = {});

    void setInput(const InputState& input);
    const InputState& input() const noexcept;
    // Between steps. Those about requests of modules that were reloaded since are left out. A task that is not done yet is
    // waited for; its checksum becomes that of this run.
    [[nodiscard]] Status deliver(std::span<Arrival> arrivals);
    std::vector<Arrival> finishedTasks(bool wait);  // To deliver. With `wait` all that were started.

    // Single-source-of-truth metadata: JSON capability description and @haniya/engine .d.ts.
    std::string describe() const;
    std::string generateDts() const;
    static std::string builtinDts();
    static std::string generateDtsFor(const content::Registry& registry, const Services& services);

    // Direct typed column view for native C++ extension systems (enforces declared reads/writes).
    static Result<ColumnView> columnOf(world::StepContext& step, std::string_view component,
                                       std::string_view field, bool write);

    // The entities of such a component and its texts, in the order of the column.
    static Result<std::span<const EntityHandle>> entitiesOf(world::StepContext& step, std::string_view component);
    static Result<std::span<const std::string>> textsOf(world::StepContext& step, std::string_view component, std::string_view field);
    // Another number whenever one of these texts may have changed or stand elsewhere.
    static Result<std::uint64_t> textVersion(world::StepContext& step, std::string_view component, std::string_view field);

    // ctx.query for native systems: copies of the columns, built-in components included. Changes to
    // declared writes are checked and stored when run returns without an error.
    [[nodiscard]] Status query(world::StepContext& step, const std::vector<std::string>& components,
                               const std::function<Status(const NativeBatch&)>& run);

    // What content cost since the game was loaded, reloads included, by content::Lifetime.
    struct ContentWork {
        std::array<std::uint64_t, 3> generators{};  // Functions of defineAsset that ran.
        std::array<std::uint64_t, 3> evaluated{};   // Nodes computed.
        std::uint64_t packed{};                     // Products of the build in use now.
    };
    const ContentWork& contentWork() const noexcept;
    // From now on this thread runs the scripts, which must be the only one that does. For a game that another thread opened.
    [[nodiscard]] Status moveHere();
    // Makes or reads every asset with onDemand, says what is wrong with one, and keeps none.
    [[nodiscard]] Status tryOnDemand();

    // Machine code of the scripts, see Services::compiled.
    struct Compiled {
        std::size_t functions{};   // Those that have some.
        std::uint32_t returns{};   // How often one of them left something rare to the interpreter.
        std::uint32_t stopped{};   // Interpreted for good, because a script replaced something built in, such as Math.sin.
    };
    Compiled compiled() const;

    // A model among the content and the resources that show it. Null when there is no such model.
    struct Model {
        std::shared_ptr<const content::Value> value;
        const content::ModelAsset* model{};
        std::vector<render::MeshHandle> meshes;
        std::vector<render::MaterialHandle> materials;
    };
    std::optional<Model> model(const std::string& key) const;
    std::shared_ptr<const content::Value> content(const std::string& key) const;  // Null when there is none.
    std::uint64_t contentVersion(const std::string& key) const;                   // Another number when it was made anew; 0 when there is none.
    const render::Resources* resources() const noexcept;
    bool declares(const std::string& content) const;  // Also when it is not loaded.
    // The content a resource was made from: a model and which of its meshes or materials, or a material.
    struct Made {
        std::string key;
        std::size_t index = 0;
        std::shared_ptr<const content::Value> value;
    };
    std::optional<Made> sourceOf(render::MeshHandle) const;
    std::optional<Made> sourceOf(render::MaterialHandle) const;

    // What defineScene declared, by key.
    struct SceneContent {
        std::string key, location;
        std::shared_ptr<const content::SceneAsset> scene;
    };
    std::vector<SceneContent> scenes() const;
    std::optional<render::MaterialHandle> material(const std::string& key) const;  // Of a material, or the first of a model.
    // Gives an entity a component of the modules, or other values for it. `member` finds objects of the same scene.
    [[nodiscard]] Status setComponent(EntityHandle, const content::SceneComponent&, const std::function<std::optional<EntityHandle>(const std::string&)>& member);
    void removeComponent(EntityHandle, const std::string& name);
    // Services::content, startScene and extraBindings for another state of the scene files. True when modules have to be loaded anew for it.
    [[nodiscard]] bool setSceneContent(std::vector<content::Node>, std::string start, std::vector<world::Binding>);

    // ctx.scenes. After each step whoever runs the game carries out the work: scenes whose content is there go into the
    // world, and those that are not wanted any more leave it. Scene 0 is the one from the start.
    struct SceneWork {
        std::uint64_t id{};
        std::string name{};  // The key of its content.
        world::Transform place{};
        std::optional<EntityHandle> parent{};
        std::string location{};
        bool close = false;
    };
    std::vector<SceneWork> sceneWork();
    std::vector<std::uint64_t> sceneOpened(std::uint64_t id, EntityHandle root);  // Returns those it replaces, which are to be closed now.
    void sceneFailed(std::uint64_t id, const Error&);
    void sceneGone(std::uint64_t id);
    std::optional<std::string> startOpen() const;  // The name of scene 0 as long as it is there.
    struct SceneStatus {
        std::uint64_t id{};
        std::string name;
        bool open = false;  // Otherwise it is loading.
        EntityHandle root{};
    };
    std::vector<SceneStatus> openScenes() const;
    std::size_t contentTurn() const noexcept;  // Changes whenever content comes or goes.
    [[nodiscard]] Status loadNow(const std::string& asset);  // For tools: content on demand, with all it needs, as if a script had asked for it.
    void unload(const std::string& asset);

    const ComponentDesc* component(std::string_view name) const;
    // Services::tests. resumeTest runs a test up to its next yield and returns what it wants, as JSON: "ops" to apply
    // now, "after" the first step, and "steps" to run, a "request" to answer, "done" or "failed". See Lib/Testing.js.
    // Names the TypeScript instead of the transpiled module wherever `text` holds a place such as "dist/main.js:3:9".
    std::string source(std::string text) const;
    std::vector<TestInfo> tests() const;
    [[nodiscard]] Result<std::string> resumeTest(std::size_t test, std::string_view answer = "null", bool fresh = false);
    // The packages whose modules called definePackage, and what one answers to a question; both are JSON.
    std::vector<std::string> packages() const;
    [[nodiscard]] Result<std::string> askPackage(const std::string& name, std::string_view question = "null");
    std::size_t scriptBytes() const noexcept;  // In use by the script heap.
    std::vector<SystemDesc> systems() const;

    // Textures that committed steps asked shaders to draw, in order. The caller supplies the pixels.
    std::vector<TextureJob> drainTextureJobs();
    std::map<std::string, double> metrics() const;
    std::vector<world::Binding> bindings() const;
    std::string log() const;
    std::size_t reloads() const noexcept;

    struct Impl;

private:
    Host();
    std::unique_ptr<Impl> impl_;
};
}
