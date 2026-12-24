#pragma once
#include <haniya/renderer/Renderer.hpp>

#include <array>
#include <functional>
#include <map>
#include <tuple>

namespace haniya::renderer {
namespace detail {
struct ShaderLibrary;
inline const std::vector<gpu::EntryPoint> materialPoints{
    {"vertexMain", gpu::Stage::Vertex}, {"fragmentMain", gpu::Stage::Fragment}};
// Shared by the development compiler, the baker and the runtime validator.
inline const std::vector<gpu::EntryPoint> standardPoints{
    {"vertexMain", gpu::Stage::Vertex}, {"fragmentMain", gpu::Stage::Fragment},
    {"idVertexMain", gpu::Stage::Vertex}, {"idMain", gpu::Stage::Fragment},
    {"shadowVertexMain", gpu::Stage::Vertex}, {"shadowMain", gpu::Stage::Fragment},
    {"unlitMain", gpu::Stage::Fragment},
    {"motionVertexMain", gpu::Stage::Vertex}, {"motionMain", gpu::Stage::Fragment}};
inline const std::vector<gpu::EntryPoint> cullPoints{
    {"flagMain", gpu::Stage::Compute}, {"scanMain", gpu::Stage::Compute}, {"scatterMain", gpu::Stage::Compute}};
inline const std::vector<gpu::EntryPoint> clusterPoints{{"clusterMain", gpu::Stage::Compute}};
inline const std::vector<gpu::EntryPoint> iblPoints{
    {"envSkyMain", gpu::Stage::Compute}, {"envMipMain", gpu::Stage::Compute}, {"irradianceMain", gpu::Stage::Compute},
    {"prefilterMain", gpu::Stage::Compute}, {"brdfLutMain", gpu::Stage::Compute}};
inline const std::vector<gpu::EntryPoint> atmospherePoints{
    {"fsVert", gpu::Stage::Vertex}, {"defaultSkyFrag", gpu::Stage::Fragment},
    {"bloomDownFrag", gpu::Stage::Fragment}, {"bloomUpFrag", gpu::Stage::Fragment},
    {"tonemapFrag", gpu::Stage::Fragment}};
inline const std::vector<gpu::EntryPoint> smoothingPoints{
    {"fullVertex", gpu::Stage::Vertex}, {"temporalFragment", gpu::Stage::Fragment}, {"edgeFragment", gpu::Stage::Fragment},
    {"resampleFragment", gpu::Stage::Fragment}, {"copyFragment", gpu::Stage::Fragment}, {"depthFragment", gpu::Stage::Fragment},
    {"restoreFragment", gpu::Stage::Fragment}};
}

struct Materials::Impl {
    struct UniformLayout {
        std::string name;
        render::UniformType type = render::UniformType::Float;
        std::uint32_t offset = 0;
    };
    struct Entry {
        gpu::CompiledShader shader;
        std::uint64_t generation = 0;
        ShaderMode mode = ShaderMode::Legacy;
        ShaderHook hooks = ShaderHook::None;
        std::vector<gpu::EntryPoint> requiredPoints = detail::materialPoints;
        std::vector<UniformLayout> uniforms;
        std::vector<render::ShaderTexture> textures;
        std::vector<std::string> buffers;
        std::vector<std::string> attributes;
        std::vector<render::ShaderTexture> storageTextures;
        std::vector<render::ShaderOutput> outputs;
        std::uint32_t texturesOffset = 0;
        std::uint32_t buffersOffset = 0;
        std::uint32_t storageOffset = 0;
        std::uint32_t extraBytes = 0;
        bool readsColor = false, readsDepth = false;  // passes: calls source() or sceneDepth()
        bool readsScene = false;  // passes: includes haniya/scene.slang
        std::uint32_t features = 0;  // bits of _haniyaFeatures that its own code asks for
        bool levels = false;      // materials: coarser levels of a mesh do although the shader moves its vertices
        bool anything = false;    // stands for a native pass, which takes textures of any kind
        std::string sourceCode;
        std::string digest;       // of all it was compiled from; empty for the standard material
        std::vector<std::string> legacyParams;
    };
    gpu::ShaderCompiler* compiler{};
    std::map<std::string, Entry, std::less<>> entries;  // "" is the standard material
    std::map<std::string, Entry, std::less<>> effects;
    // A material with the scene's fog and a pass's output hook compiled in: their names, either of the latter may be empty.
    using Variant = std::array<std::string, 3>;
    std::map<Variant, std::pair<std::array<std::uint64_t, 3>, Entry>> variants;  // with the generations they came from
    gpu::CompiledShader cull;
    gpu::CompiledShader clusters;
    gpu::CompiledShader ibl;
    gpu::CompiledShader atmosphere;
    gpu::CompiledShader smoothing;
    std::map<std::string, std::pair<std::uint64_t, gpu::CompiledShader>> skyCubeVariants;
    std::unique_ptr<const detail::ShaderLibrary> library;  // what a build compiled, asked before any compiler
    // Empty without haniya_material_compiler.
    struct Compile {
        std::function<Status(const ShaderSource&)> source;
        std::function<Result<Entry>(const Variant&)> variant;
        std::function<Result<gpu::CompiledShader>(const std::string&)> skyCube;
    } compile;
    std::uint64_t generation = 0;
    std::size_t compilations = 0;

    Impl();
    ~Impl();
    Result<const Entry*> variant(const Variant& names);
    bool knows(const Variant& names) const;  // Whether variant() has nothing to compile.
    Result<const gpu::CompiledShader*> skyCube(const std::string& sky);
    void use(const std::string& digest);  // of a shader in the library

    // Only haniya_material_compiler provides these functions.
    Status build(const std::string& name, std::string_view code, const std::vector<std::string>& params, bool effect = false);
    Status buildSource(const ShaderSource& source);
    Status compileSource(const ShaderSource& source);
    Status inputsOf(const render::MaterialData& material, std::string_view name, const SharedUniforms& shared) const;  // the same, checked before
    static Result<std::unique_ptr<Impl>> compileBuiltins(gpu::ShaderCompiler& compiler);

    static Result<std::unique_ptr<Materials>> load(std::unique_ptr<Impl> impl);
    Status validate() const;
};

namespace detail {
// Defined by the generated translation unit, without a compiler or shader sources.
std::unique_ptr<Materials::Impl> bakedShaders();
}
}
