#pragma once
// How a lens turns what lies in front of it into a picture.
#include <haniya/render/Components.hpp>

namespace haniya::render {
// Row after row. Clip space has x to the right, y up and depth from 0, near, to 1, far.
using Matrix4 = std::array<float, 16>;

// The lens's own matrix, or the one its other values describe for a picture of this width to height.
Matrix4 projectionOf(const Lens& lens, float aspect) noexcept;
// All lines of sight run the same way, so the lens has a direction and no point it looks from.
bool isParallel(const Lens& lens) noexcept;
// Of a matrix with an inverse, which validate(Lens) makes sure of.
std::array<double, 16> inverse(const Matrix4& m) noexcept;
bool hasInverse(const Matrix4& m) noexcept;
// The point of view space that is seen at x and y, -1..1, at a distance along the axis of the lens.
Vec3 seenAt(const Lens& lens, float aspect, float x, float y, float distance) noexcept;
}  // namespace haniya::render
