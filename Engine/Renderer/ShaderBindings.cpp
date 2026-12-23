#include "ShaderBindings.hpp"

#include <haniya/render/Names.hpp>
#include <sstream>

namespace haniya::renderer::detail {
namespace {
using render::TextureKind;

struct KindCode {
    TextureKind kind;
    const char* type;    // What it is in the shader.
    const char* array;   // The table with all textures, seen as this type.
    const char* where;   // Coordinate for sampling; null where filtering is impossible.
    const char* slope;   // Of explicit derivatives.
    const char* texel;   // Coordinate for loading, without the mip; null for a cube.
    const char* size;
};
constexpr KindCode kinds[]{
    {TextureKind::Flat, "Texture2D<float4>", "textures", "float2", "float2", "int2", "uint2"},
    {TextureKind::Array, "Texture2DArray<float4>", "_haniyaArrays", "float3", "float2", "int3", "uint3"},
    {TextureKind::Cube, "TextureCube<float4>", "_haniyaCubes", "float3", "float3", nullptr, "uint2"},
    {TextureKind::Volume, "Texture3D<float4>", "_haniyaVolumes", "float3", "float3", "int3", "uint3"},
    {TextureKind::UintFlat, "Texture2D<uint4>", "_haniyaUints", nullptr, nullptr, "int2", "uint2"},
    {TextureKind::IntFlat, "Texture2D<int4>", "_haniyaInts", nullptr, nullptr, "int2", "uint2"},
    {TextureKind::UintArray, "Texture2DArray<uint4>", "_haniyaUintArrays", nullptr, nullptr, "int3", "uint3"},
    {TextureKind::IntArray, "Texture2DArray<int4>", "_haniyaIntArrays", nullptr, nullptr, "int3", "uint3"},
    {TextureKind::UintVolume, "Texture3D<uint4>", "_haniyaUintVolumes", nullptr, nullptr, "int3", "uint3"},
    {TextureKind::IntVolume, "Texture3D<int4>", "_haniyaIntVolumes", nullptr, nullptr, "int3", "uint3"},
};
const KindCode& codeOf(TextureKind kind) {
    return *std::find_if(std::begin(kinds), std::end(kinds), [&](const KindCode& k) { return k.kind == kind; });
}

std::string storageArray(TextureKind kind) { return kind == TextureKind::Flat ? "storageTextures" : std::string("_haniyaStorage") + codeOf(kind).array; }

void sampling(std::ostream& out, const std::string& name, const KindCode& k, bool derivatives, const char* mat) {
    const std::string first = mat, arg = *mat ? "mat" : "";
    const auto texture = std::string(k.array) + "[NonUniformResourceIndex(texSlot_" + name + "(" + arg + "))]";
    const auto sampler = "samplers[NonUniformResourceIndex(samplerSlot_" + name + "(" + arg + "))]";
    out << "float4 sample_" << name << "(" << first << k.where << " uv) { return " << texture
        << (derivatives ? ".Sample(" + sampler + ", uv)" : ".SampleLevel(" + sampler + ", uv, 0.0)") << "; }\n"
        << "float4 sampleLevel_" << name << "(" << first << k.where << " uv, float lod) { return " << texture << ".SampleLevel(" << sampler << ", uv, lod); }\n"
        << "float4 sampleGrad_" << name << "(" << first << k.where << " uv, " << k.slope << " dx, " << k.slope << " dy) { return " << texture << ".SampleGrad(" << sampler << ", uv, dx, dy); }\n";
}
}

std::string uniformCode(const LayoutPlan& plan) {
    std::ostringstream out;
    out << "struct Uniforms {\n";
    if (plan.uniforms.empty()) out << "    uint _empty;\n";
    for (const auto& u : plan.uniforms) out << "    " << slangType(u.type) << " " << u.name << ";\n";
    out << "};\nstatic Uniforms u;\n";
    return out.str();
}

std::string outputCode(const ShaderSource& source) {
    std::string out = source.outputs.empty() ? "" : "struct Outputs {\n";
    for (std::size_t i = 0; i < source.outputs.size(); ++i)
        out += std::string("    ") + slangType(source.outputs[i].type) + " " + source.outputs[i].name + " : SV_Target" + std::to_string(i) + ";\n";
    return source.outputs.empty() ? out : out + "};\n";
}

std::string uniformLoads(const LayoutPlan& plan, const char* target) {
    std::string out;
    for (const auto& u : plan.uniforms) out += std::string("    ") + target + "." + u.name + " = " + loadUniformExpr(u.type, u.offset) + ";\n";
    return out;
}

std::string bindingCode(const ShaderSource& src, const LayoutPlan& plan, const BindingRoot& root) {
    std::ostringstream out;
    const auto word = [&](const char* prefix, const std::string& name, std::uint32_t offset) {
        out << "uint " << prefix << name << "() { return buffers[NonUniformResourceIndex(" << root.buffer << ")].Load(" << root.offset << " + " << offset << "u); }\n";
        if (root.material) out << "uint " << prefix << name << "(uint mat) { return _haniyaBufSlotAt(mat, " << offset << "u); }\n";
    };
    for (const auto& k : kinds) {
        const auto used = [&](const auto& list) { return std::any_of(list.begin(), list.end(), [&](const auto& t) { return t.kind == k.kind; }); };
        if (k.kind != TextureKind::Flat && used(src.textures)) out << "[[vk::binding(0, 0)]] " << k.type << " " << k.array << "[];\n";
        if (k.kind != TextureKind::Flat && used(src.storageTextures)) out << "[[vk::binding(3, 0)]] RW" << k.type << " " << storageArray(k.kind) << "[];\n";
    }
    for (std::size_t i = 0; i < src.textures.size(); ++i) {
        const auto& [name, kind] = src.textures[i];
        const auto& k = codeOf(kind);
        const auto offset = plan.texturesOffset + std::uint32_t(i) * 8u;
        word("texSlot_", name, offset);
        word("samplerSlot_", name, offset + 4u);
        out << "#define texture_" << name << " " << k.array << "[NonUniformResourceIndex(texSlot_" << name << "())]\n"
            << "#define sampler_" << name << " samplers[NonUniformResourceIndex(samplerSlot_" << name << "())]\n";
        if (k.where) sampling(out, name, k, root.derivatives, "");
        if (k.where && root.material) sampling(out, name, k, true, "uint mat, ");
        const std::string_view texel = k.texel ? k.texel : "", size = k.size, value = k.where ? "float4" : std::string_view(k.type).find("<u") != std::string_view::npos ? "uint4" : "int4";
        if (k.texel) out << value << " load_" << name << "(" << texel << " texel, int mip = 0) { return texture_" << name << ".Load(int" << (texel == "int2" ? 3 : 4) << "(texel, mip)); }\n";
        out << size << " extent_" << name << "(uint mip = 0) {\n    " << size << " s;\n    uint levels;\n    texture_" << name << ".GetDimensions(mip, s.x, s.y, " << (size == "uint3" ? "s.z, " : "") << "levels);\n    return s;\n}\n";
    }
    for (std::size_t i = 0; i < src.buffers.size(); ++i) {
        const auto& b = src.buffers[i];
        word("bufferSlot_", b, plan.buffersOffset + std::uint32_t(i) * 4u);
        out << "#define buffer_" << b << " buffers[NonUniformResourceIndex(bufferSlot_" << b << "())]\n";
        if (root.material) out << "#define buffer_" << b << "_at(m) buffers[NonUniformResourceIndex(bufferSlot_" << b << "(m))]\n";
    }
    for (std::size_t i = 0; i < src.storageTextures.size(); ++i) {
        const auto& [name, kind] = src.storageTextures[i];
        word("storageSlot_", name, plan.storageOffset + std::uint32_t(i) * 4u);
        out << "#define storage_" << name << " " << storageArray(kind) << "[NonUniformResourceIndex(storageSlot_" << name << "())]\n";
    }
    return out.str();
}

std::string targetsCode(const ShaderSource& source) {
    std::ostringstream fields, writes;
    for (std::size_t i = 0; i < source.outputs.size(); ++i) {
        using U = render::UniformType;
        const auto& [name, type] = source.outputs[i];
        const int size = type == U::Float || type == U::Int || type == U::Uint ? 1 : type == U::Vec2 || type == U::IVec2 || type == U::UVec2 ? 2 : type == U::Vec3 ? 3 : 4;
        const std::string wide = type <= U::Vec4 ? "float4" : type <= U::IVec4 ? "int4" : "uint4";
        fields << "    " << wide << " t" << i << " : SV_Target" << i << ";\n";
        writes << "    t.t" << i << " = " << wide << "(o." << name << (size == 1 ? ", 0, 0, 1" : size == 2 ? ", 0, 1" : size == 3 ? ", 1" : "") << ");\n";
    }
    return "struct _HaniyaTargets {\n" + fields.str() + "};\n_HaniyaTargets _haniyaWiden(Outputs o) {\n    _HaniyaTargets t;\n" + writes.str() + "    return t;\n}\n";
}

std::string sceneShaderCode(const ShaderSource& source, const char* space, const char* slot, bool derivatives) {
    const auto plan = planLayout(source);
    std::ostringstream out;
    out << "\n#line 1 \"" << source.name << "-inputs\"\nnamespace " << space << " {\n" << uniformCode(plan)
        << "static uint _haniyaInputs = 0xffffffffu;\nvoid _haniyaBind() {\n";
    if (plan.extraBytes) out << "    uint eb = " << slot << ", eo = 0u;\n    _haniyaInputs = eb;\n" << uniformLoads(plan, "u");
    out << "}\n" << bindingCode(source, plan, {"_haniyaInputs", "0u", false, derivatives}) << outputCode(source);
    if (!source.outputs.empty()) out << targetsCode(source);
    out << "#line 1 \"" << source.name << ".slang\"\n" << source.code << "\n#line 1 \"" << source.name << "-end\"\n}\n" << undefineBindings(source);
    return out.str();
}

std::string undefineBindings(const ShaderSource& src) {
    std::string out;
    for (const auto& b : src.buffers) out += "#undef buffer_" + b + "\n#undef buffer_" + b + "_at\n";
    for (const auto& t : src.textures) out += "#undef texture_" + t.name + "\n#undef sampler_" + t.name + "\n";
    for (const auto& t : src.storageTextures) out += "#undef storage_" + t.name + "\n";
    return out;
}
}
