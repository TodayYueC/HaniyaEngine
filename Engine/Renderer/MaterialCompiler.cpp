#include "DeviceObjects.hpp"
#include "Materials.hpp"
#include "PassCompiler.hpp"
#include "SceneLibrary.hpp"
#include "ShaderBindings.hpp"
#include <haniya/render/Names.hpp>
#include "ShaderCommon.hpp"
#include "ShaderHookEntries.hpp"
#include "ShaderHooks.hpp"
#include "ShaderLayout.hpp"
#include "ShaderLighting.hpp"
#include "ShaderMotion.hpp"
#include "Shaders.hpp"

#include <algorithm>
#include <cctype>
#include <regex>
#include <set>
#include <sstream>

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

}  // namespace

namespace detail {
const char* slangType(render::UniformType t) noexcept {
    using U = render::UniformType;
    switch (t) {
    case U::Float: return "float";
    case U::Vec2: return "float2";
    case U::Vec3: return "float3";
    case U::Vec4: return "float4";
    case U::Int: return "int";
    case U::IVec2: return "int2";
    case U::IVec4: return "int4";
    case U::Uint: return "uint";
    case U::UVec2: return "uint2";
    case U::UVec4: return "uint4";
    case U::Bool: return "bool";
    case U::Mat3: return "float3x3";
    case U::Mat4: return "float4x4";
    }
    return "float";
}

std::string loadUniformExpr(render::UniformType t, std::uint32_t off) {
    using U = render::UniformType;
    const std::string o = std::to_string(off) + "u";
    const std::string b = "buffers[NonUniformResourceIndex(eb)]";
    switch (t) {
    case U::Float: return "asfloat(" + b + ".Load(eo + " + o + "))";
    case U::Vec2: return "asfloat(" + b + ".Load2(eo + " + o + "))";
    case U::Vec3: return "asfloat(" + b + ".Load3(eo + " + o + "))";
    case U::Vec4: return "asfloat(" + b + ".Load4(eo + " + o + "))";
    case U::Int: return "asint(" + b + ".Load(eo + " + o + "))";
    case U::IVec2: return "asint(" + b + ".Load2(eo + " + o + "))";
    case U::IVec4: return "asint(" + b + ".Load4(eo + " + o + "))";
    case U::Uint: return b + ".Load(eo + " + o + ")";
    case U::UVec2: return b + ".Load2(eo + " + o + ")";
    case U::UVec4: return b + ".Load4(eo + " + o + ")";
    case U::Bool: return "(" + b + ".Load(eo + " + o + ") != 0u)";
    case U::Mat3:
        return "float3x3(asfloat(" + b + ".Load3(eo + " + std::to_string(off) + "u)), asfloat(" + b +
               ".Load3(eo + " + std::to_string(off + 16) + "u)), asfloat(" + b + ".Load3(eo + " +
               std::to_string(off + 32) + "u)))";
    case U::Mat4:
        return "float4x4(asfloat(" + b + ".Load4(eo + " + std::to_string(off) + "u)), asfloat(" + b +
               ".Load4(eo + " + std::to_string(off + 16) + "u)), asfloat(" + b + ".Load4(eo + " +
               std::to_string(off + 32) + "u)), asfloat(" + b + ".Load4(eo + " + std::to_string(off + 48) + "u)))";
    }
    return "0.0";
}

Error formatCompileError(const Error& error, const std::string& file, const std::string& name,
                         const std::vector<std::string>& others) {
    std::string where = error.path, line, col;
    if (auto last = where.rfind(':'); last != std::string::npos && last > 0) {
        if (auto colon = where.rfind(':', last - 1); colon != std::string::npos) {
            col = where.substr(last + 1);
            line = where.substr(colon + 1, last - colon - 1);
            where.resize(colon);
        }
    }
    const auto other = std::ranges::find_if(others, [&](const std::string& o) { return where == o + ".slang"; });
    const std::string path = "shader." + (other != others.end() ? *other : name.empty() ? std::string("standard") : name);
    if ((where == file || other != others.end()) && !line.empty()) {
        const std::string loc = col.empty() ? ("line " + line) : ("line " + line + ":" + col);
        return Error{ErrorCode::Script, path, loc + ": " + error.message};
    }
    if (where.ends_with(".slang") && !line.empty())  // A file it includes.
        return Error{ErrorCode::Script, path, where + ":" + line + (col.empty() ? "" : ":" + col) + ": " + error.message};
    return Error{ErrorCode::Script, path, "engine wrapper failed: " + error.message};
}

LayoutPlan planLayout(const ShaderSource& src) {
    LayoutPlan p;
    std::uint32_t cursor = 0;
    for (const auto& u : src.uniforms) {
        const auto align = static_cast<std::uint32_t>(render::uniformAlign(u.type));
        const auto size = static_cast<std::uint32_t>(render::uniformSize(u.type));
        cursor = (cursor + align - 1u) / align * align;
        p.uniforms.push_back({u.name, u.type, cursor});
        cursor += size;
    }
    cursor = (cursor + 3u) / 4u * 4u;
    p.texturesOffset = cursor;
    cursor += static_cast<std::uint32_t>(src.textures.size()) * 8u;
    p.buffersOffset = cursor;
    cursor += static_cast<std::uint32_t>(src.buffers.size()) * 4u;
    p.storageOffset = cursor;
    cursor += static_cast<std::uint32_t>(src.storageTextures.size()) * 4u;
    p.extraBytes = cursor ? ((cursor + 15u) / 16u * 16u) : 0u;
    return p;
}

void describe(Materials::Impl::Entry& e, const ShaderSource& source) {
    const auto plan = planLayout(source);
    e.mode = source.mode;
    e.hooks = source.hooks;
    e.uniforms = plan.uniforms;
    e.textures = source.textures;
    e.buffers = source.buffers;
    e.attributes = source.attributes;
    e.storageTextures = source.storageTextures;
    e.outputs = source.outputs;
    e.levels = source.levels;
    e.texturesOffset = plan.texturesOffset;
    e.buffersOffset = plan.buffersOffset;
    e.storageOffset = plan.storageOffset;
    e.extraBytes = plan.extraBytes;
    e.sourceCode = source.code;
}

ShaderSource sourceOf(const std::string& name, const Materials::Impl::Entry& e) {
    ShaderSource s;
    s.name = name;
    s.mode = e.mode;
    s.hooks = e.hooks;
    s.code = e.sourceCode;
    for (const auto& u : e.uniforms) s.uniforms.push_back({u.name, u.type});
    s.textures = e.textures;
    s.buffers = e.buffers;
    s.attributes = e.attributes;
    s.storageTextures = e.storageTextures;
    s.outputs = e.outputs;
    s.levels = e.levels;
    return s;
}
}  // namespace detail

