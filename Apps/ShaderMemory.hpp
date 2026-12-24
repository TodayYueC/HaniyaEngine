#pragma once
#include <haniya/gpu/Shaders.hpp>
#include <haniya/runtime/Project.hpp>

namespace haniya {
// Shaders of a project that is being written come from the build cache when they, what they include and the engine
// are as they were. Only looking for them there takes a moment; compiling them takes about a second each.
void rememberShaders(gpu::ShaderCompiler&, const runtime::ProjectManifest&);
}
