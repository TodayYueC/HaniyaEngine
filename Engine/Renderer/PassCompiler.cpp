// Compiles ComputePass / fullscreen Pass Slang shaders and M2-C built-in IBL / Atmosphere shaders.
// Linked ONLY into haniya_material_compiler (never into player).
#include "PassCompiler.hpp"
#include "ShaderBindings.hpp"
#include "AtmosphereShaders.hpp"
#include "IblShaders.hpp"
#include "SceneLibrary.hpp"
#include "ShaderCommon.hpp"
#include "Shaders.hpp"
#include "SmoothingShaders.hpp"

#include <cctype>
#include <sstream>
#include <string_view>

namespace haniya::renderer::detail {
namespace {

constexpr const char* passPreludeCommon = R"(
[[vk::binding(0, 0)]] Texture2D textures[];
[[vk::binding(0, 0)]] TextureCube cubeTextures[];
[[vk::binding(0, 0)]] Texture2DArray arrayTextures[];
[[vk::binding(1, 0)]] SamplerState samplers[];
[[vk::binding(3, 0)]] RWTexture2D<float4> storageTextures[];

struct PassConstants {
    uint extraBuffer, extraOffset, sceneColor, sceneDepth;
    uint sampler, width, height, frame;
    float texelX, texelY, time, pad0;
    uint encode, view, pad2, pad3;
};
[[vk::push_constant]] ConstantBuffer<PassConstants> pc;

)";
constexpr const char* passHelpers = R"(
float2 passSize() { return float2(float(pc.width), float(pc.height)); }
float2 texel() { return float2(pc.texelX, pc.texelY); }
float passTime() { return pc.time; }
uint sceneColorSlot() { return pc.sceneColor; }
uint sceneDepthSlot() { return pc.sceneDepth; }

// The current pixel of a same-sized input is an exact copy; a scaled output samples by uv.
static float2 _haniyaPassPixel;
float4 source(float2 uv) {
    if (pc.sceneColor == 0xffffffffu) return float4(0.0, 0.0, 0.0, 0.0);
    if (all(uv == _haniyaPassPixel * float2(pc.texelX, pc.texelY))) {
        uint w, h;
        textures[NonUniformResourceIndex(pc.sceneColor)].GetDimensions(w, h);
        if (w == pc.width && h == pc.height)
            return textures[NonUniformResourceIndex(pc.sceneColor)].Load(int3(int2(_haniyaPassPixel), 0));
    }
    return textures[NonUniformResourceIndex(pc.sceneColor)].SampleLevel(samplers[NonUniformResourceIndex(pc.sampler)], uv, 0.0);
}
float sceneDepth(float2 uv) {
    if (pc.sceneDepth == 0xffffffffu) return 1.0;
    return textures[NonUniformResourceIndex(pc.sceneDepth)].SampleLevel(samplers[NonUniformResourceIndex(pc.sampler)], uv, 0.0).r;
}
)";

constexpr const char* passEntries = R"(
struct PassOut { float4 position : SV_Position; };
[shader("vertex")]
PassOut passVert(uint id : SV_VertexID) {
    float2 corner = float2((id << 1) & 2, id & 2);
    PassOut o;
    o.position = float4(corner * 2.0 - 1.0, 0.0, 1.0);
    return o;
}
)";

constexpr const char* colorEntry = R"([shader("fragment")]
float4 passFrag(PassOut i) : SV_Target {
    _haniyaPassPixel = i.position.xy;
    _haniyaBindPass();
    float4 c = effect(_haniyaPassPixel * float2(pc.texelX, pc.texelY));
    if ((pc.encode & 1u) != 0u)
        c.rgb = pow(max(c.rgb, float3(0.0, 0.0, 0.0)), float3(1.0 / 2.2, 1.0 / 2.2, 1.0 / 2.2));
    return c;
}
)";

constexpr const char* outputsEntry = R"([shader("fragment")]
_HaniyaTargets passFrag(PassOut i) {
    _haniyaPassPixel = i.position.xy;
    _haniyaBindPass();
    return _haniyaWiden(effect(_haniyaPassPixel * float2(pc.texelX, pc.texelY)));
}
)";

// Whether the code names the function in front of a parenthesis. A mention in a comment only costs an unused input.
bool calls(std::string_view code, std::string_view function) {
    const auto word = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; };
    for (auto at = code.find(function); at != code.npos; at = code.find(function, at + 1)) {
        const auto end = code.find_first_not_of(" \t\r\n", at + function.size());
        if ((at == 0 || !word(code[at - 1])) && end != code.npos && code[end] == '(') return true;
    }
    return false;
}

std::string emitPassBindings(const ShaderSource& src, const LayoutPlan& plan) {
    std::ostringstream out;
    out << uniformCode(plan);
    out << "static uint _haniyaExtraBuf = 0xffffffffu;\n";
    out << "static uint _haniyaExtraOff = 0u;\n";
    out << "void _haniyaBindPass() {\n";
    if (plan.extraBytes > 0) {
        out << "    uint eb = pc.extraBuffer;\n";
        out << "    uint eo = pc.extraOffset;\n";
        out << "    _haniyaExtraBuf = eb;\n";
        out << "    _haniyaExtraOff = eo;\n";
        out << uniformLoads(plan, "u");
    }
    out << "}\n";
    out << "void bindPass() { _haniyaBindPass(); }\n";

    out << bindingCode(src, plan, {"pc.extraBuffer", "pc.extraOffset"});
    return out.str();
}

}  // namespace

