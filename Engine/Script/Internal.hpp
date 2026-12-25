#pragma once
#include "SourceMap.hpp"
#include <haniya/render/Components.hpp>
#include <haniya/render/Rays.hpp>
#include <haniya/script/Host.hpp>
#include <quickjs.h>
#include <algorithm>
#include <atomic>
#include <deque>
#include <iosfwd>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace haniya::script {

// SoA typed component pool supporting all 9 v2 field kinds.
class TypedPool final : public world::detail::PoolBase {
public:
    explicit TypedPool(ComponentDesc desc);

    const ComponentDesc& desc() const noexcept { return desc_; }
    bool hashable() const noexcept override { return true; }
    void hashSlot(std::uint32_t slot, base::Hasher& h) const override;

    std::optional<std::size_t> rowOf(std::uint32_t slot) const noexcept {
        return contains(slot) ? std::optional<std::size_t>(indexOf(slot)) : std::nullopt;
    }
    void insertRow(EntityHandle handle, const std::vector<FieldValue>& values);
    void insertDefault(EntityHandle handle);
    std::vector<FieldValue> readRow(std::size_t row) const;
    void writeRow(std::size_t row, const std::vector<FieldValue>& values);
    void writeField(std::size_t row, std::size_t field, const FieldValue& value);

    // Column accessors indexed by field ordinal.
    std::vector<float>& f32Col(std::size_t f);
    std::vector<double>& f64Col(std::size_t f);
    std::vector<std::int32_t>& i32Col(std::size_t f);
    std::vector<std::uint8_t>& boolCol(std::size_t f);
    std::vector<std::uint64_t>& entityCol(std::size_t f);
    std::vector<std::string>& strCol(std::size_t f);
    const std::vector<float>& f32Col(std::size_t f) const;
    const std::vector<double>& f64Col(std::size_t f) const;
    const std::vector<std::int32_t>& i32Col(std::size_t f) const;
    const std::vector<std::uint8_t>& boolCol(std::size_t f) const;
    const std::vector<std::uint64_t>& entityCol(std::size_t f) const;
    const std::vector<std::string>& strCol(std::size_t f) const;
    // Another number, never one of another pool either, whenever a text of the column may have changed or moved.
    std::uint64_t textVersion(std::size_t f) const noexcept { return cols_[f].version; }

    void migrateFrom(const TypedPool& old);

private:
    void moveData(std::size_t from, std::size_t to) override;
    void popData() override;

    struct Column {
        FieldKind kind{};
        std::vector<float> f32;
        std::vector<double> f64;
        std::vector<std::int32_t> i32;
        std::vector<std::uint8_t> u8;
        std::vector<std::uint64_t> u64;
        std::vector<std::string> str;
        std::uint64_t version = 0;  // Of str.
    };
    ComponentDesc desc_;
    std::vector<Column> cols_;
};

std::shared_ptr<world::detail::Payload> makeAddTypedPayload(std::uint32_t type, std::vector<FieldValue> values);
std::shared_ptr<world::detail::Payload> makeRemoveTypedPayload(std::uint32_t type);

struct UploadedAsset {
    std::string key;
    std::vector<render::TextureHandle> textures;
    std::vector<render::MaterialHandle> materials;
    std::vector<render::MeshHandle> meshes;
};

struct SystemEntry {
    SystemDesc desc;
    JSValue fn = JS_UNDEFINED;
};
struct DefinedShader {
    ShaderCompileRequest source;
    std::string location;
};

// Usage of one JavaScript heap; see Limits.cpp.
struct ScriptMemory {
    std::size_t limit{}, used{};
    std::size_t refused{};  // Size of the last allocation that did not fit.
    void* leaving{};        // Freed next, but kept: it goes to another heap.
    void* arriving{};       // Taken by the next allocation, which it was made for in another heap.
};

// Running function of defineAsset.
struct Generating {
    std::string key;
    content::Lifetime lifetime{};
    std::uint64_t seed{};
    std::vector<std::string> files{};  // Those it may read.
    bool audited = false;            // The clock and random numbers are errors.
    JSValueConst through = JS_UNDEFINED;  // Called with the function and its argument instead of the function.
    bool places = false;             // The result says where in the source its parts were made.
    bool onDemand = false;
};

// Build.cpp implements it, for builds and for tools that run a game while it is written.
struct Instance;
struct BuildRun {
    enum class Kind { Node, Component, Event, System, Test, Shader };
    virtual ~BuildRun() = default;
    virtual void declared(JSContext* ctx, Kind kind, const std::string& name) = 0;
    virtual JSValue generate(JSContext* ctx, const Generating& generator, JSValueConst fn) = 0;
    virtual void observed(JSContext* ctx, const std::string& what) = 0;
    virtual void loaded() = 0;  // All modules ran.
};

