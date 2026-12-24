#pragma once
// Private compiler helpers shared between MaterialCompiler.cpp and PassCompiler.cpp (haniya_material_compiler only).
#include "Materials.hpp"

namespace haniya::renderer::detail {

struct LayoutPlan {
    std::vector<Materials::Impl::UniformLayout> uniforms;
    std::uint32_t texturesOffset = 0;
    std::uint32_t buffersOffset = 0;
    std::uint32_t storageOffset = 0;
    std::uint32_t extraBytes = 0;
};

const char* slangType(render::UniformType t) noexcept;
std::string loadUniformExpr(render::UniformType t, std::uint32_t off);
Error formatCompileError(const Error& error, const std::string& file, const std::string& name,
                         const std::vector<std::string>& others = {});  // the shaders compiled into this one
LayoutPlan planLayout(const ShaderSource& src);
// What the source declares and where its inputs lie.
void describe(Materials::Impl::Entry& entry, const ShaderSource& source);
// What the entry was compiled from.
ShaderSource sourceOf(const std::string& name, const Materials::Impl::Entry& entry);

Result<Materials::Impl::Entry> compilePassOrCompute(gpu::ShaderCompiler& compiler, std::size_t& compilations,
                                                    std::uint64_t& generation, const ShaderSource& source);
Result<Materials::Impl::Entry> compileDualLayer(gpu::ShaderCompiler& compiler, std::size_t& compilations,
                                                std::uint64_t& generation, const ShaderSource& source,
                                                const ShaderSource* fog = nullptr, const ShaderSource* output = nullptr);
// A sky shader that fills the cube its light is made of.
Result<gpu::CompiledShader> compileSkyCube(gpu::ShaderCompiler& compiler, std::size_t& compilations, const ShaderSource& source);
Status compileAtmosphereBuiltins(Materials::Impl& impl);

}  // namespace haniya::renderer::detail
