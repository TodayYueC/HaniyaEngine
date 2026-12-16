#pragma once
#include <haniya/renderer/Renderer.hpp>

#include <map>

namespace haniya::renderer {
struct Materials::Impl {
    struct Entry {
        gpu::CompiledShader shader;
        std::uint64_t generation = 0;
    };
    gpu::ShaderCompiler* compiler{};
    std::map<std::string, Entry, std::less<>> entries;  // "" is the standard material
    std::map<std::string, Entry, std::less<>> effects;
    gpu::CompiledShader cull;
    gpu::CompiledShader clusters;
    std::uint64_t generation = 0;
    std::size_t compilations = 0;

    // Only haniya_material_compiler provides these two functions.
    Status build(const std::string& name, std::string_view code, const std::vector<std::string>& params, bool effect = false);
    static Result<std::unique_ptr<Impl>> compileBuiltins(gpu::ShaderCompiler& compiler);

    static Result<std::unique_ptr<Materials>> load(std::unique_ptr<Impl> impl);
    Status validate() const;
};

namespace detail {
inline const std::vector<gpu::EntryPoint> materialPoints{
    {"vertexMain", gpu::Stage::Vertex}, {"fragmentMain", gpu::Stage::Fragment}};
// Shared by the development compiler, the baker and the runtime validator.
inline const std::vector<gpu::EntryPoint> standardPoints{
    {"vertexMain", gpu::Stage::Vertex}, {"fragmentMain", gpu::Stage::Fragment},
    {"idVertexMain", gpu::Stage::Vertex}, {"idMain", gpu::Stage::Fragment},
    {"shadowVertexMain", gpu::Stage::Vertex}, {"shadowMain", gpu::Stage::Fragment},
    {"unlitMain", gpu::Stage::Fragment}};
inline const std::vector<gpu::EntryPoint> cullPoints{
    {"flagMain", gpu::Stage::Compute}, {"scanMain", gpu::Stage::Compute}, {"scatterMain", gpu::Stage::Compute}};
inline const std::vector<gpu::EntryPoint> clusterPoints{{"clusterMain", gpu::Stage::Compute}};

// Defined by the generated translation unit, without a compiler or shader sources.
std::unique_ptr<Materials::Impl> bakedShaders();
}
}