// Is asked before the modules of a running game load. Without an answer they load as they are.
class LoadWatch {
public:
    virtual ~LoadWatch() = default;
    virtual Result<std::unique_ptr<BuildRun>> begin(Instance& inst) = 0;
};

// A component that ctx.get, ctx.has and ctx.set were asked for, so that asking again takes no look-up by name.
struct KnownComponent {
    std::string name;
    std::uint32_t type{};
    bool scripted = false;        // Its pool is a TypedPool.
    std::vector<JSAtom> fields{};  // Of a scripted one.
    std::uint64_t turn{};         // The run of a system `reads` and `writes` are about.
    bool reads = false, writes = false;
};

struct TestEntry {
    TestInfo about;
    JSValue fn = JS_UNDEFINED;
};

struct Instance {
    Host::Impl* host{};
    ScriptMemory memory;  // Outlives rt.
    JSRuntime* rt{};
    JSContext* ctx{};
    std::vector<Source> sources;
    std::map<std::string, std::string> sourceMap;
    SourceMaps maps;  // To TypeScript, for the modules that have one.
    std::string entry;
    std::string currentModule;
    std::size_t compiled{};  // Functions that have machine code.

    // Loader cycle detection.
    std::optional<Error> loaderError;

    // Interrupt budget.
    std::uint32_t interruptChecks{};
    bool interruptHit{};

    // Declarations collected during module evaluation.
    bool registering{true};
    std::vector<ComponentDesc> components;
    std::map<std::string, std::size_t> componentByName;
    std::vector<ComponentDesc> events;
    std::vector<SystemEntry> systems;
    std::vector<DefinedShader> shaders;
    std::vector<TestEntry> tests;
    JSValue testDriver = JS_UNDEFINED;
    std::vector<std::string> packages;      // What definePackage named.
    JSValue packageAsker = JS_UNDEFINED;    // Lib/Package.js
    bool testing = false;  // What runs belongs to a test and not to the game.
    struct TaskEntry { std::string module; JSValue run = JS_UNDEFINED; };
    std::map<std::string, TaskEntry> tasks;  // What defineTask registers, by name.
    std::vector<JSValue> moving;             // Buffers named by transfer() that the next pack takes.
    std::set<std::uint64_t> madeSounds;      // ctx.createSound and createSoundStream; released with the modules.
    std::map<std::uint64_t, bool> openLinks; // Of ctx.net; true for links and hosts, false for WebSockets. Closed with the modules.
    const std::atomic<bool>* stop{};         // Of the background task that runs here.
    // What all steps share: the methods of ctx, and ctx.input until the next setInput.
    JSValue contextMethods = JS_UNDEFINED, inputObject = JS_UNDEFINED;
    std::vector<std::pair<JSAtom, JSValue>> libraryMethods;  // Those of ctx that Lib/ defines.
    JSValue arrived = JS_UNDEFINED;  // Lib/Outside.js
    std::vector<content::Node> contentNodes;
    std::unordered_map<std::string, std::size_t> contentKeys;  // Index into contentNodes.
    std::size_t packedNodes{};  // The first of contentNodes: made by the build of a released project.
    std::unique_ptr<content::Graph> contentGraph;
    const Generating* generating{};
    std::array<std::uint64_t, 3> generatorCalls{};  // Functions run, by lifetime.
    JSValue restoreClocks = JS_UNDEFINED;
    BuildRun* build{};
    bool clockInGenerator = false;  // Of load or dynamic content, which may differ from run to run.
    std::map<std::string, std::string> recipes, sharedContent;  // Of the scene being made: by node, and names by recipe.
    bool sharedOnDemand = false;                // Whether that is loaded with the scene.
    // Generators of content that is made while the game runs, by asset. The node in contentNodes has no operator until then.
    struct Waiting { Generating about; std::string module; JSValue fn = JS_UNDEFINED, options = JS_UNDEFINED; };
    std::map<std::string, Waiting> waiting;
    bool defers = false;                        // Whether they wait at all.
    std::map<std::string, std::string> copies;  // Assets that are another node under a name of their own, by that name.
    std::set<std::string> asked;                // Assets with onDemand that ctx.assets.load was called for.
    std::string copiedFrom;  // The node that the one being added gives another name.
    std::map<std::string, UploadedAsset> uploadedAssets;

    std::unordered_map<JSAtom, KnownComponent> known;  // By name.
    std::unordered_map<const char*, JSAtom> literals;  // Names written in the engine's code, by address.
    JSAtom literal(const char* name);

    // Runtime state during a single system step.
    world::StepContext* stepCtx{};
    std::uint64_t turn{};  // Counts enter.
    world::Phase activePhase{world::Phase::PreGame};
    std::string activeSystem;
    std::string activeModule;
    std::size_t stepCommandBytes{};
    // Entities spawned in the step of spawnTick, by packed id; until its commit commands name them by token.
    std::unordered_map<std::uint64_t, world::Pending> spawned;
    std::uint64_t spawnTick{};
    std::map<std::string, double> metrics;
    std::string log;

