#pragma once
// Helpers for compiling dual-layer Slang shaders from JSON ops, script requests, and project shader folders.
#include <haniya/renderer/Renderer.hpp>
#include <haniya/runtime/Project.hpp>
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
    if (!in) throw std::runtime_error("cannot read " + file.string());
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
        const auto full = root / std::filesystem::path(rel);
        if (!insideProjectRoot(root, full))
            throw std::invalid_argument("shader path escapes project root: " + rel);
        src.code = readFileText(full);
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
    for (const auto& entry : std::filesystem::directory_iterator(manifest.root / manifest.shadersDir, ec))
        if (entry.is_regular_file(ec) && entry.path().extension() == ".slang") files.push_back(entry.path());
    std::sort(files.begin(), files.end());
    return files;
}

// Beside a .slang file, <name>.shader.json says what it is and what it takes.
inline world::Status compileProjectShader(const runtime::ProjectManifest& manifest, const std::filesystem::path& file, renderer::Materials& materials) {
    renderer::ShaderSource src;
    src.name = file.stem().string();
    const auto sidecar = file.parent_path() / (src.name + ".shader.json");
    std::error_code ec;
    const bool described = std::filesystem::is_regular_file(sidecar, ec);
    for (const auto& path : described ? std::vector{file, sidecar} : std::vector{file})
        if (!insideProjectRoot(manifest.root, path)) return base::Error{base::ErrorCode::OutsideRoot, path.string(), "shader escapes project root"};
    src.code = readFileText(file);
    if (described) {
        try {
            applyShaderMeta(nlohmann::json::parse(readFileText(sidecar)), src);
        } catch (const std::exception& e) {
            return base::Error{base::ErrorCode::InvalidValue, sidecar.string(), e.what()};
        }
    }
    auto error = materials.compile(src);
    if (!error) return {};
    // "line 3:7: text" of this file reads like every other place: "Shaders/paint.slang:3:7: text".
    error->path = std::filesystem::relative(file, manifest.root).generic_string();
    const auto end = error->message.starts_with("line ") ? error->message.find(": ") : std::string::npos;
    if (end != std::string::npos) {
        error->path += ":" + error->message.substr(5, end - 5);
        error->message.erase(0, end + 2);
    }
    return error;
}

inline world::Status loadProjectShaders(const runtime::ProjectManifest& manifest, renderer::Materials& materials) {
    for (const auto& file : projectShaders(manifest))
        if (auto err = compileProjectShader(manifest, file, materials)) return err;
    return {};
}

}  // namespace haniya::v2shaders
