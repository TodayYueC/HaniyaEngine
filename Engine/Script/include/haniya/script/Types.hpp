#pragma once
// v2 TypeScript host public value types. Zero JS runtime, JSON, SDL, or Vulkan types appear here.
#include <haniya/content/Graph.hpp>
#include <haniya/render/Resources.hpp>
#include <haniya/script/Input.hpp>
#include <haniya/script/Outside.hpp>
#include <haniya/script/PipelineTypes.hpp>
#include <haniya/world/Replay.hpp>
#include <haniya/world/Simulation.hpp>
#include <array>
#include <atomic>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace haniya::script {
using world::EntityHandle;
using world::Error;
using world::ErrorCode;
using world::Simulation;
using world::Status;
template<class T> using Result = world::Result<T>;

enum class FieldKind : std::uint8_t {
    F32, F64, I32, Bool, Vec2, Vec3, Vec4, Entity, String
};

constexpr std::string_view kindName(FieldKind kind) noexcept {
    switch (kind) {
    case FieldKind::F32: return "f32";
    case FieldKind::F64: return "f64";
    case FieldKind::I32: return "i32";
    case FieldKind::Bool: return "bool";
    case FieldKind::Vec2: return "vec2";
    case FieldKind::Vec3: return "vec3";
    case FieldKind::Vec4: return "vec4";
    case FieldKind::Entity: return "entity";
    case FieldKind::String: return "string";
    }
    return "unknown";
}

constexpr std::size_t kindComponents(FieldKind kind) noexcept {
    switch (kind) {
    case FieldKind::Vec2: return 2;
    case FieldKind::Vec3: return 3;
    case FieldKind::Vec4: return 4;
    default: return 1;
    }
}

using FieldValue = std::variant<
    float, double, std::int32_t, bool,
    std::array<float, 2>, std::array<float, 3>, std::array<float, 4>,
    std::uint64_t, std::string>;

struct FieldDesc {
    std::string name;
    FieldKind kind = FieldKind::F32;
    FieldValue fallback{0.0f};
    bool operator==(const FieldDesc&) const = default;
};

struct ComponentDesc {
    std::string name;
    std::string module;
    std::vector<FieldDesc> fields;
    bool operator==(const ComponentDesc&) const = default;
};

struct SystemDesc {
    std::string name;
    std::string module;
    std::string location;  // Of the defineSystem call, "file:line:column".
    world::Phase phase = world::Phase::PreGame;
    std::vector<std::string> reads, writes, after, before;
};

struct Source {
    std::string path;  // Clean POSIX relative path, e.g. "main.js" or "sub/helper.js".
    std::string text;
    std::string map{};  // Its source map, if there is one; errors then name the TypeScript.
};

// Runaway guards, all adjustable under "limits" in project.haniya.
struct Budget {
    static constexpr std::uint64_t checksPerMegaOp = 100;  // One check per 10,000 loop iterations or calls.

    std::size_t memory = std::size_t(2) << 30;  // limits.scriptMemoryMiB
    std::size_t maxStack = 32 << 20;           // limits.scriptStackKiB
    std::size_t threadStack() const noexcept { return maxStack + (1u << 20); }  // What a thread needs to run scripts.
    std::uint32_t loadInterrupts = 2'000'000;   // limits.scriptLoadMegaOps: evaluating all modules.
    std::uint32_t interrupts = 200'000;         // limits.scriptStepMegaOps: one system run.
    std::size_t log = 1u << 20;                 // Captured console bytes.
    std::uint32_t taskThreads = 0;              // limits.taskThreads: background tasks at the same time. 0 leaves one core to the game.
};

struct TextStyle {
    float size = 16.0f;
    std::uint8_t align = 0;     // 0 Left, 1 Center, 2 Right, 3 Start, 4 End
    std::uint8_t baseline = 0;  // 0 Alphabetic, 1 Top, 2 Middle, 3 Bottom
    float lineHeight = 1.25f;
    float maxWidth = 0.0f;
    std::string font;  // Name in the project's fonts; empty means "default".
    std::uint8_t direction = 0; // 0 Auto, 1 LeftToRight, 2 RightToLeft
    bool breakWords = false;
    std::string language;
};

// A part of a text with a look of its own; sizes are in the unit of TextStyle::size.
struct TextSpan {
    std::string text;
    std::string font;                 // Empty for that of the style.
    std::optional<float> size;
    float rise = 0, spacing = 0;
    std::optional<std::array<float, 4>> color;
    std::string features;
    struct Edge { float width = 0; std::array<float, 4> color{0, 0, 0, 1}; };
    struct Shadow { float x = 0, y = 0, blur = 0; std::array<float, 4> color{0, 0, 0, 1}; };
    std::optional<Edge> outline;
    std::optional<Shadow> shadow;
    std::optional<std::array<float, 3>> object;  // Width, height and depth of what is there instead of text.
};
struct TextContent {
    TextStyle style;
    std::vector<TextSpan> spans;
    float pixels = 0;                 // Of pictures in one unit of size, for textOutline.
};

