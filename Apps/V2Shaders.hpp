#pragma once
// Helpers for compiling dual-layer Slang shaders from JSON ops, script requests, and project shader folders.
#include <haniya/base/Paths.hpp>
#include <haniya/renderer/Renderer.hpp>
#include <haniya/gpu/Shaders.hpp>
#include <haniya/runtime/Session.hpp>
#include <haniya/script/Types.hpp>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace haniya::v2shaders {

inline bool insideProjectRoot(const std::filesystem::path& root, const std::filesystem::path& target) {
    std::error_code ec;
    const auto cr = std::filesystem::weakly_canonical(root, ec);
    const auto ct = std::filesystem::weakly_canonical(target, ec);
    if (ec) return false;
    auto ri = cr.begin(), ti = ct.begin();
    for (; ri != cr.end(); ++ri, ++ti) {
        if (ti == ct.end() || *ri != *ti) return false;
    }
    return true;
}

inline std::string readFileText(const std::filesystem::path& file) {
    std::ifstream in(file, std::ios::binary);
    if (!in) throw std::runtime_error("cannot read " + base::pathText(file));
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

inline render::UniformType parseUniformType(std::string_view s) {
    using U = render::UniformType;
    if (s == "float") return U::Float;
    if (s == "vec2") return U::Vec2;
    if (s == "vec3") return U::Vec3;
    if (s == "vec4") return U::Vec4;
    if (s == "int") return U::Int;
    if (s == "ivec2") return U::IVec2;
    if (s == "ivec4") return U::IVec4;
    if (s == "uint") return U::Uint;
    if (s == "uvec2") return U::UVec2;
    if (s == "uvec4") return U::UVec4;
    if (s == "bool") return U::Bool;
    if (s == "mat3") return U::Mat3;
    if (s == "mat4") return U::Mat4;
    throw std::invalid_argument("unknown uniform type '" + std::string(s) + "'");
}

inline renderer::ShaderMode parseShaderMode(std::string_view s) {
    if (s == "legacy") return renderer::ShaderMode::Legacy;
    if (s == "hooks") return renderer::ShaderMode::Hooks;
    if (s == "raw") return renderer::ShaderMode::Raw;
    if (s == "compute") return renderer::ShaderMode::Compute;
    if (s == "pass") return renderer::ShaderMode::Pass;
    throw std::invalid_argument("unknown shader mode '" + std::string(s) + "'");
}

inline renderer::ShaderHook parseShaderHooks(const nlohmann::json& arr) {
    if (!arr.is_array()) throw std::invalid_argument("shader.hooks must be an array");
    renderer::ShaderHook h = renderer::ShaderHook::None;
    for (const auto& item : arr) {
        const auto s = item.get<std::string>();
        if (s == "vertex") h |= renderer::ShaderHook::Vertex;
        else if (s == "surface") h |= renderer::ShaderHook::Surface;
        else if (s == "light") h |= renderer::ShaderHook::Light;
        else if (s == "ambient") h |= renderer::ShaderHook::Ambient;
        else if (s == "sky") h |= renderer::ShaderHook::Sky;
        else if (s == "fog") h |= renderer::ShaderHook::Fog;
        else throw std::invalid_argument("unknown shader hook '" + s + "'");
    }
    return h;
}

inline renderer::ShaderSource requestToShaderSource(const script::ShaderCompileRequest& req) {
    renderer::ShaderSource src;
    src.name = req.name;
    src.code = req.code;
    src.params = req.params;
    src.mode = req.mode == 1 ? renderer::ShaderMode::Hooks
             : req.mode == 2 ? renderer::ShaderMode::Raw
             : req.mode == 3 ? renderer::ShaderMode::Compute
             : req.mode == 4 ? renderer::ShaderMode::Pass
                             : renderer::ShaderMode::Legacy;
    src.hooks = static_cast<renderer::ShaderHook>(req.hooks);
    for (const auto& u : req.uniforms) src.uniforms.push_back({u.name, u.type});
    src.textures = req.textures;
    src.buffers = req.buffers;
    src.attributes = req.attributes;
    src.storageTextures = req.storageTextures;
    return src;
}

inline void applyShaderMeta(const nlohmann::json& meta, renderer::ShaderSource& src) {
    if (meta.contains("params")) src.params = meta.at("params").get<std::vector<std::string>>();
    if (meta.contains("hooks")) src.hooks = parseShaderHooks(meta.at("hooks"));
    if (meta.contains("mode")) {
        src.mode = parseShaderMode(meta.at("mode").get<std::string>());
    } else if (src.hooks != renderer::ShaderHook::None) {
        src.mode = renderer::ShaderMode::Hooks;
    }
    if (meta.contains("uniforms")) {
        const auto& uo = meta.at("uniforms");
        if (!uo.is_object()) throw std::invalid_argument("shader.uniforms must be an object");
        for (const auto& [k, v] : uo.items())
            src.uniforms.push_back({k, parseUniformType(v.get<std::string>())});
    }
    if (meta.contains("textures")) src.textures = meta.at("textures").get<std::vector<std::string>>();
    if (meta.contains("buffers")) src.buffers = meta.at("buffers").get<std::vector<std::string>>();
    if (meta.contains("attributes")) src.attributes = meta.at("attributes").get<std::vector<std::string>>();
    if (meta.contains("storageTextures")) src.storageTextures = meta.at("storageTextures").get<std::vector<std::string>>();
}

inline renderer::ShaderSource jsonToShaderSource(const nlohmann::json& op, const std::filesystem::path& root) {
    renderer::ShaderSource src;
    src.name = op.at("name").get<std::string>();
    if (op.contains("code")) {
        src.code = op.at("code").get<std::string>();
    } else if (op.contains("path")) {
        const auto rel = op.at("path").get<std::string>();
        if (!runtime::isCleanRelativePath(rel))
            throw std::invalid_argument("shader path escapes project root: " + rel);
        const auto full = root / base::pathOf(rel);
        if (!insideProjectRoot(root, full))
            throw std::invalid_argument("shader path escapes project root: " + rel);
        src.code = readFileText(full);
        // What the file beside it says holds here too, unless the operation says otherwise.
        const auto beside = std::filesystem::path(full).replace_extension(".shader.json");
        std::error_code ec;
        if (std::filesystem::is_regular_file(beside, ec) && !op.contains("mode") && !op.contains("hooks"))
            applyShaderMeta(nlohmann::json::parse(readFileText(beside)), src);
    } else {
        throw std::invalid_argument("shader op requires 'code' or 'path'");
    }
    applyShaderMeta(op, src);
    return src;
}

// The .slang files whose names the project's materials and passes use.
inline std::vector<std::filesystem::path> projectShaders(const runtime::ProjectManifest& manifest) {
    std::vector<std::filesystem::path> files;
    std::error_code ec;
    for (const auto& entry : std::filesystem::directory_iterator(manifest.root / base::pathOf(manifest.shadersDir), ec))
        if (entry.is_regular_file(ec) && entry.path().extension() == ".slang") files.push_back(entry.path());
    std::sort(files.begin(), files.end());
    return files;
}

// A file by its path below the project root.
using FileText = std::function<base::Result<std::string>(const std::string& path)>;

inline FileText projectFiles(const runtime::ProjectManifest& manifest) {
    return [root = manifest.root](const std::string& path) -> base::Result<std::string> {
        auto bytes = runtime::readProjectFile(root, path, {});
        if (auto* error = std::get_if<base::Error>(&bytes)) return *error;
        const auto& data = std::get<0>(bytes);
        return std::string(data.begin(), data.end());
    };
}
// #include "noise.slang" is that file in the shader folder.
inline gpu::ShaderFiles includes(const std::string& folder, FileText files) {
    return [folder, files = std::move(files)](std::string_view path) { return files(folder + "/" + std::string(path)); };
}

// Beside a .slang file, <name>.shader.json says what it is and what it takes.
inline base::Result<renderer::ShaderSource> projectShader(const std::string& file, const FileText& files) {
    renderer::ShaderSource src;
    src.name = base::pathText(base::pathOf(file).stem());
    auto code = files(file);
    if (auto* error = std::get_if<base::Error>(&code)) return *error;
    src.code = std::get<std::string>(std::move(code));
    const auto sidecar = file.substr(0, file.size() - 6) + ".shader.json";
    const auto meta = files(sidecar);
    if (auto* error = std::get_if<base::Error>(&meta)) {
        if (error->code == base::ErrorCode::MissingInput) return src;
        return *error;
    }
    try {
        applyShaderMeta(nlohmann::json::parse(std::get<std::string>(meta)), src);
    } catch (const std::exception& e) {
        return base::Error{base::ErrorCode::InvalidValue, sidecar, e.what()};
    }
    return src;
}
// "line 3:7: text" of this file reads like every other place: "Shaders/paint.slang:3:7: text". So does
// "noise.slang:3:7: text" of a file it includes.
inline base::Error placed(base::Error error, const std::string& file) {
    error.path = file;
    const auto end = error.message.find(": ");
    if (end == std::string::npos) return error;
    const auto place = error.message.substr(0, end);
    if (place.starts_with("line ")) error.path += ":" + place.substr(5);
    else if (place.find(".slang:") != place.npos) error.path = file.substr(0, file.rfind('/') + 1) + place;
    else return error;
    error.message.erase(0, end + 2);
    return error;
}

inline world::Status compileProjectShader(const runtime::ProjectManifest& manifest, const std::filesystem::path& path, renderer::Materials& materials) {
    const auto file = base::pathText(std::filesystem::relative(path, manifest.root));
    const auto source = projectShader(file, projectFiles(manifest));
    if (auto* error = std::get_if<base::Error>(&source)) return *error;
    auto error = materials.compile(std::get<renderer::ShaderSource>(source));
    if (!error) return {};
    std::error_code ec;
    if (const auto beside = std::filesystem::path(path).replace_extension(".shader.json"); !std::filesystem::exists(beside, ec))
        error->message += "\nThere is no " + base::pathText(beside.filename()) + " beside it, which says what kind of shader this is, such as {\"mode\": \"hooks\", \"hooks\": [\"surface\"]}";
    return placed(std::move(*error), file);
}

inline world::Status loadProjectShaders(const runtime::ProjectManifest& manifest, renderer::Materials& materials) {
    for (const auto& file : projectShaders(manifest))
        if (auto err = compileProjectShader(manifest, file, materials)) return err;
    return {};
}

}  // namespace haniya::v2shaders