    ~Instance();
    void enter(world::StepContext& step, world::Phase phase, const std::string& system, const std::string& module);
    void resetInterrupt() noexcept { interruptChecks = 0; interruptHit = false; }
    void appendLog(std::string_view line, std::size_t cap, std::string_view level = "log");
};

// See Scenes.hpp.
struct OpenScene {
    enum class State { Loading, Ready, Open, Failed };
    std::uint64_t id{};
    std::string name{};
    State state = State::Loading;
    bool closing = false;
    Host::SceneWork work{};                 // For whoever places it.
    std::set<std::uint64_t> waits{};        // Requests for the content it still needs,
    std::size_t parts{};                    // and how many there were with those that are there.
    std::vector<std::uint64_t> replaces{};
    bool replacesAll = false;
    std::string error{};
    EntityHandle root{};
};

class Tasks;
class Demand;
struct Host::Impl {
    Impl();
    ~Impl();
    Simulation* simulation{};
    std::uint64_t sessionSeed{};
    Budget budget;
    Services services;
    content::Registry registry;
    std::map<std::string, const content::Packed*, std::less<>> packedByKey;  // Those of services.packed.
    InputState input;
    std::unique_ptr<Instance> active;
    std::map<std::string, std::uint32_t> componentTypes;  // component name -> World type index
    std::set<std::string> ownEvents;                       // Those only the modules define.
    std::optional<render::Resources::Transaction> stepTx;
    std::vector<world::Binding> assetBindings;
    std::size_t reloads{};
    Host::ContentWork work;
    std::uint64_t nextSound{1};  // Survives reloads, so old handles never name a new sound.
    std::uint64_t nextRequest{1};  // Likewise, for Services::file and the like.
    std::unique_ptr<Tasks> tasks;  // Of the active modules, from the first one that runs.
    std::unique_ptr<Demand> demand;  // Likewise. After `tasks`, which it uses to the end.
    std::map<std::string, std::uint64_t> fonts;  // Those the text library has, which keeps them when assets are unloaded.
    std::vector<std::string> leaving;  // Assets that ctx.assets.unload was called for in this step.
    std::vector<OpenScene> scenes;             // In the order they were asked for.
    std::vector<std::uint64_t> scenesTouched;  // In this step, which may still fail.
    std::size_t contentTurn{};
    bool observerInstalled{};
    // What the renderer was last told to use; keeps released resources alive while it does.
    std::optional<AtmosphereDesc> atmosphere;
    RenderPipelineDesc pipeline;                                           // All parts together.
    std::vector<std::pair<std::string, RenderPipelineDesc>> pipelineParts;  // By who set them, the game itself without a name, in the order they came.
    render::RayScene rays;  // For ctx.raycast; told of every write to transforms and instances.
    std::vector<TextureJob> stepTextureJobs, textureJobs;  // Of the running step, and of committed ones.
    std::shared_ptr<bool> alive = std::make_shared<bool>(true);

    render::Resources::Transaction* ensureStepTx();
    void finishStepTx(bool committed);
    void sweepResources();
};

// Handles.cpp + shared JS value helpers
bool jsReadNumber(JSContext* ctx, JSValueConst v, double& out);
bool jsReadFloatArray(JSContext* ctx, JSValueConst v, float* dst, std::size_t count);
bool jsReadNumbers(JSContext* ctx, JSValueConst v, std::vector<double>& out);  // Array or TypedArray, all finite.
bool jsReadByteView(JSContext* ctx, JSValueConst v, std::vector<std::uint8_t>& out);
JSValue jsNewFloats(JSContext* ctx, std::span<const float> values);  // An Array.
JSValue jsNewTypedArray(JSContext* ctx, JSTypedArrayEnum type, const void* data, std::size_t bytes);
std::string jsReadString(JSContext* ctx, JSValueConst v);
std::string jsReadStringProp(JSContext* ctx, JSValueConst obj, const char* key);
std::string jsCompName(JSContext* ctx, JSValueConst v);
// The name of a property, written in the engine's code: looked up once.
struct JsName {
    const char* text;
    template<std::size_t N> consteval JsName(const char (&name)[N]) : text(name) {}
};
JSValue jsGetProp(JSContext* ctx, JSValueConst obj, JsName name);
Status jsOptFloat(JSContext* ctx, JSValueConst obj, JsName key, float& dst, std::string_view path);
Status jsOptInt32(JSContext* ctx, JSValueConst obj, JsName key, std::int32_t& dst, std::string_view path);
Status jsOptUint32(JSContext* ctx, JSValueConst obj, JsName key, std::uint32_t& dst, std::string_view path);
Status jsOptSize(JSContext* ctx, JSValueConst obj, JsName key, std::size_t& dst, std::string_view path);
Status jsOptBool(JSContext* ctx, JSValueConst obj, JsName key, bool& dst, std::string_view path);
template<class T> Status jsOptional(JSContext* ctx, JSValueConst obj, JsName key, std::optional<T>& dst, std::string_view path,
                                    Status (*read)(JSContext*, JSValueConst, JsName, T&, std::string_view)) {
    JSValue v = jsGetProp(ctx, obj, key);
    const bool present = !JS_IsUndefined(v);
    JS_FreeValue(ctx, v);
    if (!present) return {};
    return read(ctx, obj, key, dst.emplace(), path);
}
Status jsOptString(JSContext* ctx, JSValueConst obj, JsName key, std::string& dst, std::string_view path,
                   bool* present = nullptr);