namespace {
using detail::formatCompileError;
using detail::LayoutPlan;
using detail::planLayout;

std::string emitBindingCode(const ShaderSource& src, const LayoutPlan& plan) {
    std::ostringstream out;
    out << detail::uniformCode(plan);
    out << "Uniforms uniformsOf(uint mat) {\n    Uniforms r;\n";
    if (plan.uniforms.empty()) {
        out << "    r._empty = 0u;\n";
    } else {
        out << "    uint eb, eo; _haniyaLoadExtraHeader(mat, eb, eo);\n";
        out << detail::uniformLoads(plan, "r");
    }
    out << "    return r;\n}\n";
    out << "void _haniyaBindMaterial(uint mat) {\n";
    if (plan.extraBytes > 0) {
        out << "    _haniyaLoadExtraHeader(mat, _haniyaExtraBuf, _haniyaExtraOff);\n";
        if (!plan.uniforms.empty())
            out << "    u = uniformsOf(mat);\n";
    }
    out << "}\n";
    out << "void bindMaterial(uint mat) { _haniyaBindMaterial(mat); }\n";

    out << detail::bindingCode(src, plan, {"_haniyaExtraBuf", "_haniyaExtraOff", true, true});
    for (const auto& a : src.attributes) {
        const auto h = detail::fnv1a32(a);
        out << "float4 attr_" << a << "(uint vertex) { return meshAttrFloat(vertex, " << h << "u, float4(0, 0, 0, 0)); }\n";
        out << "uint4 attrUint_" << a << "(uint vertex) { return meshAttrUint(vertex, " << h << "u, uint4(0, 0, 0, 0)); }\n";
    }
    return out.str();
}

// `vertex` and `surface` change what they are given. Written any other way they would compile and do nothing.
Status changesItsInput(const ShaderSource& s, const std::string& path, const char* hook, const char* wanted) {
    const std::regex declared(std::string("(\\w+)\\s+") + hook + "\\s*\\(\\s*(\\w+)\\s+\\w+");
    for (std::sregex_iterator it(s.code.begin(), s.code.end(), declared), end; it != end; ++it) {
        if ((*it)[1] == "return" || ((*it)[1] == "void" && (*it)[2] == "inout")) continue;
        const auto line = 1 + std::count(s.code.begin(), s.code.begin() + it->position(), '\n');
        return Error{ErrorCode::Script, path, "line " + std::to_string(line) + ": write the hook as `" + wanted + "`; it changes its first parameter"};
    }
    return {};
}

Status validateSource(const ShaderSource& s, const std::string& path) {
    if (s.mode == ShaderMode::Legacy) {
        if (s.params.size() > 4)
            return Error{ErrorCode::OutOfRange, path, "at most 4 params, got " + std::to_string(s.params.size())};
        for (const auto& p : s.params)
            if (!identifier(p))
                return Error{ErrorCode::InvalidValue, path, "param '" + p + "' is not an identifier"};
        return {};
    }
    if (s.mode == ShaderMode::Hooks) {
        if (s.hooks == ShaderHook::None)
            return Error{ErrorCode::InvalidValue, path, "hooks shader must enable at least one hook"};
        if (hasHook(s.hooks, ShaderHook::Vertex))
            if (auto e = changesItsInput(s, path, "vertex", "void vertex(inout VertexInput v, DrawContext ctx)")) return e;
        if (hasHook(s.hooks, ShaderHook::Surface))
            if (auto e = changesItsInput(s, path, "surface", "void surface(inout Surface s, SurfaceContext ctx)")) return e;
        const bool hasSky = hasHook(s.hooks, ShaderHook::Sky);
        const bool hasGeom = hasHook(s.hooks, ShaderHook::Vertex) || hasHook(s.hooks, ShaderHook::Surface) ||
                             hasHook(s.hooks, ShaderHook::Light) || hasHook(s.hooks, ShaderHook::Ambient) || hasHook(s.hooks, ShaderHook::Fog);
        if (hasSky && hasGeom)
            return Error{ErrorCode::InvalidValue, path, "sky hook cannot be combined with geometry hooks"};
        const bool hasOutput = hasHook(s.hooks, ShaderHook::Output);
        if (hasOutput && s.hooks != ShaderHook::Output)
            return Error{ErrorCode::InvalidValue, path, "the output hook stands alone; the materials a pass draws bring the other hooks"};
        if ((hasSky || hasOutput) && !s.attributes.empty())
            return Error{ErrorCode::InvalidValue, path, "sky and output hooks have no vertices, so no attributes"};
    }
    if (s.mode != ShaderMode::Compute && !s.storageTextures.empty())
        return Error{ErrorCode::InvalidValue, path, "storageTextures are only supported in compute shaders"};
    if ((s.mode == ShaderMode::Compute || s.mode == ShaderMode::Pass) && !s.attributes.empty())
        return Error{ErrorCode::InvalidValue, path, "compute and pass shaders do not support vertex attributes"};
    std::set<std::string> names;
    auto checkUnique = [&](const std::string& n, const char* kind) -> Status {
        if (!identifier(n)) return Error{ErrorCode::InvalidValue, path, std::string(kind) + " '" + n + "' is not an identifier"};
        if (!names.insert(n).second) return Error{ErrorCode::Conflict, path, "duplicate binding name '" + n + "'"};
        return {};
    };
    for (const auto& u : s.uniforms) {
        if (!render::uniformSize(u.type))
            return Error{ErrorCode::InvalidValue, path, "unknown uniform type for '" + u.name + "'"};
        if (auto e = checkUnique(u.name, "uniform")) return e;
    }
    for (const auto& t : s.textures) if (auto e = checkUnique(t.name, "texture")) return e;
    for (const auto& b : s.buffers) if (auto e = checkUnique(b, "buffer")) return e;
    for (const auto& st : s.storageTextures) {
        if (auto e = checkUnique(st.name, "storageTexture")) return e;
        const auto dimension = render::dimensionOf(st.kind);
        if (dimension != render::TextureDimension::Tex2D && dimension != render::TextureDimension::Tex3D)
            return Error{ErrorCode::InvalidValue, path, "storage texture '" + st.name + "' is one layer or face, a 2d kind, or a whole 3d texture; choose the layer where it is bound"};
    }
    if (!s.outputs.empty() && s.mode != ShaderMode::Pass && s.mode != ShaderMode::Raw && !(s.mode == ShaderMode::Hooks && hasHook(s.hooks, ShaderHook::Output)))
        return Error{ErrorCode::InvalidValue, path, "outputs belong to pass and raw shaders and to the output hook"};
    std::set<std::string> outputNames;
    for (const auto& o : s.outputs) {
        if (!identifier(o.name)) return Error{ErrorCode::InvalidValue, path, "output '" + o.name + "' is not an identifier"};
        if (!outputNames.insert(o.name).second) return Error{ErrorCode::Conflict, path, "duplicate output '" + o.name + "'"};
        if (o.type == render::UniformType::Bool || o.type >= render::UniformType::Mat3)
            return Error{ErrorCode::InvalidValue, path, "output '" + o.name + "' must be a number or a vector"};
    }
    std::set<std::string> attrNames;
    for (const auto& a : s.attributes) {
        if (!identifier(a)) return Error{ErrorCode::InvalidValue, path, "attribute '" + a + "' is not an identifier"};
        if (!attrNames.insert(a).second) return Error{ErrorCode::Conflict, path, "duplicate attribute '" + a + "'"};
    }
    return {};
}

Result<Materials::Impl::Entry> compileDualLayer(gpu::ShaderCompiler& compiler, std::size_t& compilations,
                                                std::uint64_t& generation, const ShaderSource& source,
                                                const ShaderSource* fog = nullptr, const ShaderSource* output = nullptr) {
    const std::string file = (source.name.empty() ? std::string("standard") : source.name) + ".slang";
    const LayoutPlan plan = planLayout(source);
    const bool isSky = source.mode == ShaderMode::Hooks && hasHook(source.hooks, ShaderHook::Sky);

    std::string text;
    std::vector<gpu::EntryPoint> points;
    if (isSky) {
        text = std::string(detail::lightTypes) + detail::skyPrelude + detail::envContextHelpers +
               detail::sceneShaderCode(source, "_haniyaSky", "buffers[pc.frame].Load(skyInputsAt)", false) + detail::skyEntries;
        points = {{"skyVertex", gpu::Stage::Vertex}, {"skyFragment", gpu::Stage::Fragment}};
    } else {
        text = std::string(detail::lightTypes) + detail::prelude + detail::environment + detail::sceneTypes + detail::motionTypes + detail::lighting + detail::shaderLayout +
               detail::vertexPullHelpers + detail::envContextHelpers + detail::hookPrelude;
        text += emitBindingCode(source, plan) + detail::outputCode(source);
        text += "#line 1 \"" + file + "\"\n";
        text += source.code;
        if (source.mode == ShaderMode::Hooks) {
            text += "\n#line 1 \"material-entries\"\n";
            text += detail::undefineBindings(source);
            if (hasHook(source.hooks, ShaderHook::Vertex)) text += "#define _HANIYA_HAS_VERTEX 1\n";
            if (hasHook(source.hooks, ShaderHook::Surface)) text += "#define _HANIYA_HAS_SURFACE 1\n";
            if (hasHook(source.hooks, ShaderHook::Light)) text += "#define _HANIYA_HAS_LIGHT 1\n";
            if (hasHook(source.hooks, ShaderHook::Ambient)) text += "#define _HANIYA_HAS_AMBIENT 1\n";
            if (hasHook(source.hooks, ShaderHook::Fog)) text += "#define _HANIYA_HAS_FOG 1\n";
            if (fog) text += "#define _HANIYA_SCENE_FOG 1\n" + detail::sceneShaderCode(*fog, "_haniyaFog", "buffers[pc.frame].Load(fogInputsAt)", true);
            if (output)
                text += output->outputs.empty() ? "#define _HANIYA_OUTPUT float4\n#define _HANIYA_OUTPUT_SEMANTIC : SV_Target\n#define _HANIYA_WIDEN\n"
                                                : "#define _HANIYA_OUTPUT _haniyaOutput::_HaniyaTargets\n#define _HANIYA_OUTPUT_SEMANTIC\n#define _HANIYA_WIDEN _haniyaOutput::_haniyaWiden\n";
            text += detail::sharedEntryHelpers;
            text += detail::hookEntries;
            if (output) {
                text += detail::outputHelpers + detail::sceneShaderCode(*output, "_haniyaOutput", "pc.hasShadowMap >> 1", true) + detail::outputEntry;
                points = {{"vertexMain", gpu::Stage::Vertex}, {"outputMain", gpu::Stage::Fragment}};
            } else if (hasHook(source.hooks, ShaderHook::Vertex)) {
                points = {
                    {"vertexMain", gpu::Stage::Vertex}, {"fragmentMain", gpu::Stage::Fragment},
                    {"idVertexMain", gpu::Stage::Vertex}, {"idMain", gpu::Stage::Fragment},
                    {"shadowVertexMain", gpu::Stage::Vertex}, {"shadowMain", gpu::Stage::Fragment},
                };
            } else {
                points = detail::materialPoints;
            }
            // Only what a hook can move or cut out needs its own motion pass.
            if (!output && (hasHook(source.hooks, ShaderHook::Vertex) || hasHook(source.hooks, ShaderHook::Surface))) {
                text += detail::motionEntries;
                points.push_back({"motionVertexMain", gpu::Stage::Vertex});
                points.push_back({"motionMain", gpu::Stage::Fragment});
            }
        } else {
            points = {{"vsMain", gpu::Stage::Vertex}, {"fsMain", gpu::Stage::Fragment}};
            static const std::regex motion(R"(\bfloat3\s+motion\s*\()");
            if (std::regex_search(source.code, motion)) {
                text += "\n#line 1 \"motion-entries\"\n" + std::string(detail::rawMotionEntries);
                points.push_back({"motionVertexMain", gpu::Stage::Vertex});
                points.push_back({"motionMain", gpu::Stage::Fragment});
            }
        }
    }

    ++compilations;
    auto result = compiler.compile(text, file, points);
    std::vector<std::string> others;
    for (const auto* other : {fog, output})
        if (other) others.push_back(other->name);
    if (auto* error = std::get_if<Error>(&result))
        return formatCompileError(*error, file, source.name, others);

    Materials::Impl::Entry e;
    e.shader = std::get<gpu::CompiledShader>(std::move(result));
    e.generation = ++generation;
    e.requiredPoints = std::move(points);
    detail::describe(e, source);
    return e;
}
}  // namespace

