#include "Materials.hpp"
#include "ShaderLayout.hpp"
#include "Shaders.hpp"

#include <algorithm>
#include <cctype>

namespace haniya::renderer {
namespace {
bool identifier(std::string_view s) {
    if (s.empty() || !(std::isalpha(static_cast<unsigned char>(s[0])) || s[0] == '_'))
        return false;
    return std::all_of(s.begin(), s.end(), [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; });
}

bool printableName(std::string_view name) {
    return !name.empty() &&
           std::none_of(name.begin(), name.end(), [](char c) { return static_cast<unsigned char>(c) < 32 || c == '"' || c == '\\'; });
}
}

Status Materials::Impl::build(const std::string& name, std::string_view code, const std::vector<std::string>& params, bool effect) {
    if (!compiler)
        return Error{ErrorCode::InvalidValue, "shader." + name, "baked materials cannot compile source"};
    std::string text = effect ? std::string(detail::effectPrelude)
                              : std::string(detail::lightTypes) + detail::prelude + detail::shaderLayout;
    static constexpr char lanes[] = "xyzw";
    for (std::size_t i = 0; i < params.size(); ++i)
        text += "#define " + params[i] + " s.material." + lanes[i] + "\n";
    const std::string file = (name.empty() ? std::string("standard") : name) + ".slang";
    text += "#line 1 \"" + file + "\"\n";
    text += code;
    text += effect ? "\n#line 1 \"effect-entries\"\n" : "\n#line 1 \"material-entries\"\n";
    for (const auto& p : params)
        text += "#undef " + p + "\n";
    text += effect ? detail::effectEntries : detail::entries;
    auto points = detail::materialPoints;
    if (effect)
        points = {{"effectVertex", gpu::Stage::Vertex}, {"effectFragment", gpu::Stage::Fragment}};
    else if (name.empty())
        points = detail::standardPoints;
    ++compilations;
    auto result = compiler->compile(text, file, points);
    if (auto* error = std::get_if<Error>(&result)) {
        // path is "<file>:<line>:<column>" of the first error.
        std::string where = error->path, line;
        if (auto last = where.rfind(':'); last != std::string::npos)
            if (auto colon = where.rfind(':', last - 1); colon != std::string::npos) {
                line = where.substr(colon + 1, last - colon - 1);
                where.resize(colon);
            }
        const std::string path = "shader." + (name.empty() ? std::string("standard") : name);
        if (where == file && !line.empty())
            return Error{ErrorCode::Script, path, "line " + line + ": " + error->message};
        return Error{ErrorCode::Script, path, "engine wrapper failed: " + error->message};
    }
    (effect ? effects : entries)[name] = Entry{std::get<gpu::CompiledShader>(std::move(result)), ++generation};
    return {};
}

Result<std::unique_ptr<Materials::Impl>> Materials::Impl::compileBuiltins(gpu::ShaderCompiler& compiler) {
    auto impl = std::make_unique<Impl>();
    impl->compiler = &compiler;
    if (auto error = impl->build("", "float4 shade(Surface s) { return standard(s); }\n", {}))
        return *error;
    auto cull = compiler.compile(detail::culling, "culling.slang", detail::cullPoints);
    if (auto* error = std::get_if<Error>(&cull))
        return Error{ErrorCode::Script, "shader.culling", "engine shader failed: " + error->path + ": " + error->message};
    impl->cull = std::get<gpu::CompiledShader>(std::move(cull));
    auto clusters = compiler.compile(std::string(detail::lightTypes) + detail::clustering, "clusters.slang", detail::clusterPoints);
    if (auto* error = std::get_if<Error>(&clusters))
        return Error{ErrorCode::Script, "shader.clusters", "engine shader failed: " + error->path + ": " + error->message};
    impl->clusters = std::get<gpu::CompiledShader>(std::move(clusters));
    return impl;
}

Result<std::unique_ptr<Materials>> Materials::create(gpu::ShaderCompiler& compiler) {
    auto result = Impl::compileBuiltins(compiler);
    if (auto* error = std::get_if<Error>(&result))
        return *error;
    return Impl::load(std::get<std::unique_ptr<Impl>>(std::move(result)));
}

Status Materials::compile(const EffectSource& source) {
    if (!printableName(source.name))
        return Error{ErrorCode::InvalidValue, "shader", "an effect needs a printable name without quotes or backslashes"};
    return impl_->build(source.name, source.code, {}, true);
}

Status Materials::compile(const ShaderSource& source) {
    if (!printableName(source.name))
        return Error{ErrorCode::InvalidValue, "shader", "a material needs a printable name without quotes or backslashes"};
    const std::string path = "shader." + source.name;
    if (source.params.size() > 4)
        return Error{ErrorCode::OutOfRange, path, "at most 4 params, got " + std::to_string(source.params.size())};
    for (const auto& p : source.params)
        if (!identifier(p))
            return Error{ErrorCode::InvalidValue, path, "param '" + p + "' is not an identifier"};
    return impl_->build(source.name, source.code, source.params);
}
}
