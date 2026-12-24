#pragma once
#include <haniya/gpu/Shaders.hpp>

namespace haniya::gpu::detail {
// A compiled shader as bytes for a ShaderCache, with the names of its files but not their texts.
std::string encode(const CompiledShader&);
CompiledShader decode(std::string_view bytes);  // Of what encode gave.
}