Status jsOptFloatArray(JSContext* ctx, JSValueConst obj, JsName key, float* dst, std::size_t count, std::string_view path);
JSValue packEntity(JSContext* ctx, EntityHandle h);
Result<EntityHandle> unpackEntity(JSContext* ctx, JSValueConst val, std::uint64_t worldId, std::string_view path);
// An entity commands can name: alive, or spawned earlier in this step.
Result<world::Target> unpackTarget(JSContext* ctx, JSValueConst val, Instance& inst, std::string_view path);
// An entity that exists already, for everything that looks at it.
Result<EntityHandle> unpackLive(JSContext* ctx, JSValueConst val, Instance& inst, std::string_view path);
Result<std::uint64_t> unpackSeed64(JSContext* ctx, JSValueConst val, std::string_view path);
template<class Tag>
JSValue packHandle(JSContext* ctx, render::Handle<Tag> h) {
    const std::uint64_t packed = h ? ((std::uint64_t(h.generation) << 32) | h.slot) : 0ull;
    return JS_NewBigUint64(ctx, packed);
}
template<class Tag>
Result<render::Handle<Tag>> unpackHandle(JSContext* ctx, JSValueConst val, std::string_view path) {
    auto u = unpackSeed64(ctx, val, path);
    if (auto* err = std::get_if<Error>(&u)) return *err;
    const std::uint64_t v = std::get<std::uint64_t>(u);
    if (v == 0) return render::Handle<Tag>{};
    const auto gen = static_cast<std::uint32_t>(v >> 32);
    const auto slot = static_cast<std::uint32_t>(v & 0xFFFFFFFFu);
    if (gen == 0) return Error{ErrorCode::StaleHandle, std::string(path), "invalid resource handle (generation 0)"};
    return render::Handle<Tag>{slot, gen};
}

// Chance.cpp
// Math.random starts from the seed of the session, so that the same seed gives the same game.
void seedChance(Instance& inst, std::string_view what, std::uint64_t which = 0);
// While a test looks at the game: its random numbers and its clock are none of the game's.
class OutsideGame {
public:
    explicit OutsideGame(Instance& inst);
    ~OutsideGame();
    OutsideGame(const OutsideGame&) = delete;
    OutsideGame& operator=(const OutsideGame&) = delete;

private:
    Instance& inst_;
    std::uint64_t chance_;
};

// Runtime.cpp
// Gives what JS_Eval compiled its machine code from Services::compiled.
void attachCompiled(Instance& inst, JSValueConst made, const std::string& name);
Status initRuntime(Instance& inst, const Budget& budget);
Status evalModule(Instance& inst, const std::string& path);
// Everything before the first module runs. Host.cpp
Result<std::unique_ptr<Instance>> prepareInstance(Host::Impl& impl, std::vector<Source> sources, std::string entry);
Error formatException(JSContext* ctx, Instance& inst, std::string_view fallbackPath);
std::string callerChain(JSContext* ctx);     // In the TypeScript: "src/a.ts:3:1 < src/a.ts:9:5", from the inside out, up to the engine.
std::string callerLocation(JSContext* ctx);  // In the JavaScript, which is what worlds and replays store.
std::string callerSource(JSContext* ctx);    // In the TypeScript where a source map is known.
std::string outerLocation(JSContext* ctx);   // The last of the project's frames: the top of a module while modules load.
JSValue throwError(JSContext* ctx, const Error& err);

// Limits.cpp
Status createRuntime(Instance& inst, const Budget& budget);
Status moveToThisThread(Instance& inst, const Budget& budget);
std::size_t stackHere(std::size_t wanted);  // As much of it as this thread has.
std::string memoryMessage(const Instance& inst);
std::string executionMessage(const Instance& inst);
std::string stackMessage(const Instance& inst);
bool chargeCommand(JSContext* ctx, Instance& inst, std::size_t extra = 0);