Status Materials::Impl::build(const std::string& name, std::string_view code, const std::vector<std::string>& params, bool effect) {
    if (!compiler)
        return Error{ErrorCode::InvalidValue, "shader." + name, "baked materials cannot compile source"};
    std::string text = effect ? std::string(detail::effectPrelude)
                              : std::string(detail::lightTypes) + detail::prelude + detail::environment + detail::sceneTypes + detail::motionTypes + detail::lighting + detail::shaderLayout + detail::vertexPullHelpers;
    static constexpr char lanes[] = "xyzw";
    for (std::size_t i = 0; i < params.size(); ++i)
        text += "#define " + params[i] + " s.material." + lanes[i] + "\n";
    const std::string file = (name.empty() ? std::string("standard") : name) + ".slang";
    text += "#line 1 \"" + file + "\"\n";
    text += code;
    text += effect ? "\n#line 1 \"effect-entries\"\n" : "\n#line 1 \"material-entries\"\n";
    for (const auto& p : params)
        text += "#undef " + p + "\n";
    if (effect)
        text += detail::effectEntries;
    else {
        text += detail::sharedEntryHelpers;
        text += detail::entries;
        if (name.empty()) text += detail::motionEntries;
    }
    auto points = detail::materialPoints;
    if (effect)
        points = {{"effectVertex", gpu::Stage::Vertex}, {"effectFragment", gpu::Stage::Fragment}};
    else if (name.empty())
        points = detail::standardPoints;
    ++compilations;
    auto result = compiler->compile(text, file, points);
    if (auto* error = std::get_if<Error>(&result))
        return formatCompileError(*error, file, name);
    Entry e;
    e.shader = std::get<gpu::CompiledShader>(std::move(result));
    e.generation = ++generation;
    e.requiredPoints = std::move(points);
    e.sourceCode = std::string(code);
    e.legacyParams = params;
    (effect ? effects : entries)[name] = std::move(e);
    return {};
}

