// What a build compiles ahead, and materials that have nothing else.
#include <haniya/gpu/Shaders.hpp>
#include <haniya/renderer/Baked.hpp>
#include <haniya/renderer/Library.hpp>
#include <algorithm>
#include <iostream>
#include <stdexcept>

#define CHECK(...) do { if (!(__VA_ARGS__)) throw std::runtime_error(std::string(#__VA_ARGS__) + " @ line " + std::to_string(__LINE__)); } while (false)

namespace rr = haniya::renderer;
using haniya::base::Error;
using haniya::base::ErrorCode;
using Bytes = std::vector<std::uint8_t>;

namespace {
template<class T> T value(haniya::base::Result<T> result) {
    if (auto* error = std::get_if<Error>(&result)) throw std::runtime_error(error->path + ": " + error->message);
    return std::get<T>(std::move(result));
}
rr::ShaderSource hooks(const char* name, rr::ShaderHook which, const char* code) {
    rr::ShaderSource s;
    s.name = name, s.code = code, s.mode = rr::ShaderMode::Hooks, s.hooks = which;
    return s;
}

void run() {
    auto compiler = value(haniya::gpu::ShaderCompiler::create());
    std::vector<rr::ShaderSource> sources{
        hooks("paint", rr::ShaderHook::Surface, "void surface(inout Surface s, SurfaceContext ctx) { s.albedo.rgb = u.tint; }"),
        hooks("mist", rr::ShaderHook::Fog, "float3 fog(float3 color, float distance, float3 position, EnvContext env) { return color * .5; }"),
        hooks("dawn", rr::ShaderHook::Sky, "float3 sky(float3 dir, EnvContext env) { return dir; }")};
    sources[0].uniforms = {{"tint", haniya::render::UniformType::Vec3}};
    rr::ShaderSource pass;
    pass.name = "copy", pass.code = "float4 effect(float2 uv) { return source(uv); }", pass.mode = rr::ShaderMode::Pass;
    sources.push_back(pass);

    // Each alone, the light of the sky, and the standard material and the painted one in the mist.
    const auto uses = rr::usesOf(sources);
    CHECK(uses.size() == 4 + 1 + 2);
    CHECK(std::ranges::count_if(uses, [](const auto& use) { return use.skyCube; }) == 1);
    CHECK(std::ranges::count_if(uses, [&](const auto& use) { return use.fog == &sources[1]; }) == 2);

    std::vector<Bytes> products;
    for (const auto& use : uses) products.push_back(value(rr::compileToBytes(*compiler, use)));
    CHECK(products[0] == value(rr::compileToBytes(*compiler, uses[0])));
    std::vector<std::span<const std::uint8_t>> parts(products.begin(), products.end());
    parts.push_back(products[0]);  // Twice is as good as once.
    const auto library = value(rr::joinLibraries(parts, std::span(sources).first(1)));
    CHECK(library == value(rr::joinLibraries(std::span(parts).first(products.size()), std::span(sources).first(1))));
    std::size_t apart = 0;
    for (const auto& each : products) apart += each.size();
    std::cout << uses.size() << " programs, " << apart << " bytes apart, " << library.size() << " together\n";
    CHECK(library.size() < apart);
    CHECK(std::search(library.begin(), library.end(), sources[0].code.begin(), sources[0].code.end()) == library.end());

    // Without a compiler: what is in the library, by all that it was compiled from.
    auto materials = value(rr::bakedMaterials());
    CHECK(!materials->has("paint"));
    CHECK(!materials->add(library));
    CHECK(materials->has("paint") && !materials->has("copy"));
    CHECK(!materials->compile(sources[3]) && materials->has("copy"));
    auto other = sources[3];
    other.code += "\n// another\n";
    const auto refused = materials->compile(other);
    CHECK(refused && refused->code == ErrorCode::Unsupported && refused->path == "shader.copy" && refused->message.find("defineShader") != std::string::npos);
    CHECK(materials->compilations() == 0);
    rr::attachCompiler(*materials, compiler.get());
    CHECK(!materials->compile(other) && materials->compilations() == 1);
    CHECK(!materials->compile(sources[3]) && materials->compilations() == 1);
    rr::attachCompiler(*materials, nullptr);
    CHECK(materials->compile(other));

    // Files that are not whole, or not of this kind, say so.
    for (std::size_t size = 0; size < library.size(); size += 1 + size / 7) {
        const auto error = value(rr::bakedMaterials())->add(std::span(library).first(size));
        CHECK(error && error->code == ErrorCode::Corrupt);
    }
    auto longer = library;
    longer.push_back(0);
    CHECK(value(rr::bakedMaterials())->add(longer));

    // Mistakes are found while building, at their line.
    auto wrong = sources[0];
    wrong.code = "void surface(inout Surface s, SurfaceContext ctx) {\n  s.albedo.rgb = nothing; }";
    const auto failed = rr::compileToBytes(*compiler, {&wrong});
    const auto* error = std::get_if<Error>(&failed);
    CHECK(error && error->message.starts_with("line 2:"));
}
}

int main() {
    try {
        run();
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
    std::cout << "ShaderLibrary: all passed\n";
}
