#pragma once
// How what is drawn meets what a target already holds.
#include <cstdint>
#include <optional>

namespace haniya::render {
enum class BlendFactor : std::uint8_t {
    Zero, One, SrcColor, OneMinusSrcColor, DstColor, OneMinusDstColor, SrcAlpha, OneMinusSrcAlpha, DstAlpha, OneMinusDstAlpha,
};
enum class BlendOp : std::uint8_t { Add, Subtract, ReverseSubtract, Min, Max };
// source * src (op) target * dst. Min and Max leave the factors out.
struct BlendPart {
    BlendFactor src = BlendFactor::One, dst = BlendFactor::Zero;
    BlendOp op = BlendOp::Add;
    bool operator==(const BlendPart&) const = default;
};
struct BlendState {
    BlendPart color, alpha;
    bool operator==(const BlendState&) const = default;
};

enum class CompareOp : std::uint8_t { Never, Less, Equal, LessEqual, Greater, NotEqual, GreaterEqual, Always };
enum class StencilOp : std::uint8_t { Keep, Zero, Replace, IncrementClamp, DecrementClamp, Invert, IncrementWrap, DecrementWrap };
// Draws where (reference & readMask) compare (stored & readMask), and changes the stored number.
struct StencilState {
    CompareOp compare = CompareOp::Always;
    std::uint8_t reference = 0, readMask = 255, writeMask = 255;
    StencilOp fail = StencilOp::Keep, depthFail = StencilOp::Keep, pass = StencilOp::Keep;
    bool operator==(const StencilState&) const = default;
};

inline constexpr std::uint8_t allChannels = 15;  // Red is bit 0.

struct PixelState {
    std::optional<BlendState> blend;  // Instead of a BlendMode.
    std::uint8_t channels = allChannels;
    CompareOp depthCompare = CompareOp::LessEqual;
    std::optional<StencilState> stencil;
    bool operator==(const PixelState&) const = default;
};
}