// Content.cpp
void knowPacked(Instance& inst, std::span<const content::Packed> packed);  // Before modules load.
void registerContentExports(JSContext* ctx, JSModuleDef* mod, Instance& inst);
void attachContentModule(JSContext* ctx, JSModuleDef* mod, Instance& inst);
// `previous` is the instance being replaced; what it made is reused.
Status evaluateAndUploadContent(Instance& inst, render::Resources::Transaction* tx, const Instance* previous);
// Indices in contentNodes of what `roots` are made of and of themselves, needs first.
std::vector<std::size_t> madeOf(const Instance& inst, const std::vector<std::string>& roots);
std::vector<std::string> startRoots(const Instance& inst);  // Loaded with the game.
void settleOnDemand(Instance& inst);  // Files that only content on demand uses come with it. Once all modules have run.
Status runWaiting(Instance& inst, const std::vector<std::string>& roots);
Error noAsset(const Instance& inst, const std::string& key);  // Why there is none now.
Status notWaiting(const Instance& inst, const std::string& key);  // The error for an asset with onDemand that is not loaded.
content::ByteLimit contentLimit(const Instance& inst);

// A product as resources take it, which any thread can prepare.
struct ReadyAsset {
    std::vector<render::CheckedMesh> meshes;
    std::vector<render::CheckedTexture> textures;
};
Result<ReadyAsset> readyAsset(const content::Product& product);
// Materials come after the images they name. `replaced` as above.
Status uploadAsset(Instance& inst, render::Resources::Transaction& tx, const std::string& key, const content::Product& product, ReadyAsset ready, const Instance* replaced);
Result<std::optional<content::Lifetime>> parseLifetimeOpt(JSContext* ctx, JSValueConst obj);
std::string assetKeyOf(JSContext* ctx, JSValueConst v);  // Of a key or a content node; empty for anything else.
JSValue operatorFunction(JSContext* ctx, std::string_view name);
JSValue declareNode(JSContext* ctx, Instance& inst, content::Node node);  // Without a name of its own.
const content::Node* findNodeByKey(const Instance& inst, const std::string& key);
Error keyTaken(const Instance& inst, const std::string& key);
JSValue makeNodeRef(JSContext* ctx, const std::string& key, const std::string& op);
// defineAsset(key, node or function, options); `through` and `places` as in Generating.
JSValue defineAsset(JSContext* ctx, int argc, JSValueConst* argv, JSValueConst through, bool places);
void attachContentNatives(JSContext* ctx, JSValue native);

// SceneApi.cpp
void attachSceneNatives(JSContext* ctx, JSValue native);
void attachBakeNatives(JSContext* ctx, JSValue native);
Status findBakedShaders(Instance& inst);  // Gives the images that shaders draw their code, once all modules have run.
void emitBakeDts(std::ostream& out);
// A row of a component with the values a scene or a model gives it; `member` finds other objects of the same one.
Result<std::vector<FieldValue>> componentRow(const ComponentDesc&, const content::SceneComponent&, const std::function<std::optional<EntityHandle>(const std::string&)>& member);
Status eachElement(JSContext* ctx, JSValueConst list, const std::function<Status(std::uint32_t, JSValueConst)>& fn);
void emitSceneDts(std::ostream& out);
// Hands fonts and sounds to the host. Fonts can fail; what publishSounds does cannot.
Result<std::function<void()>> prepareFont(Host::Impl& host, const std::string& key, const content::FontAsset& font, std::uint64_t fingerprint);
Result<std::vector<std::function<void()>>> prepareFonts(const Instance& inst, const Instance* previous);
void publishSounds(const Instance& inst, const Instance* previous);
// Warns of what the importers left out, for all products or those that `previous` does not have.
void tellLosses(const Instance& inst, const content::Product& product);
void tellLosses(const Instance& inst, const Instance* previous);
void releaseUnusedAssets(render::Resources& res, const std::map<std::string, UploadedAsset>& oldAssets,
                         const std::map<std::string, UploadedAsset>& newAssets);

// Generators.cpp
Result<Generating> readGenerator(JSContext* ctx, const std::string& key, JSValueConst options);  // From the options of defineAsset.
JSValue runGenerator(JSContext* ctx, Instance& inst, const Generating& generator, JSValueConst fn);
Status watchClocks(Instance& inst);     // While modules load.
void releaseClocks(Instance& inst);

// ModelApi.cpp
void attachModelMethods(JSContext* ctx, JSValue obj);
JSValue jsSpawnModel(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv);  // SpawnApi.cpp

// Outside.cpp
void attachOutsideNatives(JSContext* ctx, JSValue native);
void emitOutsideDts(std::ostream& out);

// Runtime.cpp
void attachConsoleNatives(JSContext* ctx, JSValue native);
// NetApi.cpp
void attachNetNatives(JSContext* ctx, JSValue native);
void emitNetDts(std::ostream& out);
// SoundApi.cpp
void attachSoundNatives(JSContext* ctx, JSValue native);
// Tasks.cpp
void attachTaskNatives(JSContext* ctx, JSValue native);
// AssetsApi.cpp
void attachAssetNatives(JSContext* ctx, JSValue native);
void emitAssetLoadingDts(std::ostream& out);
// ScenesApi.cpp
void attachScenesNatives(JSContext* ctx, JSValue native);
void emitScenesDts(std::ostream& out);

