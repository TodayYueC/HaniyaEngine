#include "Materials.hpp"

#include <fstream>
#include <filesystem>
#include <iostream>
#include <stdexcept>

using namespace haniya;

namespace {
template<class T> T value(base::Result<T> result) {
    if (auto* error = std::get_if<base::Error>(&result))
        throw std::runtime_error(error->path + ": " + error->message);
    return std::get<T>(std::move(result));
}

void writeModule(std::ostream& out, const char* target, const gpu::CompiledShader& module) {
    // Names and stages have already been checked against the fixed built-in manifest.
    for (const auto& entry : module.entries) {
        out << "{\n    static constexpr std::uint32_t words[] = {";
        std::size_t column = 0;
        for (auto word : entry.spirv) {
            if (column++ % 12 == 0)
                out << "\n        ";
            out << word << "u,";
        }
        out << "\n    };\n    " << target << ".entries.push_back({\"" << entry.name << "\", gpu::Stage::"
            << (entry.stage == gpu::Stage::Vertex ? "Vertex" : entry.stage == gpu::Stage::Fragment ? "Fragment" : "Compute")
            << ", std::vector<std::uint32_t>(std::begin(words), std::end(words)), "
            << (entry.discards ? "true" : "false") << "});\n}\n";
    }
}
}

int main(int argc, char** argv) try {
    if (argc < 2 || argc > 3)
        throw std::runtime_error("usage: BakeShaders <output.inc> [material.slang]");
    auto compiler = value(gpu::ShaderCompiler::create());
    auto shaders = value(renderer::Materials::Impl::compileBuiltins(*compiler));
    std::string name;
    if (argc == 3) {
        name = std::filesystem::path(argv[2]).stem().string();
        if (name.empty() || name.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_") != std::string::npos)
            throw std::runtime_error("material filename must be an ASCII identifier");
        std::ifstream in(argv[2], std::ios::binary);
        if (!in) throw std::runtime_error("cannot read material");
        const std::string source(std::istreambuf_iterator<char>{in}, {});
        if (auto error = shaders->build(name, source, {}))
            throw std::runtime_error(error->path + ": " + error->message);
    }
    if (auto error = shaders->validate())
        throw std::runtime_error(error->path + ": " + error->message);

    std::ofstream out;
    out.exceptions(std::ios::badbit | std::ios::failbit);
    out.open(argv[1], std::ios::binary);
    writeModule(out, "standard.shader", shaders->entries.at("").shader);
    writeModule(out, "impl->cull", shaders->cull);
    writeModule(out, "impl->clusters", shaders->clusters);
    writeModule(out, "impl->ibl", shaders->ibl);
    writeModule(out, "impl->atmosphere", shaders->atmosphere);
    writeModule(out, "impl->smoothing", shaders->smoothing);
    if (!name.empty()) {
        out << "{ auto& custom = impl->entries[\"" << name << "\"]; custom.generation = ++impl->generation;\n";
        writeModule(out, "custom.shader", shaders->entries.at(name).shader);
        out << "}\n";
    }
    out.close();
    return 0;
} catch (const std::exception& e) {
    std::cerr << "BakeShaders: " << e.what() << '\n';
    return 1;
}