Status Materials::Impl::buildSource(const ShaderSource& source) {
    if (!compiler)
        return Error{ErrorCode::InvalidValue, "shader." + source.name, "baked materials cannot compile source"};
    if (source.mode == ShaderMode::Legacy)
        return build(source.name, source.code, source.params, false);
    if (source.mode == ShaderMode::Compute || source.mode == ShaderMode::Pass) {
        auto compiled = detail::compilePassOrCompute(*compiler, compilations, generation, source);
        if (auto* err = std::get_if<Error>(&compiled))
            return *err;
        entries[source.name] = std::get<Entry>(std::move(compiled));
        return {};
    }
    if (source.mode == ShaderMode::Hooks && hasHook(source.hooks, ShaderHook::Output)) {
        // Every material gets it compiled in; the standard one shows whether it is right.
        ShaderSource standard;
        standard.mode = ShaderMode::Hooks;
        auto compiled = compileDualLayer(*compiler, compilations, generation, standard, nullptr, &source);
        if (auto* err = std::get_if<Error>(&compiled))
            return *err;
        auto entry = std::get<Entry>(std::move(compiled));
        detail::describe(entry, source);
        entries[source.name] = std::move(entry);
        return {};
    }
    auto compiled = compileDualLayer(*compiler, compilations, generation, source);
    if (auto* err = std::get_if<Error>(&compiled))
        return *err;
    entries[source.name] = std::get<Entry>(std::move(compiled));
    return {};
}

