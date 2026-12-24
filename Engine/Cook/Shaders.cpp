// The shaders of a project: each file by itself in every build, and all they are drawn with for a release.
#include "Internal.hpp"
#include <haniya/base/Paths.hpp>
#include <algorithm>

namespace haniya::cook {
namespace fs = std::filesystem;
namespace {
// Files below the shader folder are found as Slang includes; only those at its top are materials.
std::vector<std::string> shaderFiles(const Opened& project) {
    std::error_code ec;
    std::vector<std::string> out;
    for (const auto& entry : fs::directory_iterator(project.manifest.root / base::pathOf(project.manifest.shadersDir), ec))
        if (entry.is_regular_file(ec) && entry.path().extension() == ".slang") out.push_back(project.manifest.shadersDir + "/" + base::pathText(entry.path().filename()));
    std::sort(out.begin(), out.end());
    return out;
}
constexpr const char* noCompiler = "this program has no shader compiler; the haniya command of the Vulkan tools has one";
}  // namespace

std::vector<Node> shaderNodes(const Opened& project, const std::optional<ShaderTool>& tool, std::vector<std::string>& unbuilt) {
    std::vector<Node> out;
    for (const auto& file : shaderFiles(project)) {
        if (!tool) {
            unbuilt.push_back(file + ": " + noCompiler);
            continue;
        }
        auto& node = out.emplace_back(Node{"shader:" + base::pathText(base::pathOf(file).stem()), "shader", "slang", tool->version});
        node.place = file;
        node.params = {{"file", file}};
        node.run = [&tool, file](Context& context) { return tool->compile(context, file); };
    }
    return out;
}

Result<std::optional<Bytes>> shaderLibrary(const Opened& project, const Hosting& hosting, const std::vector<script::ShaderCompileRequest>& asked, Builder& builder, Sources& sources,
                                           const KnownNodes& before, std::size_t& programs) {
    const auto files = shaderFiles(project);
    if (files.empty() && asked.empty()) return std::optional<Bytes>{};
    if (!hosting.shaders) return Error{ErrorCode::Unsupported, files.empty() ? "shader." + asked[0].name : files[0], noCompiler};
    auto made = hosting.shaders->library(files, asked, [&](std::string_view path) { return sources.read(std::string(path)).bytes; });
    if (auto* error = std::get_if<Error>(&made)) return *error;
    auto& library = std::get<0>(made);
    if (auto error = builder.run(std::move(library.nodes), before)) return *error;
    if (auto error = builder.firstError()) return *error;
    std::vector<std::shared_ptr<const Bytes>> parts;
    for (const auto& id : library.parts) {
        auto product = builder.product(id);
        if (auto* error = std::get_if<Error>(&product)) return *error;
        parts.push_back(std::get<0>(std::move(product)));
    }
    programs = parts.size();
    auto bytes = library.join(parts);
    if (auto* error = std::get_if<Error>(&bytes)) return *error;
    return std::optional(std::get<Bytes>(std::move(bytes)));
}
}
