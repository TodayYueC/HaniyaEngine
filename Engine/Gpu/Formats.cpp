// Texture formats: their Vulkan counterparts, names and sizes.
#include "Internal.hpp"

namespace haniya::gpu {
using namespace detail;
namespace {
struct Known {
    Format format;
    VkFormat vk;
    const char* name;
    std::uint32_t bytes;
};
constexpr Known known[]{
    {Format::RGBA8Unorm, VK_FORMAT_R8G8B8A8_UNORM, "rgba8", 4},
    {Format::BGRA8Unorm, VK_FORMAT_B8G8R8A8_UNORM, "bgra8", 4},
    {Format::RGBA8Srgb, VK_FORMAT_R8G8B8A8_SRGB, "rgba8-srgb", 4},
    {Format::BGRA8Srgb, VK_FORMAT_B8G8R8A8_SRGB, "bgra8-srgb", 4},
    {Format::RGBA16Float, VK_FORMAT_R16G16B16A16_SFLOAT, "rgba16f", 8},
    {Format::D32Float, VK_FORMAT_D32_SFLOAT, "d32f", 4},
    {Format::R8Unorm, VK_FORMAT_R8_UNORM, "r8", 1},
    {Format::R32Uint, VK_FORMAT_R32_UINT, "r32ui", 4},
    {Format::R32Float, VK_FORMAT_R32_SFLOAT, "r32f", 4},
    {Format::RGBA32Float, VK_FORMAT_R32G32B32A32_SFLOAT, "rgba32f", 16},
    {Format::RG8Unorm, VK_FORMAT_R8G8_UNORM, "rg8", 2},
    {Format::R16Float, VK_FORMAT_R16_SFLOAT, "r16f", 2},
    {Format::RG16Float, VK_FORMAT_R16G16_SFLOAT, "rg16f", 4},
    {Format::RG32Float, VK_FORMAT_R32G32_SFLOAT, "rg32f", 8},
    {Format::RG11B10Float, VK_FORMAT_B10G11R11_UFLOAT_PACK32, "rg11b10f", 4},
    {Format::RGB10A2Unorm, VK_FORMAT_A2B10G10R10_UNORM_PACK32, "rgb10a2", 4},
    {Format::R16Unorm, VK_FORMAT_R16_UNORM, "r16", 2},
    {Format::RG16Unorm, VK_FORMAT_R16G16_UNORM, "rg16", 4},
    {Format::RGBA16Unorm, VK_FORMAT_R16G16B16A16_UNORM, "rgba16", 8},
    {Format::R8Uint, VK_FORMAT_R8_UINT, "r8ui", 1},
    {Format::RG8Uint, VK_FORMAT_R8G8_UINT, "rg8ui", 2},
    {Format::RGBA8Uint, VK_FORMAT_R8G8B8A8_UINT, "rgba8ui", 4},
    {Format::R16Uint, VK_FORMAT_R16_UINT, "r16ui", 2},
    {Format::RG16Uint, VK_FORMAT_R16G16_UINT, "rg16ui", 4},
    {Format::RGBA16Uint, VK_FORMAT_R16G16B16A16_UINT, "rgba16ui", 8},
    {Format::RG32Uint, VK_FORMAT_R32G32_UINT, "rg32ui", 8},
    {Format::RGBA32Uint, VK_FORMAT_R32G32B32A32_UINT, "rgba32ui", 16},
    {Format::R8Sint, VK_FORMAT_R8_SINT, "r8i", 1},
    {Format::RG8Sint, VK_FORMAT_R8G8_SINT, "rg8i", 2},
    {Format::RGBA8Sint, VK_FORMAT_R8G8B8A8_SINT, "rgba8i", 4},
    {Format::R16Sint, VK_FORMAT_R16_SINT, "r16i", 2},
    {Format::RG16Sint, VK_FORMAT_R16G16_SINT, "rg16i", 4},
    {Format::RGBA16Sint, VK_FORMAT_R16G16B16A16_SINT, "rgba16i", 8},
    {Format::R32Sint, VK_FORMAT_R32_SINT, "r32i", 4},
    {Format::RG32Sint, VK_FORMAT_R32G32_SINT, "rg32i", 8},
    {Format::RGBA32Sint, VK_FORMAT_R32G32B32A32_SINT, "rgba32i", 16},
    {Format::D32FloatS8, VK_FORMAT_D32_SFLOAT_S8_UINT, "d32fs8", 4},  // Of the depth alone, which is what can be read.
    {Format::BC1Unorm, VK_FORMAT_BC1_RGBA_UNORM_BLOCK, "bc1", 8},
    {Format::BC1Srgb, VK_FORMAT_BC1_RGBA_SRGB_BLOCK, "bc1-srgb", 8},
    {Format::BC2Unorm, VK_FORMAT_BC2_UNORM_BLOCK, "bc2", 16},
    {Format::BC2Srgb, VK_FORMAT_BC2_SRGB_BLOCK, "bc2-srgb", 16},
    {Format::BC3Unorm, VK_FORMAT_BC3_UNORM_BLOCK, "bc3", 16},
    {Format::BC3Srgb, VK_FORMAT_BC3_SRGB_BLOCK, "bc3-srgb", 16},
    {Format::BC4Unorm, VK_FORMAT_BC4_UNORM_BLOCK, "bc4", 8},
    {Format::BC4Snorm, VK_FORMAT_BC4_SNORM_BLOCK, "bc4s", 8},
    {Format::BC5Unorm, VK_FORMAT_BC5_UNORM_BLOCK, "bc5", 16},
    {Format::BC5Snorm, VK_FORMAT_BC5_SNORM_BLOCK, "bc5s", 16},
    {Format::BC6HUfloat, VK_FORMAT_BC6H_UFLOAT_BLOCK, "bc6h", 16},
    {Format::BC6HSfloat, VK_FORMAT_BC6H_SFLOAT_BLOCK, "bc6hs", 16},
    {Format::BC7Unorm, VK_FORMAT_BC7_UNORM_BLOCK, "bc7", 16},
    {Format::BC7Srgb, VK_FORMAT_BC7_SRGB_BLOCK, "bc7-srgb", 16},
};
const Known* find(Format f) noexcept {
    for (const auto& k : known)
        if (k.format == f) return &k;
    return nullptr;
}
}

VkFormat detail::toVk(Format f) {
    const auto* k = find(f);
    return k ? k->vk : VK_FORMAT_UNDEFINED;
}

std::optional<Format> detail::fromVk(VkFormat f) {
    for (const auto& k : known)
        if (k.vk == f) return k.format;
    return {};
}

const char* formatName(Format f) noexcept {
    const auto* k = find(f);
    return k ? k->name : "unknown";
}

std::uint32_t bytesPerPixel(Format f) noexcept {
    const auto* k = find(f);
    return k ? k->bytes : 0;
}

std::uint32_t blockSize(Format f) noexcept { return f >= Format::BC1Unorm ? 4 : 1; }

bool isDepth(Format f) noexcept { return f == Format::D32Float || f == Format::D32FloatS8; }
bool hasStencil(Format f) noexcept { return f == Format::D32FloatS8; }

VkImageAspectFlags detail::aspectsOf(Format f) {
    return hasStencil(f) ? VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT : isDepth(f) ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT;
}

Numbers numbersOf(Format f) noexcept {
    if (f >= Format::R8Sint && f <= Format::RGBA32Sint) return Numbers::Int;
    return f == Format::R32Uint || (f >= Format::R8Uint && f < Format::R8Sint) ? Numbers::Uint : Numbers::Float;
}
bool isInteger(Format f) noexcept { return numbersOf(f) != Numbers::Float; }
}