Result<std::unique_ptr<Materials::Impl>> Materials::Impl::compileBuiltins(gpu::ShaderCompiler& compiler) {
    auto impl = std::make_unique<Impl>();
    impl->compiler = &compiler;
    compiler.setLibrary({{detail::sceneLibraryName, detail::sceneLibrary()}});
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
    if (auto error = detail::compileAtmosphereBuiltins(*impl))
        return *error;

    Materials::Impl* self = impl.get();
    impl->variantCompiler = [self](const Variant& names) -> Result<const Entry*> {
        const auto& [material, fog, output] = names;
        std::array<const Entry*, 3> parts{};
        std::array<std::uint64_t, 3> generations{};
        for (std::size_t i = 0; i < names.size(); ++i) {
            if (i && names[i].empty()) continue;
            const auto it = self->entries.find(names[i]);
            if (it == self->entries.end()) return Error{ErrorCode::MissingInput, "shader." + names[i], "shader not found"};
            parts[i] = &it->second;
            generations[i] = it->second.generation;
        }
        auto& slot = self->variants[names];
        if (slot.first == generations) return &slot.second;
        ShaderSource source, fogSource, outputSource;
        if (!material.empty()) source = detail::sourceOf(material, *parts[0]);
        source.name = (material.empty() ? "standard" : material) + (fog.empty() ? "" : "+" + fog) + (output.empty() ? "" : "+" + output);
        source.mode = ShaderMode::Hooks;
        if (parts[1]) fogSource = detail::sourceOf(fog, *parts[1]);
        if (parts[2]) outputSource = detail::sourceOf(output, *parts[2]);
        HANIYA_TRY(compiled, compileDualLayer(*self->compiler, self->compilations, self->generation, source,
                                              parts[1] ? &fogSource : nullptr, parts[2] ? &outputSource : nullptr));
        slot = {generations, std::move(compiled)};
        return &slot.second;
    };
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
    if (auto err = validateSource(source, path))
        return err;
    return impl_->buildSource(source);
}