struct TextMetrics {
    float width{}, height{};
    float left{}, right{}, bottom{}, top{};
    std::uint32_t lines{};
    std::size_t missing{};
};

// Text as curves for drawing into textures. Commands are 0 move x y, 1 line x y, 2 quadratic
// (4 numbers), 3 cubic (6 numbers) and 4 close, with y up and the first baseline at 0.
struct TextOutline {
    struct Part { std::uint32_t span; std::vector<double> commands; };
    struct Picture { std::array<float, 4> box; std::uint32_t width, height, span; std::vector<std::uint8_t> pixels; };  // Straight sRGB, from the top.
    std::vector<Part> parts;
    std::vector<Picture> pictures;
    TextMetrics metrics;
};
struct TextLayout {
    struct Line { std::uint32_t from, to; float left, right, baseline, top, bottom; bool backwards; };
    struct Letter { std::uint32_t at, line; float left, right; bool backwards; };
    struct Object { std::uint32_t span; float left, bottom, right, top; };
    std::vector<Line> lines;
    std::vector<Letter> letters;
    std::vector<Object> objects;
    TextMetrics metrics;
};

struct LabelDesc {
    TextContent content;
    render::Color color{};
    std::uint32_t layers = 1;
    bool pickable = true;
};

// Seconds for every time; the runtime hands these to the audio system.
struct SoundPlay {
    std::uint64_t id{};
    std::string cue, bus;
    float gain = 1, pan = 0, rate = 1, fadeIn = 0, startAt = 0;
    std::int32_t priority = 0;
    bool loop = false;
};
struct SoundControl {
    enum class Kind : std::uint8_t { Stop, Pause, Resume, Set, Bus };
    Kind kind = Kind::Stop;
    std::uint64_t id{};
    std::string bus;
    std::optional<float> gain, pan, rate;
    std::optional<bool> loop, paused;
    float fade = 0;
};

enum class NativeDType : std::uint8_t { F32 = 0, F64 = 1, I32 = 2, U32 = 3, U8 = 4, U64 = 5 };

struct NativeBuffer {
    void* data{};
    std::size_t count{};
    NativeDType dtype{NativeDType::F32};
    bool writable{false};
};

struct NativeValue {
    enum class Kind : std::uint8_t { None = 0, F64 = 1, Bool = 2, String = 3, U64 = 4, Buffer = 5 } kind{Kind::None};
    double f64{};
    bool b{};
    std::string str;
    std::uint64_t u64{};
    NativeBuffer buf{};  // As a result: valid until the function is called again.
};

struct NativeFunction {
    std::string name;
    std::string dtsSig;
    std::function<Result<NativeValue>(std::span<const NativeValue> args)> invoke;
};

struct ColumnView {
    void* data{};
    std::size_t count{};
    NativeDType dtype{NativeDType::F32};
};

// Components of the same entities, one column element per entity in the order of `entities`.
struct NativeBatch {
    std::span<const std::uint64_t> entities;
    std::function<Result<ColumnView>(std::string_view component, std::string_view field)> column;
};

using ShaderCompileRequest = render::ShaderSource;
std::vector<std::string_view> shaderHookNames(render::ShaderHook hooks);

// A shader drawn once into a texture that then holds ordinary pixels, like any other asset.
struct TextureJob {
    render::TextureHandle texture;
    render::TextureData data;  // Size, format and sampling; the pixels are still to come.
    RenderPassDesc pass;       // Shader and its inputs.
    std::string location;      // Call site.
};

struct AssetFormat {
    std::string kind, name;
    std::vector<std::string> extensions;
};

struct DebugLine {
    render::Vec3 from, to;
    render::Color color{1, 1, 1, 1};
    float seconds = 0;  // Beyond the step it is drawn in.
};
struct TestInfo {
    std::string name, location;
    std::uint64_t maxSteps{};            // 0 when the test does not say.
    std::vector<std::string> arguments;  // What the game is started with, after "--".
};

// How far a game has come that another thread opens.
struct Opening {
    std::atomic<std::size_t> all{}, there{};  // Pieces of content, as far as they are known.
    std::atomic<bool> stop{};  // Set to give up: opening then fails soon.
};

// What an asset with onDemand brings for the graphics card. The materials have no textures yet.
struct Arriving {
    std::vector<std::shared_ptr<const render::MeshData>> meshes;
    std::vector<std::shared_ptr<const render::TextureData>> textures;
    std::vector<render::MaterialData> materials;
};

struct ScenePart;   // See ModelParts.hpp.
class LoadWatch;  // For tools; see watchLoads in Build.hpp.
// What Date and performance.now told the game, in order. Recordings keep it, and a replay hears the same again.
struct ClockLog {
    std::deque<double> said;
    bool keeps = true;   // What is told goes to the end of `said`.
    bool plays = false;  // What is told comes from its front, as long as there is any.
};

