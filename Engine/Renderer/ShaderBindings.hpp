#pragma once
// The Slang code through which a shader reaches the inputs it declares.
#include "PassCompiler.hpp"

namespace haniya::renderer::detail {
// Where the words of the inputs begin: the buffer and the offset within it, as expressions.
struct BindingRoot {
    const char* buffer;
    const char* offset;
    bool material = false;  // Also overloads that take the material's index, for Raw shaders.
    bool derivatives = false;  // sample_ picks the mip from the neighbouring pixels, which compute shaders cannot.
};
// struct Uniforms and `u`, without the function that fills it.
std::string uniformCode(const LayoutPlan& plan);
// `target.name = <load>;` for each uniform, reading at eb + eo.
std::string uniformLoads(const LayoutPlan& plan, const char* target);
// sample_, sampleLevel_, load_, extent_, texture_, sampler_, buffer_ and storage_ for each input.
std::string bindingCode(const ShaderSource& source, const LayoutPlan& plan, const BindingRoot& root);
// struct Outputs, each field with its target.
std::string outputCode(const ShaderSource& source);
// struct _HaniyaTargets and the function that fills it from Outputs, widened so that a target with more channels than
// the shader writes gets 0, 0, 0, 1 in them.
std::string targetsCode(const ShaderSource& source);
// The code of a shader that is compiled together with others, such as fog with each material: in a namespace, with its
// own `u` and inputs. _haniyaBind() there finds them in the buffer whose index `slot` is.
std::string sceneShaderCode(const ShaderSource& source, const char* space, const char* slot, bool derivatives);
// Takes the macros away again, so that they cannot reach the engine's code that follows.
std::string undefineBindings(const ShaderSource& source);
}
