#pragma once
// v2 TypeScript host public value types. Zero JS runtime, JSON, SDL, or Vulkan types appear here.
#include <haniya/content/Graph.hpp>
#include <haniya/render/Resources.hpp>
#include <haniya/script/PipelineTypes.hpp>
#include <haniya/world/Replay.hpp>
#include <haniya/world/Simulation.hpp>
#include <array>
#include <cstdint>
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
    world::Phase phase = world::Phase::PreGame;
    std::vector<std::string> reads, writes, after, before;
};

struct Source {
    std::string path;  // Clean POSIX relative path, e.g. "main.js" or "sub/helper.js".
    std::string text;
};

// Runaway guards, all adjustable under "limits" in project.haniya.
struct Budget {
    static constexpr std::uint64_t checksPerMegaOp = 100;  // One check per 10,000 loop iterations or calls.

    std::size_t memory = std::size_t(2) << 30;  // limits.scriptMemoryMiB
    std::size_t maxStack = 32 << 20;           // limits.scriptStackKiB
    std::uint32_t loadInterrupts = 2'000'000;   // limits.scriptLoadMegaOps: evaluating all modules.
    std::uint32_t interrupts = 200'000;         // limits.scriptStepMegaOps: one system run.
    std::size_t log = 1u << 20;                 // Captured console bytes.
};

// Axis order: left x, left y, right x, right y, left trigger, right trigger. Buttons are bits in
// platform::GamepadButton order.
struct GamepadState {
    static constexpr std::size_t axisCount = 6;
    bool connected = false;
    std::string name;
    std::array<float, axisCount> axes{};
    std::uint32_t down{}, pressed{}, released{};
    bool operator==(const GamepadState&) const = default;
};

struct TouchState {
    enum class Phase : std::uint8_t { Began, Moved, Held, Ended };
    std::uint64_t id{};
    float x{}, y{}, dx{}, dy{}, pressure = 1;
    Phase phase = Phase::Began;
    bool lifted = false;  // Ended within the step it began; reported as Ended in the next one.
    bool operator==(const TouchState&) const = default;
};

struct InputState {
    static constexpr std::size_t keyCount = 512;
    static constexpr std::size_t mouseButtonCount = 8;

    std::array<std::uint8_t, keyCount> keysDown{};
    std::array<std::uint8_t, keyCount> keysPressed{};
    std::array<std::uint8_t, keyCount> keysReleased{};
    std::array<std::uint8_t, mouseButtonCount> mouseDown{};
    std::array<std::uint8_t, mouseButtonCount> mousePressed{};
    std::array<std::uint8_t, mouseButtonCount> mouseReleased{};
    float mouseX{}, mouseY{}, mouseDx{}, mouseDy{};
    float wheelX{}, wheelY{};
    std::uint32_t width{1280}, height{720};
    std::uint32_t logicalWidth{1280}, logicalHeight{720};
    float dpiScale{1.0f};
    bool focused{true};
    std::string text;
    bool mouseLocked{false}, fullscreen{false};
    std::vector<GamepadState> gamepads;  // By slot; an empty slot is not connected.
    std::vector<TouchState> touches;

    void beginStep() noexcept {
        keysPressed.fill(0);
        keysReleased.fill(0);
        mousePressed.fill(0);
        mouseReleased.fill(0);
        mouseDx = mouseDy = wheelX = wheelY = 0;
        text.clear();
        for (auto& pad : gamepads) pad.pressed = pad.released = 0;
        std::erase_if(touches, [](const TouchState& t) { return t.phase == TouchState::Phase::Ended; });
        for (auto& t : touches) {
            t.dx = t.dy = 0;
            t.phase = t.lifted ? TouchState::Phase::Ended : TouchState::Phase::Held;
        }
    }

    void clearOnFocusLost() noexcept {
        keysDown.fill(0);
        keysPressed.fill(0);
        keysReleased.fill(0);
        mouseDown.fill(0);
        mousePressed.fill(0);
        mouseReleased.fill(0);
        mouseDx = mouseDy = wheelX = wheelY = 0;
        text.clear();
        for (auto& pad : gamepads) {
            pad.axes.fill(0);
            pad.down = pad.pressed = pad.released = 0;
        }
        touches.clear();
        focused = false;
    }
};

