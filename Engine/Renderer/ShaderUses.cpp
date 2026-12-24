// Compiling what the renderer asks for: shaders by themselves and together, one at a time or into bytes.
#include "DeviceObjects.hpp"
#include "PassCompiler.hpp"
#include "SceneLibrary.hpp"
#include "ShaderLibrary.hpp"

namespace haniya::renderer {
namespace {
using Entry = Materials::Impl::Entry;

Result<Entry> compileTogether(Materials::Impl& impl, ShaderSource material, const ShaderSource* fog, const ShaderSource* output) {
    material.name = (material.name.empty() ? "standard" : material.name) + (fog ? "+" + fog->name : "") + (output ? "+" + output->name : "");
    material.mode = ShaderMode::Hooks;
    return detail::compileDualLayer(*impl.compiler, impl.compilations, impl.generation, material, fog, output);
}
}

void attachCompiler(Materials& materials, gpu::ShaderCompiler* compiler) {
    auto* self = materials.impl_.get();
    self->compiler = compiler;
    self->compile = {};
    if (!compiler) return;
    compiler->setLibrary({{detail::sceneLibraryName, detail::sceneLibrary()}});
    self->compile.source = [self](const ShaderSource& source) { return self->compileSource(source); };
    self->compile.variant = [self](const Materials::Impl::Variant& names) -> Result<Entry> {
        std::array<std::optional<ShaderSource>, 3> parts;
        for (std::size_t i = 0; i < names.size(); ++i)
            if (!names[i].empty()) parts[i] = detail::sourceOf(names[i], self->entries.at(names[i]));
        return compileTogether(*self, parts[0].value_or(ShaderSource{}), parts[1] ? &*parts[1] : nullptr, parts[2] ? &*parts[2] : nullptr);
    };
    self->compile.skyCube = [self](const std::string& sky) {
        return detail::compileSkyCube(*self->compiler, self->compilations, detail::sourceOf(sky, self->entries.at(sky)));
    };
}

Result<std::unique_ptr<Materials>> Materials::create(gpu::ShaderCompiler& compiler) {
    HANIYA_TRY(builtins, Impl::compileBuiltins(compiler));
    HANIYA_TRY(materials, Impl::load(std::move(builtins)));
    attachCompiler(*materials, &compiler);
    return materials;
}

Result<std::vector<std::uint8_t>> compileToBytes(gpu::ShaderCompiler& compiler, const ShaderUse& use, bool withSource) {
    Materials::Impl impl;
    impl.compiler = &compiler;
    compiler.setLibrary({{detail::sceneLibraryName, detail::sceneLibrary()}});
    const auto digest = [](const ShaderSource* s) { return s ? shaderDigest(*s) : std::string{}; };
    detail::ShaderLibrary library;
    if (use.skyCube) {
        HANIYA_TRY(shader, detail::compileSkyCube(compiler, impl.compilations, *use.shader));
        Entry entry;
        entry.requiredPoints = {{"envCustomSkyMain", gpu::Stage::Compute}};
        entry.shader = std::move(shader);
        library.put(library.skyCubes, digest(use.shader), use.shader->name, std::move(entry));
    } else if (use.fog || use.output) {
        HANIYA_TRY(entry, compileTogether(impl, use.shader ? *use.shader : ShaderSource{}, use.fog, use.output));
        entry.sourceCode.clear();
        library.put({digest(use.shader), digest(use.fog), digest(use.output)}, use.shader ? use.shader->name : std::string{}, std::move(entry));
    } else {
        if (auto error = impl.compileSource(*use.shader)) return *error;
        auto& entry = impl.entries.at(use.shader->name);
        if (!withSource) entry.sourceCode.clear();
        library.put(library.shaders, digest(use.shader), use.shader->name, std::move(entry));
    }
    return detail::encode(library);
}
}  // namespace haniya::renderer
