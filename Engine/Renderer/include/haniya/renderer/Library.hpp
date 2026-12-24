#pragma once
// Compiled shaders as bytes, for games that ship without a compiler (see Cook.md). A library knows shaders
// by all they were compiled from, so a game that asks for the same source gets what the build made of it.
#include <haniya/renderer/Renderer.hpp>

namespace haniya::renderer {
// What is compiled as one program: a shader alone, a material (none is the standard one) with the scene's fog
// and the output hook of a pass, or a sky for the light it gives.
struct ShaderUse {
    const ShaderSource* shader = nullptr;
    const ShaderSource* fog = nullptr;
    const ShaderSource* output = nullptr;
    bool skyCube = false;
};
std::string shaderDigest(const ShaderSource& source);  // Of all that decides what it compiles to, but for the files it includes.
// All that drawing can ask for when a game has these shaders.
std::vector<ShaderUse> usesOf(std::span<const ShaderSource> shaders);

// A library with this one use. The same source gives the same bytes. Requires haniya_material_compiler.
// `withSource` keeps the text too, for games that have a compiler and combine it with shaders of their own.
[[nodiscard]] Result<std::vector<std::uint8_t>> compileToBytes(gpu::ShaderCompiler& compiler, const ShaderUse& use, bool withSource = false);

// Everything in the parts, each program once. Materials::add makes `ready` available right away, others when
// they are asked for.
[[nodiscard]] Result<std::vector<std::uint8_t>> joinLibraries(std::span<const std::span<const std::uint8_t>> parts, std::span<const ShaderSource> ready);

// Lets materials that were baked or come from a library compile further ones. The compiler must outlive them;
// without one they are as they were.
void attachCompiler(Materials& materials, gpu::ShaderCompiler* compiler);
}