Result<std::vector<std::uint8_t>> compileToBytes(gpu::ShaderCompiler& compiler, const ShaderSource& source) {
    if (!printableName(source.name))
        return Error{ErrorCode::InvalidValue, "shader", "a material needs a printable name without quotes or backslashes"};
    if (auto err = validateSource(source, "shader." + source.name))
        return *err;
    Materials::Impl impl;
    impl.compiler = &compiler;
    compiler.setLibrary({{detail::sceneLibraryName, detail::sceneLibrary()}});
    if (auto err = impl.buildSource(source))
        return *err;
    const auto& entry = impl.entries.begin()->second;
    std::vector<std::uint8_t> out;
    const auto number = [&](std::uint32_t v) { for (int i = 0; i < 4; ++i) out.push_back(std::uint8_t(v >> (8 * i))); };
    const auto text = [&](std::string_view s) {
        number(std::uint32_t(s.size()));
        out.insert(out.end(), s.begin(), s.end());
    };
    const auto names = [&](const std::vector<std::string>& all) {
        number(std::uint32_t(all.size()));
        for (const auto& name : all) text(name);
    };
    text("HNYM");
    number(4);  // Version of this layout.
    for (const auto v : {std::uint32_t(entry.mode), std::uint32_t(entry.hooks), entry.texturesOffset, entry.buffersOffset, entry.storageOffset, entry.extraBytes,
                         std::uint32_t(entry.readsColor), std::uint32_t(entry.readsDepth), std::uint32_t(entry.readsScene), std::uint32_t(entry.levels)})
        number(v);
    names(entry.legacyParams);
    number(std::uint32_t(entry.uniforms.size()));
    for (const auto& u : entry.uniforms) text(u.name), number(std::uint32_t(u.type)), number(u.offset);
    const auto textures = [&](const std::vector<render::ShaderTexture>& all) {
        number(std::uint32_t(all.size()));
        for (const auto& t : all) text(t.name), number(std::uint32_t(t.kind));
    };
    textures(entry.textures), names(entry.buffers), names(entry.attributes), textures(entry.storageTextures);
    number(std::uint32_t(entry.shader.entries.size()));
    for (std::size_t i = 0; i < entry.shader.entries.size(); ++i) {
        const auto& point = entry.shader.entries[i];
        text(entry.requiredPoints[i].name);
        text(point.name);
        number(std::uint32_t(point.stage));
        number(point.discards);
        number(std::uint32_t(point.spirv.size()));
        for (const auto word : point.spirv) number(word);
    }
    return out;
}
}
