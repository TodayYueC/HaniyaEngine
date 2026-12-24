#include "ShaderMemory.hpp"
#include <haniya/cook/Remembered.hpp>
#include <iostream>

namespace haniya {
void rememberShaders(gpu::ShaderCompiler& compiler, const runtime::ProjectManifest& manifest) {
    const auto warn = [](const base::Error& error) { std::cerr << "shaders are compiled anew every time: " << error.path << ": " << error.message << "\n"; };
    auto opened = cook::Remembered::open(manifest);
    if (auto* error = std::get_if<base::Error>(&opened)) return warn(*error);
    const auto memory = std::get<0>(std::move(opened));
    compiler.setCache({[memory](const std::string& recipe, const gpu::ShaderCache::Digest& digest) { return memory->find(recipe, digest); },
                       [memory, warn](const std::string& recipe, const std::map<std::string, std::string>& files, std::string_view bytes) {
                           if (auto error = memory->keep(recipe, files, bytes)) warn(*error);
                       }});
}
}