// StateApi.cpp
void attachStateNatives(JSContext* ctx, JSValue native);
void emitStateDts(std::ostream& out);

// OperatorParams.cpp
Status readOperatorParams(JSContext* ctx, JSValueConst obj, const std::string& op, const content::Operator& desc, content::Node& node);

// Limits.cpp: memory of an ArrayBuffer on its way between two heaps, on whatever threads they are.
class Block {
public:
    Block() = default;
    Block(Block&& other) noexcept : raw_(std::exchange(other.raw_, nullptr)), small_(std::move(other.small_)), data_(std::exchange(other.data_, nullptr)), size_(std::exchange(other.size_, 0)) {}
    Block& operator=(Block&&) = delete;
    ~Block();
    // Takes the memory out of the buffer, which is empty from then on.
    static Block take(JSContext* ctx, JSValueConst buffer);
    JSValue adopt(JSContext* ctx) &&;  // A new ArrayBuffer.
    std::span<const std::uint8_t> bytes() const { return {data_, size_}; }

private:
    void* raw_{};  // Of the allocator; otherwise the bytes are in small_.
    std::vector<std::uint8_t> small_;
    const std::uint8_t* data_{};
    std::size_t size_{};
};

// Parcel.cpp: plain values on their way between two heaps. Buffers named by transfer() move, others are copied by the sender.
struct Parcel {
    std::vector<std::uint8_t> shape;
    std::vector<Block> blocks;
    std::string digest() const;
};
Result<Parcel> pack(JSContext* ctx, JSValueConst value, std::string_view what);
JSValue unpack(JSContext* ctx, Parcel parcel);

// Library.cpp, CanvasApi.cpp, GeometryApi.cpp & LibraryDts.cpp: the part of @haniya/engine written in JavaScript
void registerLibraryExports(JSContext* ctx, JSModuleDef* mod);
int attachLibrary(JSContext* ctx, JSModuleDef* mod, Instance& inst);
void attachCanvasNatives(JSContext* ctx, JSValue native);
void attachGeometryNatives(JSContext* ctx, JSValue native, Instance& inst);
void emitLibraryDts(std::ostream& out);
void emitGeometryDts(std::ostream& out, const content::Registry& registry);
std::string tsPropName(std::string_view name);  // Quoted when it is no identifier.
void emitAssetDts(std::ostream& out);
void emitGpuDts(std::ostream& out, const std::vector<ShaderCompileRequest>& operators);
std::string operatorParamsDts(const content::Operator& op);

// Register.cpp & CoreComponents.cpp & Commands.cpp & HostCalls.cpp
void registerCoreExports(JSContext* ctx, JSModuleDef* mod);
JSValue makeCompRef(JSContext* ctx, const std::string& name);  // What defineComponent and defineEvent return.
// The schema of a component or event: field builders by name, sorted.
Result<std::vector<FieldDesc>> parseFields(JSContext* ctx, Instance& inst, const std::string& owner, JSValueConst schema);
void attachCoreModule(JSContext* ctx, JSModuleDef* mod, Instance& inst);
Result<world::Transform> parseTransformJs(JSContext* ctx, JSValueConst v, const world::Transform& base = {});
Status patchMeshInstance(JSContext* ctx, render::MeshInstance& mi, JSValueConst data, bool requireMesh);
Status patchLight(JSContext* ctx, render::Light& light, JSValueConst data);
Status patchProjection(JSContext* ctx, JSValueConst lens, std::optional<std::array<float, 16>>& to, const std::string& path);
Status patchLens(JSContext* ctx, render::Lens& lens, JSValueConst data);
Status patchCanvas(JSContext* ctx, render::Canvas& c, JSValueConst data);
std::optional<Status> tryAddCoreComponent(JSContext* ctx, Instance& inst, world::Commands& cmds, world::Target tgt,
                                          std::string_view name, JSValueConst data);
std::optional<Status> trySetCoreComponent(JSContext* ctx, Instance& inst, EntityHandle handle,
                                          std::string_view name, JSValueConst data);
