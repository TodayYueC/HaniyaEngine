#pragma once
#include <string>
#include <utility>
#include <vector>

namespace haniya::renderer {
// What the engine gives to the shaders of a project, taken from the code they are compiled with: each declaration as it is
// written there, with the comment above it. Part of haniya_material_compiler.
struct ShaderReference {
    using Declarations = std::vector<std::pair<std::string, std::string>>;  // Name and Slang; an overloaded function comes once for each.
    Declarations types;
    Declarations materials;  // Functions of hooks and raw shaders.
    Declarations raw;        // Of raw shaders only.
    Declarations output;     // Of the output hook only.
    Declarations passes;     // Of pass and compute shaders.
    Declarations scene;      // Of pass and compute shaders with #include "haniya/scene.slang".
};
ShaderReference shaderReference();
}