Result<Materials::Impl::Entry> compilePassOrCompute(gpu::ShaderCompiler& compiler, std::size_t& compilations,
                                                    std::uint64_t& generation, const ShaderSource& source) {
    const std::string file = source.name + ".slang";
    const LayoutPlan plan = planLayout(source);
    const char* bufDecl = source.mode == ShaderMode::Compute
                              ? "[[vk::binding(2, 0)]] RWByteAddressBuffer buffers[];\n"
                              : "[[vk::binding(2, 0)]] ByteAddressBuffer buffers[];\n";
    std::string text = "#define _HANIYA_PASS 1\n" + std::string(bufDecl) + passPreludeCommon + environment + passHelpers + emitPassBindings(source, plan) + outputCode(source);
    text += "#line 1 \"" + file + "\"\n";
    text += source.code;

    std::vector<gpu::EntryPoint> points;
    if (source.mode == ShaderMode::Compute) {
        points = {{"csMain", gpu::Stage::Compute}};
    } else {
        text += "\n#line 1 \"pass-entries\"\n";
        text += undefineBindings(source);
        text += passEntries;
        text += source.outputs.empty() ? std::string(colorEntry) : targetsCode(source) + outputsEntry;
        points = {{"passVert", gpu::Stage::Vertex}, {"passFrag", gpu::Stage::Fragment}};
    }

    ++compilations;
    auto result = compiler.compile(text, file, points);
    if (auto* err = std::get_if<Error>(&result)) {
        auto told = formatCompileError(*err, file, source.name);
        for (const char* name : {"worldPosition", "screenPosition", "cameraPosition", "standardLighting", "standardLight", "standardAmbient", "surfaceAt", "Surface",
                                 "lightCount", "lightAt", "LightSample", "sampleEnvironment", "sampleIrradiance", "applyFog"})
            if (err->message.find("undefined identifier '" + std::string(name) + "'") != std::string::npos)
                told.message += std::string("; add #include \"") + sceneLibraryName + "\"";
        return told;
    }

    Materials::Impl::Entry e;
    e.shader = std::get<gpu::CompiledShader>(std::move(result));
    e.generation = ++generation;
    e.requiredPoints = std::move(points);
    describe(e, source);
    const auto uses = [&](std::string_view function) {
        return calls(source.code, function) || std::ranges::any_of(e.shader.files, [&](const auto& f) { return calls(f.second, function); });
    };
    e.readsColor = uses("source") || uses("sceneColorSlot");
    e.readsDepth = uses("sceneDepth") || uses("sceneDepthSlot");
    e.readsScene = e.shader.files.contains(sceneLibraryName);
    return e;
}

Status compileAtmosphereBuiltins(Materials::Impl& impl) {
    auto ibl = impl.compiler->compile(std::string(defaultSkyEval) + iblCommon + iblShader, "ibl.slang", iblPoints);
    if (auto* err = std::get_if<Error>(&ibl))
        return Error{ErrorCode::Script, "shader.ibl", "engine shader failed: " + err->path + ": " + err->message};
    impl.ibl = std::get<gpu::CompiledShader>(std::move(ibl));

    auto atm = impl.compiler->compile(std::string(defaultSkyEval) + atmosphereShader, "atmosphere.slang", atmospherePoints);
    if (auto* err = std::get_if<Error>(&atm))
        return Error{ErrorCode::Script, "shader.atmosphere", "engine shader failed: " + err->path + ": " + err->message};
    impl.atmosphere = std::get<gpu::CompiledShader>(std::move(atm));
    auto smoothing = impl.compiler->compile(smoothingShader, "smoothing.slang", smoothingPoints);
    if (auto* err = std::get_if<Error>(&smoothing))
        return Error{ErrorCode::Script, "shader.smoothing", "engine shader failed: " + err->path + ": " + err->message};
    impl.smoothing = std::get<gpu::CompiledShader>(std::move(smoothing));

    Materials::Impl* self = &impl;
    impl.skyCubeCompiler = [self](const std::string& skyName) -> Result<const gpu::CompiledShader*> {
        const auto it = self->entries.find(skyName);
        if (it == self->entries.end())
            return Error{ErrorCode::MissingInput, "shader." + skyName, "sky shader not found"};
        if (auto cached = self->skyCubeVariants.find(skyName);
            cached != self->skyCubeVariants.end() && cached->second.first == it->second.generation)
            return &cached->second.second;
        const std::string file = skyName + ".slang";
        const std::string text = std::string(lightTypes) + customSkyCubePrelude + envContextHelpers + iblCommon +
                                 sceneShaderCode(sourceOf(skyName, it->second), "_haniyaSky", "buffers[pc.frame].Load(skyInputsAt)", false) + customSkyCubeEntry;
        ++self->compilations;
        const std::vector<gpu::EntryPoint> pts{{"envCustomSkyMain", gpu::Stage::Compute}};
        auto res = self->compiler->compile(text, file, pts);
        if (auto* err = std::get_if<Error>(&res))
            return formatCompileError(*err, file, skyName);
        auto& slot = self->skyCubeVariants[skyName];
        slot = {it->second.generation, std::get<gpu::CompiledShader>(std::move(res))};
        return &slot.second;
    };
    return {};
}

}  // namespace haniya::renderer::detail
