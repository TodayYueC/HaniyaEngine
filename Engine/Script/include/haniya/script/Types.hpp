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

struct Budget {
    std::size_t memory = 32u << 20;      // Bytes per QuickJS runtime.
    std::uint32_t interrupts = 50'000;   // Interrupt handler checks per call.
    std::size_t commands = 20'000;       // Structural commands per system step.
    std::size_t log = 64u << 10;         // Max captured console bytes.
    std::size_t maxStack = 256u << 10;   // JS call stack cap (safely under 1 MiB MSVC native stack).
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

    void beginStep() noexcept {
        keysPressed.fill(0);
        keysReleased.fill(0);
        mousePressed.fill(0);
        mouseReleased.fill(0);
        mouseDx = mouseDy = wheelX = wheelY = 0;
        text.clear();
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
        focused = false;
    }
};

struct TextStyle {
    float size = 16.0f;
    std::uint8_t align = 0;  // 0 Left, 1 Center, 2 Right
    float lineHeight = 1.25f;
    float maxWidth = 0.0f;
    std::uint32_t font = 0;
};

struct TextMetrics {
    float width{}, height{};
    float left{}, right{}, bottom{}, top{};
    std::uint32_t lines{};
    std::size_t missing{};
};

struct LabelDesc {
    std::string text;
    float size = 16.0f;
    std::uint8_t align = 0;
    float lineHeight = 1.25f;
    float maxWidth = 0.0f;
    render::Color color{};
    std::uint32_t font = 0;
    std::uint32_t layers = 1;
    bool pickable = true;
};

struct SoundPlay {
    std::string cue;
    EntityHandle source{};
    float gain = 1.0f;
    float pan = 0.0f;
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
    NativeBuffer buf{};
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

struct Services {
    render::Resources* resources = nullptr;
    std::function<Result<render::ModelData>(std::string_view path)> importModel;
    std::function<Status(content::Registry&)> registerOperators;
    content::FileReader readFile;
    std::function<Result<TextMetrics>(std::string_view text, const TextStyle& style)> measureText;
    std::function<Status(world::StepContext& ctx, world::Target target, const LabelDesc& desc)> setLabel;
    std::function<Status(const SoundPlay& sound)> playSound;
    std::function<Status(const ShaderCompileRequest& req)> compileShader;
    std::function<Status(const std::optional<AtmosphereDesc>& desc)> setAtmosphere;
    std::function<Status(const RenderPipelineDesc& desc)> setRenderPipeline;
    std::vector<NativeFunction> nativeFunctions;
    std::vector<world::Binding> extraBindings;
};
}