bool tryRemoveCoreComponent(world::Commands& cmds, world::Target tgt, std::string_view name);
// A string, or an array of strings and spans, with the style of `style` unless that is undefined.
Status parseText(JSContext* ctx, JSValueConst text, JSValueConst style, TextContent& out, std::string_view prefix);
// Records where the entity comes from. Its id is final: it names the entity in later steps too.
struct Spawned {
    world::Pending token;
    EntityHandle id;
};
Spawned spawnEntity(Instance& inst, std::string member, std::string location);
void attachHostCalls(JSContext* ctx, JSValue obj);
void attachInput(JSContext* ctx, JSValue obj);
JSValue makeInput(JSContext* ctx, const InputState& input);
void attachDevelopment(JSContext* ctx, JSValue obj, Instance& inst);
// GpuApi.cpp
void attachGpuNatives(JSContext* ctx, JSValue native);
void emitGpuReadDts(std::ostream& out);
// RayApi.cpp
void attachRays(JSContext* ctx, JSValue obj);
void emitRayDts(std::ostream& out);
void attachTestNatives(JSContext* ctx, JSValue native, Instance& inst);
void attachPackageNatives(JSContext* ctx, JSValue native);  // PackageApi.cpp
void emitPackageDts(std::ostream& out);
void emitDebugDts(std::ostream& out);
void emitTestingDts(std::ostream& out);
void attachActions(JSContext* ctx, JSValue obj);
void registerInputExports(JSContext* ctx, JSModuleDef* mod);
void attachInputModule(JSContext* ctx, JSModuleDef* mod);
void emitInputDts(std::ostream& out, const std::vector<std::string>& actions);
void attachSound(JSContext* ctx, JSValue obj);
void attachComponentAccess(JSContext* ctx, JSValue obj);
JSValue fieldsToJs(JSContext* ctx, const std::vector<FieldDesc>& fields, const std::vector<FieldValue>& values);
// Overwrites the values of the fields that obj has; `what` names the owner in errors, as in "component has no such field".
Status parseFieldValues(JSContext* ctx, JSValueConst obj, const std::vector<FieldDesc>& fields, std::vector<FieldValue>& values,
                        std::uint64_t worldId, const std::string& name, std::string_view what);
void registerEventExports(JSContext* ctx, JSModuleDef* mod);
void attachEventModule(JSContext* ctx, JSModuleDef* mod);
void attachEvents(JSContext* ctx, JSValue obj);
void emitEventsDts(std::ostream& out);
void attachRenderSettings(JSContext* ctx, JSValue obj);
void attachReleaseMethods(JSContext* ctx, JSValue obj);
JSValue buildStepContext(JSContext* ctx, Instance& inst);
Result<FieldValue> jsToFieldValue(JSContext* ctx, JSValueConst val, FieldKind kind, std::uint64_t worldId, std::string_view path);

// Query.cpp & QueryCommit.cpp
struct StagedField {
    FieldKind kind{};
    std::string name;
    std::vector<float> f32, origF32;
    std::vector<double> f64, origF64;
    std::vector<std::int32_t> i32, origI32;
    std::vector<std::uint8_t> u8, origU8;
    std::vector<std::uint64_t> u64, origU64;
    std::vector<std::string> str, origStr;
    JSValue jsArray = JS_UNDEFINED;
    bool unsignedInts{};  // i32 storage seen as Uint32Array.
};
void resizeField(StagedField& f, std::size_t rows);
bool fieldChanged(const StagedField& f, std::size_t row);
// QueryCommit.cpp: copies the values of a row that were changed since keepOriginals.
void overlayRow(StagedField& to, std::size_t toRow, const StagedField& from, std::size_t row);

// CoreColumns.cpp: built-in render components as columns and plain objects.
class CoreColumns {
public:
    virtual ~CoreColumns() = default;
    virtual void load(const world::World& world, const std::vector<EntityHandle>& entities, std::vector<StagedField>& fields) = 0;
    virtual Status prepare(const Instance& inst, const world::World& world, const std::vector<EntityHandle>& entities,
                           const std::vector<StagedField>& fields) = 0;
    virtual Status commit(world::StepContext& step) = 0;
};
std::unique_ptr<CoreColumns> makeCoreColumns(std::string_view component);
std::optional<JSValue> coreSnapshot(JSContext* ctx, const world::World& world, EntityHandle h, std::string_view name);
// Handles that differ from old must name resources that exist and were not released.
Status checkInstanceHandles(const Instance& inst, const render::MeshInstance& next, const render::MeshInstance* old);

struct StagedTransform {
    std::vector<float> pos, origPos;
    std::vector<float> rot, origRot;
    std::vector<float> scl, origScl;
};

struct StagedComponent {
    std::string name;
    std::uint32_t type{};
    bool writable{};
    bool isTransform{};
    TypedPool* pool{};
    std::unique_ptr<CoreColumns> core;
    std::vector<StagedField> fields;
    StagedTransform transform;
};

Status stageQuery(world::StepContext& step, const std::vector<std::string>& names, std::vector<EntityHandle>& entities,
                  std::vector<StagedComponent>& staged);
