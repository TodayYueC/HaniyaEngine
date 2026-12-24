#include <haniya/renderer/ShaderReference.hpp>

#include "PassPrelude.hpp"
#include "SceneLibrary.hpp"
#include "ShaderCommon.hpp"
#include "ShaderHookEntries.hpp"
#include "ShaderHooks.hpp"
#include "ShaderLayout.hpp"
#include "ShaderLighting.hpp"
#include "Shaders.hpp"

#include <initializer_list>
#include <regex>
#include <stdexcept>
#include <string_view>

namespace haniya::renderer {
namespace {
// The comment lines that end where `at`, the start of a line, begins.
std::size_t commentAbove(std::string_view code, std::size_t at) {
    while (at > 1) {
        const auto end = code.rfind('\n', at - 2);
        const auto line = end == code.npos ? 0 : end + 1;
        if (!code.substr(line, at - line).starts_with("//")) break;
        at = line;
    }
    return at;
}

// Adds each declaration of these names outside of braces. One that is missing has been renamed without this list.
void take(ShaderReference::Declarations& out, const std::string& code, std::initializer_list<const char*> names) {
    for (const auto* name : names) {
        const std::regex declared("(^|\n)((struct " + std::string(name) + " \\{)|[a-zA-Z]\\w* " + name + "\\([^)]*\\))");
        bool found = false;
        for (std::sregex_iterator it(code.begin(), code.end(), declared), last; it != last; ++it, found = true) {
            const auto start = std::size_t(it->position(2)), from = commentAbove(code, start);
            const auto end = (*it)[3].matched ? code.find('}', start) + 1 : start + std::size_t(it->length(2));
            out.emplace_back(name, code.substr(from, end - from) + ";");
        }
        if (!found) throw std::logic_error(std::string("no declaration of ") + name + " in the shader code of the engine");
    }
}
}  // namespace

ShaderReference shaderReference() {
    using namespace detail;
    ShaderReference out;
    const std::string light = lighting;
    const auto lit = {"standardLighting", "standardLight", "standardAmbient", "lightCount", "lightAt", "sampleEnvironment", "sampleIrradiance", "applyFog", "surfaceAt"};
    take(out.types, sceneTypes, {"Surface"});
    take(out.types, hookPrelude, {"VertexInput", "DrawContext", "SurfaceContext", "LightContext", "AmbientContext"});
    take(out.types, light, {"LightSample"});
    take(out.types, envContextHelpers, {"EnvContext"});
    take(out.types, prelude, {"VertexData", "InstanceData"});
    take(out.materials, light, lit);
    take(out.materials, hookPrelude, {"standardLight", "standardAmbient", "sampleEnvironment", "sampleIrradiance"});
    take(out.materials, envContextHelpers, {"makeEnvContext"});
    take(out.materials, environment, {"linearizeDepth"});
    take(out.materials, sharedEntryHelpers, {"bentNormal"});
    take(out.raw, vertexPullHelpers, {"project", "instanceAt", "vertexAt"});
    take(out.raw, hookPrelude, {"materialOf"});
    take(out.output, outputHelpers, {"shadedColor"});
    take(out.passes, passHelpers, {"passSize", "texel", "passTime", "source", "sceneDepth"});
    take(out.passes, environment, {"linearizeDepth"});
    take(out.scene, sceneLibrary(), {"worldPosition", "screenPosition", "cameraPosition"});
    take(out.scene, light, lit);
    return out;
}
}  // namespace haniya::renderer
