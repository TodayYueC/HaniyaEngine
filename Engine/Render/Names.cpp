#include <haniya/render/Names.hpp>
#include <haniya/render/Pipeline.hpp>
#include <haniya/render/Shading.hpp>

namespace haniya::render {
#define HANIYA_NAMES(E, ...)                                                                      \
    template<> NameTable<E> names<E>() noexcept {                                                 \
        using enum E;                                                                             \
        static constexpr std::pair<std::string_view, E> all[]{__VA_ARGS__};                       \
        return all;                                                                               \
    }

HANIYA_NAMES(PixelFormat, {"rgba8", RGBA8}, {"r8", R8}, {"rg8", RG8}, {"rgba16f", RGBA16F}, {"rgba32f", RGBA32F}, {"r16f", R16F}, {"r32f", R32F},
             {"d32f", D32F}, {"rg16f", RG16F}, {"rg32f", RG32F}, {"rg11b10f", RG11B10F}, {"rgb10a2", RGB10A2}, {"r16", R16}, {"rg16", RG16},
             {"rgba16", RGBA16}, {"r8ui", R8UI}, {"rg8ui", RG8UI}, {"rgba8ui", RGBA8UI}, {"r16ui", R16UI}, {"rg16ui", RG16UI}, {"rgba16ui", RGBA16UI},
             {"r32ui", R32UI}, {"rg32ui", RG32UI}, {"rgba32ui", RGBA32UI}, {"r8i", R8I}, {"rg8i", RG8I}, {"rgba8i", RGBA8I}, {"r16i", R16I},
             {"rg16i", RG16I}, {"rgba16i", RGBA16I}, {"r32i", R32I}, {"rg32i", RG32I}, {"rgba32i", RGBA32I},
             {"bc1", BC1}, {"bc2", BC2}, {"bc3", BC3}, {"bc4", BC4}, {"bc4s", BC4S}, {"bc5", BC5}, {"bc5s", BC5S}, {"bc6h", BC6H}, {"bc6hs", BC6HS}, {"bc7", BC7})
HANIYA_NAMES(TextureDimension, {"2d", Tex2D}, {"cube", Cube}, {"2dArray", Tex2DArray}, {"3d", Tex3D})
HANIYA_NAMES(TextureUsage, {"sampled", Sampled}, {"renderTarget", RenderTarget}, {"storage", Storage}, {"transferSrc", TransferSrc}, {"transferDst", TransferDst})
HANIYA_NAMES(TextureKind, {"2d", Flat}, {"2dArray", Array}, {"cube", Cube}, {"3d", Volume}, {"uint2d", UintFlat}, {"int2d", IntFlat},
             {"uint2dArray", UintArray}, {"int2dArray", IntArray}, {"uint3d", UintVolume}, {"int3d", IntVolume})
HANIYA_NAMES(Filter, {"linear", Linear}, {"nearest", Nearest}, {"crisp", Crisp})
HANIYA_NAMES(Wrap, {"repeat", Repeat}, {"clamp", Clamp}, {"mirror", Mirror})
HANIYA_NAMES(AlphaMode, {"opaque", Opaque}, {"mask", Mask}, {"blend", Blend})
HANIYA_NAMES(BlendMode, {"opaque", Opaque}, {"mask", Mask}, {"alpha", AlphaBlend}, {"additive", Additive}, {"multiply", Multiply}, {"premultiplied", Premultiplied})
HANIYA_NAMES(CullMode, {"back", Back}, {"front", Front}, {"none", None})
HANIYA_NAMES(BlendFactor, {"zero", Zero}, {"one", One}, {"srcColor", SrcColor}, {"oneMinusSrcColor", OneMinusSrcColor}, {"dstColor", DstColor},
             {"oneMinusDstColor", OneMinusDstColor}, {"srcAlpha", SrcAlpha}, {"oneMinusSrcAlpha", OneMinusSrcAlpha}, {"dstAlpha", DstAlpha},
             {"oneMinusDstAlpha", OneMinusDstAlpha})
HANIYA_NAMES(BlendOp, {"add", Add}, {"subtract", Subtract}, {"reverseSubtract", ReverseSubtract}, {"min", Min}, {"max", Max})
HANIYA_NAMES(CompareOp, {"never", Never}, {"less", Less}, {"equal", Equal}, {"lessEqual", LessEqual}, {"greater", Greater}, {"notEqual", NotEqual},
             {"greaterEqual", GreaterEqual}, {"always", Always})
HANIYA_NAMES(StencilOp, {"keep", Keep}, {"zero", Zero}, {"replace", Replace}, {"increment", IncrementClamp}, {"decrement", DecrementClamp},
             {"invert", Invert}, {"incrementWrap", IncrementWrap}, {"decrementWrap", DecrementWrap})
HANIYA_NAMES(BufferUsage, {"uniform", Uniform}, {"storage", Storage}, {"indirect", Indirect}, {"vertex", Vertex}, {"index", Index},
             {"transferSrc", TransferSrc}, {"transferDst", TransferDst})
HANIYA_NAMES(UniformType, {"float", Float}, {"vec2", Vec2}, {"vec3", Vec3}, {"vec4", Vec4}, {"int", Int}, {"ivec2", IVec2}, {"ivec4", IVec4},
             {"uint", Uint}, {"uvec2", UVec2}, {"uvec4", UVec4}, {"bool", Bool}, {"mat3", Mat3}, {"mat4", Mat4})
HANIYA_NAMES(ShaderMode, {"legacy", Legacy}, {"hooks", Hooks}, {"raw", Raw}, {"compute", Compute}, {"pass", Pass})
HANIYA_NAMES(ShaderHook, {"vertex", Vertex}, {"surface", Surface}, {"light", Light}, {"ambient", Ambient}, {"sky", Sky}, {"fog", Fog}, {"output", Output})
HANIYA_NAMES(PassSlot, {"offscreen", Offscreen}, {"beforeShadow", BeforeShadow}, {"beforeOpaque", BeforeOpaque}, {"afterOpaque", AfterOpaque},
             {"afterTransparent", AfterTransparent}, {"beforePost", BeforePost}, {"afterPost", AfterPost})
HANIYA_NAMES(SceneQueue, {"all", All}, {"opaque", Opaque}, {"transparent", Transparent}, {"none", None})
HANIYA_NAMES(PassKind, {"graphics", Graphics}, {"compute", Compute})
HANIYA_NAMES(BufferAccess, {"read", Read}, {"write", Write}, {"readWrite", ReadWrite})
HANIYA_NAMES(StorageAccess, {"read", Read}, {"write", Write}, {"readWrite", ReadWrite})
HANIYA_NAMES(ToneMap, {"agx", AgX}, {"acesFilmic", ACESFilmic}, {"neutral", Neutral}, {"none", None})
HANIYA_NAMES(SkyMode, {"gradient", Gradient}, {"rayleighMie", RayleighMie}, {"none", None})

TextureDimension dimensionOf(TextureKind kind) noexcept {
    switch (kind) {
    case TextureKind::Array: case TextureKind::UintArray: case TextureKind::IntArray: return TextureDimension::Tex2DArray;
    case TextureKind::Cube: return TextureDimension::Cube;
    case TextureKind::Volume: case TextureKind::UintVolume: case TextureKind::IntVolume: return TextureDimension::Tex3D;
    default: return TextureDimension::Tex2D;
    }
}

namespace {
PixelValues valuesOf(TextureKind kind) noexcept {
    switch (kind) {
    case TextureKind::UintFlat: case TextureKind::UintArray: case TextureKind::UintVolume: return PixelValues::Uint;
    case TextureKind::IntFlat: case TextureKind::IntArray: case TextureKind::IntVolume: return PixelValues::Int;
    default: return PixelValues::Float;
    }
}
}

bool fits(TextureKind kind, PixelFormat format, TextureDimension dimension) noexcept {
    const auto have = traits(format);
    return dimensionOf(kind) == dimension && valuesOf(kind) == (have.integer() ? have.values : PixelValues::Float);
}

std::string describe(PixelFormat format, TextureDimension dimension) {
    return "a " + std::string(nameOf(dimension)) + " texture of format " + std::string(nameOf(format));
}
}