void keepOriginals(StagedComponent& component);  // For finding what was changed afterwards.
JSValue jsQuery(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
Status validateAndCommitQuery(JSContext* ctx, Instance& inst, world::StepContext& step, const std::vector<EntityHandle>& entities,
                              std::vector<StagedComponent>& staged);

// Resources.cpp, ResourceMeshes.cpp, ResourceBuffers.cpp, MaterialParse.cpp, ShaderParse.cpp, PipelineParse.cpp & ExtBindings.cpp
render::Resources::Transaction* requireResourceTx(JSContext* ctx, Instance* inst, std::string_view op);
// "wrap": one mode, or [horizontal, vertical]. Leaves both as they are when absent.
Status jsOptWrap(JSContext* ctx, JSValueConst obj, std::optional<render::Wrap>& wrap, std::optional<render::Wrap>& wrapV,
                 const std::string& path);
bool parseTopology(std::string_view s, render::Topology& out) noexcept;
Status parseStringArray(JSContext* ctx, JSValueConst obj, const char* key, std::vector<std::string>& out,
                        std::string_view path);
Status parseTextureDesc(JSContext* ctx, JSValueConst obj, render::TextureData& tex, std::string& name);
Status forEachJsOwnProp(JSContext* ctx, JSValueConst obj, std::string_view path,
                        const std::function<Status(const std::string&, JSValueConst)>& fn);
Result<render::UniformValue> parseUniformInput(JSContext* ctx, JSValueConst v, std::string_view path);
Status parseMesh(JSContext* ctx, JSValueConst obj, render::MeshData& mesh);
JSValue meshObject(JSContext* ctx, const render::MeshData& mesh);
bool jsReadFloats(JSContext* ctx, JSValueConst v, std::vector<float>& out);  // From a Float32Array or numbers.
// RigParams.cpp: skins and shapes of meshes, and what gen.mesh and gen.rig say about them. The last one leaves other parameters alone.
Status parseBends(JSContext* ctx, JSValueConst obj, render::MeshData& mesh);
void putBends(JSContext* ctx, JSValue out, const render::MeshData& mesh);
std::optional<Status> readRigParams(JSContext* ctx, JSValueConst obj, const std::string& key, const std::string& op, const content::Operator& desc, content::Node& node);
JSValue modelNodes(JSContext* ctx, const content::ModelAsset& model);
JSValue modelBounds(JSContext* ctx, const content::ModelAsset& model);
void modelRig(JSContext* ctx, const content::ModelAsset& model, JSValue out);  // Its joints, morphs and clips.
JSValue modelGeometry(JSContext* ctx, const content::ModelAsset& model);
JSValue jsReadMesh(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv);
JSValue jsReadData(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv, int text);
JSValue jsCreateMesh(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv);
JSValue jsUpdateMesh(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv);
JSValue jsCreateBuffer(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv);
JSValue jsUpdateBuffer(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv);
JSValue jsReplaceTexture(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv);
JSValue jsUpdateTexture(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv);
// "blend" is a name or { color, alpha }. DrawStateParse.cpp
// Whether an extension of the project records it; the error names those there are.
Status knownNative(const Instance& instance, const std::string& name, const std::string& path);
Status parseBlend(JSContext* ctx, JSValueConst obj, std::optional<render::BlendMode>& mode, std::optional<render::BlendState>& state, const std::string& path);
Status parseChannels(JSContext* ctx, JSValueConst obj, std::uint8_t& to, const std::string& path);
Status parsePixelState(JSContext* ctx, JSValueConst obj, std::optional<render::BlendMode>& mode, render::PixelState& state, const std::string& path);
Status parseMaterialDesc(JSContext* ctx, JSValueConst obj, render::MaterialData& mat, std::string* name);
JSValue jsCreateMaterial(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv);
JSValue jsSetUniforms(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv);
JSValue jsReplaceMaterial(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv);
JSValue jsCompileShader(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv);
void registerShaderExports(JSContext* ctx, JSModuleDef* mod);
void attachShaderModule(JSContext* ctx, JSModuleDef* mod);
Status compileShaders(const Services& services, const Instance& inst, const Instance* before);  // What defineShader names and `before` had not.
JSValue jsSetAtmosphere(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv);
Status parseUniforms(JSContext* ctx, JSValueConst v, std::map<std::string, render::UniformValue>& out, const std::string& path);
Status parsePassBindings(JSContext* ctx, JSValueConst v, render::ShaderInputs& p, const std::string& path);
JSValue jsRenderTexture(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv);
JSValue jsSetRenderPipeline(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv);
void attachResourceMethods(JSContext* ctx, JSValue obj, Instance& inst);
void registerExtExports(JSContext* ctx, JSModuleDef* mod);
void attachExtModule(JSContext* ctx, JSModuleDef* mod, Instance& inst);

// Schema.cpp, ContextDts.cpp & PipelineDts.cpp
void emitComponentDts(std::ostream& out);
void emitContextDts(std::ostream& out);
void emitStepContextDts(std::ostream& out);
void emitPipelineDts(std::ostream& out);
void emitRenderSettingsDts(std::ostream& out);
std::string buildBuiltinDts(const content::Registry& registry);
std::string buildDtsFor(const content::Registry& registry, const Services& services);
std::string buildHostDts(const Host::Impl& impl);
std::string buildDescribeJson(const Host::Impl& impl, const Host::Compiled& compiled);

}  // namespace haniya::script
