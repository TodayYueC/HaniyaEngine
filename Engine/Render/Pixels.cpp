#include <haniya/render/Half.hpp>
#include <haniya/render/Pixels.hpp>
#include <cmath>
#include <cstring>

namespace haniya::render {
namespace {
// Floats without a sign: five bits of exponent like a half and `bits` of fraction.
float small(std::uint32_t v, int bits) { return fromHalf(std::uint16_t(v << (10 - bits))); }
}

Pixels numbersOf(PixelFormat format, std::uint32_t width, std::uint32_t height, std::span<const std::uint8_t> texels) {
    const auto t = traits(format);
    Pixels out{width, height, t.channels, NumberKind::F32, {}};
    const std::size_t count = std::size_t(width) * height;
    std::vector<float> floats;
    if (t.packed) {
        floats.reserve(count * t.channels);
        for (std::size_t i = 0; i < count; ++i) {
            std::uint32_t v = 0;
            std::memcpy(&v, texels.data() + i * 4, 4);
            if (format == PixelFormat::RG11B10F)
                floats.insert(floats.end(), {small(v & 2047, 6), small(v >> 11 & 2047, 6), small(v >> 22, 5)});
            else
                floats.insert(floats.end(), {float(v & 1023) / 1023, float(v >> 10 & 1023) / 1023, float(v >> 20 & 1023) / 1023, float(v >> 30) / 3});
        }
    } else if (const auto size = t.bytes / t.channels; t.values == PixelValues::Float && size == 2) {
        floats.resize(count * t.channels);
        for (std::size_t i = 0; i < floats.size(); ++i) {
            std::uint16_t half = 0;
            std::memcpy(&half, texels.data() + i * 2, 2);
            floats[i] = fromHalf(half);
        }
    } else {
        if (t.values != PixelValues::Float && t.values != PixelValues::Depth) {
            const bool sign = t.values == PixelValues::Int;
            out.kind = size == 1 ? sign ? NumberKind::I8 : NumberKind::U8 : size == 2 ? sign ? NumberKind::I16 : NumberKind::U16 : sign ? NumberKind::I32 : NumberKind::U32;
        }
        out.data.assign(texels.begin(), texels.begin() + std::ptrdiff_t(count * t.bytes));
        return out;
    }
    const auto* bytes = reinterpret_cast<const std::uint8_t*>(floats.data());
    out.data.assign(bytes, bytes + floats.size() * 4);
    return out;
}
}  // namespace haniya::render
