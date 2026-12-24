#pragma once
// What a project's shader is: its Slang code, which parts of the picture it decides, and what is bound to it.
#include <haniya/render/Resources.hpp>

#include <cstdint>
#include <string>
#include <vector>

namespace haniya::render {
enum class ShaderMode : std::uint8_t { Legacy, Hooks, Raw, Compute, Pass };

enum class ShaderHook : std::uint32_t {
    None = 0,
    Vertex = 1u << 0,
    Surface = 1u << 1,
    Light = 1u << 2,
    Sky = 1u << 3,
    Fog = 1u << 4,
    Ambient = 1u << 5,
    Output = 1u << 6,  // What a pass keeps of every material it draws, instead of its lit colour.
};
constexpr ShaderHook operator|(ShaderHook a, ShaderHook b) noexcept {
    return static_cast<ShaderHook>(static_cast<std::uint32_t>(a) | static_cast<std::uint32_t>(b));
}
constexpr ShaderHook operator&(ShaderHook a, ShaderHook b) noexcept {
    return static_cast<ShaderHook>(static_cast<std::uint32_t>(a) & static_cast<std::uint32_t>(b));
}
constexpr ShaderHook& operator|=(ShaderHook& a, ShaderHook b) noexcept { return a = a | b; }
constexpr bool hasHook(ShaderHook flags, ShaderHook bit) noexcept {
    return (static_cast<std::uint32_t>(flags) & static_cast<std::uint32_t>(bit)) != 0;
}

// What a shader takes a texture for. Integer textures are read texel by texel, never filtered.
enum class TextureKind : std::uint8_t { Flat, Array, Cube, Volume, UintFlat, IntFlat, UintArray, IntArray, UintVolume, IntVolume };
TextureDimension dimensionOf(TextureKind kind) noexcept;
// Whether textures of this format and dimension can be bound to it.
bool fits(TextureKind kind, PixelFormat format, TextureDimension dimension) noexcept;
// "a 3d texture of integers", for messages.
std::string describe(PixelFormat format, TextureDimension dimension);

struct ShaderUniform {
    std::string name;
    UniformType type = UniformType::Float;
    bool operator==(const ShaderUniform&) const = default;
};

struct ShaderTexture {
    std::string name;
    TextureKind kind = TextureKind::Flat;
    ShaderTexture() = default;
    ShaderTexture(std::string name_, TextureKind kind_ = TextureKind::Flat) : name(std::move(name_)), kind(kind_) {}
    ShaderTexture(const char* name_) : name(name_) {}
    bool operator==(const ShaderTexture&) const = default;
};

// A custom material: Legacy (`float4 shade(Surface s)`), Hooks (pluggable vertex/surface/light/ambient/sky/fog),
// or Raw (full vsMain + fsMain escape hatch). Keep name/code/params first for braced-init compat.
// What a shader writes besides or instead of one colour: float, vec2, vec4 and their int and uint kinds.
struct ShaderOutput {
    std::string name;
    UniformType type = UniformType::Vec4;
    bool operator==(const ShaderOutput&) const = default;
};

struct ShaderSource {
    std::string name, code;
    std::vector<std::string> params;
    ShaderMode mode = ShaderMode::Legacy;
    ShaderHook hooks = ShaderHook::None;
    std::vector<ShaderUniform> uniforms;
    std::vector<ShaderTexture> textures;
    std::vector<std::string> buffers;
    std::vector<std::string> attributes;
    std::vector<ShaderTexture> storageTextures;
    std::vector<ShaderOutput> outputs;
    bool levels = false;  // Meshes far away may have fewer vertices although this moves them.
    bool operator==(const ShaderSource&) const = default;
};
}