struct Services {
    render::Resources* resources = nullptr;
    ClockLog* clock = nullptr;  // Without one the game hears the true time.
    std::function<Result<render::ModelData>(std::string_view path)> importModel;
    std::function<Status(content::Registry&)> registerOperators;
    content::FileReader readFile;
    std::function<Result<TextMetrics>(const TextContent& text)> measureText;
    std::function<Result<TextOutline>(const TextContent& text)> textOutline;
    std::function<Result<TextLayout>(const TextContent& text)> layoutText;
    std::function<Status(world::StepContext& ctx, world::Target target, const LabelDesc& desc)> setLabel;
    std::function<Status(const SoundPlay& sound)> playSound;
    std::function<Status(const SoundControl& control)> controlSound;
    // Sounds and fonts that modules load with asset.*, by key. A key seen again replaces the earlier
    // one. Loading a font can fail; the function it returns makes the font available and cannot.
    std::function<void(const std::string& key, std::shared_ptr<const content::SoundAsset>)> addSound;
    std::function<void(SoundFeed)> feedSound;
    std::function<Result<std::function<void()>>(const std::string& key, const content::FontAsset&)> prepareFont;
    std::function<Status(const WindowRequest& request)> setWindow;
    // Every line that scripts print with console, as it happens; level is log, warn or error. Host::log keeps the first of them.
    std::function<void(std::string_view level, std::string_view line)> print;
    // Their results come back through Host::deliver, under the id of the request.
    std::function<void(FileRequest request)> file;
    std::function<void(NetRequest request)> net;
    std::function<void(GpuRequest request)> gpu;
    std::function<void(std::uint64_t id)> cancel;
    std::function<Status(const RumbleRequest& request)> rumble;
    // The project's action map. Without actions the names are only those that inputs were queued for.
    std::vector<std::string> actions;
    std::function<Result<std::vector<ActionBinding>>(std::string_view action)> actionBindings;
    std::function<Status(const std::string& action, std::optional<std::vector<ActionBinding>> bindings)> rebind;
    std::function<Status(const ShaderCompileRequest& req)> compileShader;
    std::function<Status(const std::optional<AtmosphereDesc>& desc)> setAtmosphere;
    std::function<Status(const RenderPipelineDesc& desc)> setRenderPipeline;
    std::function<Status(const RenderSettings& settings)> setRenderSettings;
    // The entity, with all below it, jumps in this step instead of moving there evenly.
    std::function<void(EntityHandle entity)> skipInterpolation;
    std::string shaderFolder = "Shaders";  // Of the project, by its path.
    bool renderTextures = false;  // Whether someone carries out Host::drainTextureJobs().
    // Development only: without them ctx.debug and ctx.measure cost nothing and tests are left out.
    std::function<void(std::span<const DebugLine>)> debugLines;
    std::function<void(std::string_view system, std::string_view part, double milliseconds)> partTime;
    std::function<void(const std::string&)> warn;  // What the author should know and nothing stops for.
    std::shared_ptr<LoadWatch> loading;  // Answers static generators whose results are known.
    bool tests = false;  // Load *.test.js modules after the entry and keep what defineTest registers.
    std::vector<NativeFunction> nativeFunctions;
    std::vector<std::string> nativePasses;  // What extensions record, for passes with `native`.
    std::vector<ShaderCompileRequest> gpuOperators;  // Slang programs of extensions, by name in gpu.
    // Content that does not come from modules, such as the files that objects of a scene show.
    std::vector<content::Node> content;
    // Of a released project: the static content its build made, and which text of a module stands for
    // which text of the project, so that recordings fit both.
    std::shared_ptr<const std::vector<content::Packed>> packed;
    std::function<Result<std::shared_ptr<const content::Value>>(const content::Packed&)> readPacked;  // Of those that were made. Any thread.
    std::string startScene;  // The scene file the game starts with, by the key of its content; empty when there is none.
    // Any thread: brings what an asset on demand holds to the graphics card before the game hears that it is there.
    std::function<void(const Arriving& what, const std::function<bool()>& stopped)> prepareGpu;
    std::shared_ptr<Opening> opening;
    bool levels = true;  // Static models get levels of detail where they have none.
    struct Stripped { std::string path, original, text; };  // Digests as in Host::bindings.
    std::vector<Stripped> stripped;
    // Machine code of its scripts: what the library that the build made exports, for as long as this is held. What it
    // does not hold runs interpreted, with the same results.
    std::shared_ptr<const void> compiled;
    // An object of a scene file by name or id, or a member of its model.
    std::function<std::optional<EntityHandle>(std::string_view object, std::string_view member)> sceneObject;
    // The same in one of the open scenes, by the number of the scene and the path of the object. Without it scenes cannot be opened.
    std::function<std::optional<EntityHandle>(std::uint64_t scene, std::string_view path)> sceneAt;
    // What a scene consists of, for ctx.spawnModel.
    std::function<Result<std::shared_ptr<const std::vector<ScenePart>>>(const std::string& scene)> sceneParts;
    // The texels of a compressed image, for ctx.gpu.readTexture.
    std::function<Result<content::ImageAsset>(const content::ImageAsset&)> uncompress;
    std::vector<AssetFormat> assetFormats;  // What asset.* can read, for describe().
    std::vector<world::Binding> extraBindings;
};
}
