// Compiles ComputePass / fullscreen Pass Slang shaders and M2-C built-in IBL / Atmosphere shaders.
// Linked ONLY into haniya_material_compiler (never into player).
#include "PassCompiler.hpp"
#include "AtmosphereShaders.hpp"
#include "IblShaders.hpp"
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
    uint encode, pad1, pad2, pad3;
};
[[vk::push_constant]] ConstantBuffer<PassConstants> pc;

struct EnvGpu {
    uint4 iblSlots;
    float4 iblFog0;
    float4 fog1;
    float4 fogColor;
    float4 fogSunDir;
    float4 fogSunColor;
    float4 cameraExtra;
};

float linearizeDepth(float d) {
    EnvGpu e = buffers[pc.frame].Load<EnvGpu>(48);
    float n = e.fogSunDir.w;
    float f = e.fogSunColor.w;
    if (e.cameraExtra.x > 0.5)
        return n + d * (f - n);
    return (n * f) / max(f - d * (f - n), 1e-6);
}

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
[shader("fragment")]
float4 passFrag(PassOut i) : SV_Target {
    _haniyaPassPixel = i.position.xy;
    _haniyaBindPass();
    float4 c = effect(_haniyaPassPixel * float2(pc.texelX, pc.texelY));
    if ((pc.encode & 1u) != 0u)
        c.rgb = pow(max(c.rgb, float3(0.0, 0.0, 0.0)), float3(1.0 / 2.2, 1.0 / 2.2, 1.0 / 2.2));
    return c;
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
    out << "struct Uniforms {\n";
    if (plan.uniforms.empty()) {
        out << "    uint _empty;\n";
    } else {
        for (const auto& u : plan.uniforms)
            out << "    " << slangType(u.type) << " " << u.name << ";\n";
    }
    out << "};\n";
    out << "static Uniforms u;\n";
    out << "static uint _haniyaExtraBuf = 0xffffffffu;\n";
    out << "static uint _haniyaExtraOff = 0u;\n";
    out << "void _haniyaBindPass() {\n";
    if (plan.extraBytes > 0) {
        out << "    uint eb = pc.extraBuffer;\n";
        out << "    uint eo = pc.extraOffset;\n";
        out << "    _haniyaExtraBuf = eb;\n";
        out << "    _haniyaExtraOff = eo;\n";
        for (const auto& u : plan.uniforms)
            out << "    u." << u.name << " = " << loadUniformExpr(u.type, u.offset) << ";\n";
    }
    out << "}\n";
    out << "void bindPass() { _haniyaBindPass(); }\n";

    for (std::size_t i = 0; i < src.textures.size(); ++i) {
        const auto& t = src.textures[i];
        const auto off = plan.texturesOffset + static_cast<std::uint32_t>(i) * 8u;
        out << "uint texSlot_" << t << "() { return buffers[NonUniformResourceIndex(pc.extraBuffer)].Load(pc.extraOffset + " << off << "u); }\n";
        out << "float4 sample_" << t << "(float2 uv) {\n"
            << "    uint2 ts = buffers[NonUniformResourceIndex(pc.extraBuffer)].Load2(pc.extraOffset + " << off << "u);\n"
            << "    return textures[NonUniformResourceIndex(ts.x)].SampleLevel(samplers[NonUniformResourceIndex(ts.y)], uv, 0.0);\n}\n";
        out << "float4 sampleLevel_" << t << "(float2 uv, float lod) {\n"
            << "    uint2 ts = buffers[NonUniformResourceIndex(pc.extraBuffer)].Load2(pc.extraOffset + " << off << "u);\n"
            << "    return textures[NonUniformResourceIndex(ts.x)].SampleLevel(samplers[NonUniformResourceIndex(ts.y)], uv, lod);\n}\n";
    }
    for (std::size_t i = 0; i < src.buffers.size(); ++i) {
        const auto& b = src.buffers[i];
        const auto off = plan.buffersOffset + static_cast<std::uint32_t>(i) * 4u;
        out << "uint bufferSlot_" << b << "() { return buffers[NonUniformResourceIndex(pc.extraBuffer)].Load(pc.extraOffset + " << off << "u); }\n";
        out << "#define buffer_" << b << " buffers[NonUniformResourceIndex(bufferSlot_" << b << "())]\n";
    }
    for (std::size_t i = 0; i < src.storageTextures.size(); ++i) {
        const auto& st = src.storageTextures[i];
        const auto off = plan.storageOffset + static_cast<std::uint32_t>(i) * 4u;
        out << "uint storageSlot_" << st << "() { return buffers[NonUniformResourceIndex(pc.extraBuffer)].Load(pc.extraOffset + " << off << "u); }\n";
        out << "#define storage_" << st << " storageTextures[NonUniformResourceIndex(storageSlot_" << st << "())]\n";
    }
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
    std::string text = std::string(bufDecl) + passPreludeCommon + emitPassBindings(source, plan);
    text += "#line 1 \"" + file + "\"\n";
    text += source.code;

    std::vector<gpu::EntryPoint> points;
    if (source.mode == ShaderMode::Compute) {
        points = {{"csMain", gpu::Stage::Compute}};
    } else {
        text += "\n#line 1 \"pass-entries\"\n";
        for (const auto& b : source.buffers)
            text += "#undef buffer_" + b + "\n";
        for (const auto& st : source.storageTextures)
            text += "#undef storage_" + st + "\n";
        text += passEntries;
        points = {{"passVert", gpu::Stage::Vertex}, {"passFrag", gpu::Stage::Fragment}};
    }

    ++compilations;
    auto result = compiler.compile(text, file, points);
    if (auto* err = std::get_if<Error>(&result))
        return formatCompileError(*err, file, source.name);

    Materials::Impl::Entry e;
    e.shader = std::get<gpu::CompiledShader>(std::move(result));
    e.generation = ++generation;
    e.mode = source.mode;
    e.hooks = ShaderHook::None;
    e.requiredPoints = std::move(points);
    e.uniforms = plan.uniforms;
    e.textures = source.textures;
    e.buffers = source.buffers;
    e.storageTextures = source.storageTextures;
    e.texturesOffset = plan.texturesOffset;
    e.buffersOffset = plan.buffersOffset;
    e.storageOffset = plan.storageOffset;
    e.extraBytes = plan.extraBytes;
    e.sourceCode = source.code;
    e.readsColor = calls(source.code, "source") || calls(source.code, "sceneColorSlot");
    e.readsDepth = calls(source.code, "sceneDepth") || calls(source.code, "sceneDepthSlot");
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
        std::string text = std::string(lightTypes) + customSkyCubePrelude + envContextHelpers + iblCommon;
        text += "#line 1 \"" + file + "\"\n";
        text += it->second.sourceCode;
        text += "\n#line 1 \"sky-cube-entry\"\n";
        text += customSkyCubeEntry;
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