struct TextStyle {
    float size = 16.0f;
    std::uint8_t align = 0;  // 0 Left, 1 Center, 2 Right
    float lineHeight = 1.25f;
    float maxWidth = 0.0f;
    std::string font;  // Name in the project's fonts; empty means "default".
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
    std::vector<double> commands;
    TextMetrics metrics;
};

struct LabelDesc {
    std::string text;
    float size = 16.0f;
    std::uint8_t align = 0;
    float lineHeight = 1.25f;
    float maxWidth = 0.0f;
    render::Color color{};
    std::string font;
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

// What a script asks of the window; unset values stay as they are.
struct WindowRequest {
    std::optional<bool> mouseLocked, fullscreen, vsync;
    std::optional<std::string> cursor;  // platform::cursorNamed
    std::optional<float> maxFps;
    std::optional<std::string> title;
    std::optional<std::uint32_t> width, height;
};
struct RumbleRequest {
    std::uint32_t gamepad{};
    float low{}, high{}, leftTrigger{}, rightTrigger{};
    float seconds{};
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

struct ShaderUniformDesc {
    std::string name;
    render::UniformType type = render::UniformType::Float;
    bool operator==(const ShaderUniformDesc&) const = default;
};

struct ShaderCompileRequest {
    std::string name;
    std::string code;
    std::vector<std::string> params;
    std::uint8_t mode = 0;    // 0 Legacy, 1 Hooks, 2 Raw, 3 Compute, 4 Pass
    std::uint32_t hooks = 0;  // bitmask: 1 vertex, 2 surface, 4 light, 8 sky, 16 fog
    std::vector<ShaderUniformDesc> uniforms;
    std::vector<std::string> textures;
    std::vector<std::string> buffers;
    std::vector<std::string> attributes;
    std::vector<std::string> storageTextures;
};
// The names TypeScript uses. Parsing returns false for an unknown name.
bool parseUniformType(std::string_view name, render::UniformType& out) noexcept;
std::string_view uniformTypeName(render::UniformType type) noexcept;
bool parseShaderMode(std::string_view name, std::uint8_t& out) noexcept;
std::string_view shaderModeName(std::uint8_t mode) noexcept;
bool parseShaderHook(std::string_view name, std::uint32_t& bits) noexcept;
std::vector<std::string_view> shaderHookNames(std::uint32_t bits);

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

struct Services {
    render::Resources* resources = nullptr;
    std::function<Result<render::ModelData>(std::string_view path)> importModel;
    std::function<Status(content::Registry&)> registerOperators;
    content::FileReader readFile;
    std::function<Result<TextMetrics>(std::string_view text, const TextStyle& style)> measureText;
    std::function<Result<TextOutline>(std::string_view text, const TextStyle& style)> textOutline;
    std::function<Status(world::StepContext& ctx, world::Target target, const LabelDesc& desc)> setLabel;
    std::function<Status(const SoundPlay& sound)> playSound;
    std::function<Status(const SoundControl& control)> controlSound;
    // Sounds and fonts that modules load with asset.*, by key. A key seen again replaces the earlier
    // one. Loading a font can fail; the function it returns makes the font available and cannot.
    std::function<void(const std::string& key, std::shared_ptr<const content::SoundAsset>)> addSound;
    std::function<Result<std::function<void()>>(const std::string& key, const content::FontAsset&)> prepareFont;
    std::function<Status(const WindowRequest& request)> setWindow;
    std::function<Status(const RumbleRequest& request)> rumble;
    std::function<Status(const ShaderCompileRequest& req)> compileShader;
    std::function<Status(const std::optional<AtmosphereDesc>& desc)> setAtmosphere;
    std::function<Status(const RenderPipelineDesc& desc)> setRenderPipeline;
    bool renderTextures = false;  // Whether someone carries out Host::drainTextureJobs().
    std::vector<NativeFunction> nativeFunctions;
    std::vector<ShaderCompileRequest> gpuOperators;  // Slang programs of extensions, by name in gpu.
    std::vector<AssetFormat> assetFormats;  // What asset.* can read, for describe().
    std::vector<world::Binding> extraBindings;
};
}
