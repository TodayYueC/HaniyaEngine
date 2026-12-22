#pragma once
// Validation of polygon contours before triangulation.
#include <haniya/content/Geometry.hpp>
#include <array>

namespace haniya::content {
using Point = std::array<double, 2>;  // Holds floats, so products of two coordinates are exact.
using Ring = std::vector<Point>;

// Checks an outer ring followed by holes: every ring simple, none touching another, each hole
// directly inside the outer ring. Takes O(n log n) for n points. Points in the middle of a
// straight edge are dropped and rings are turned so that the solid lies on their left.
Result<std::vector<Ring>> prepareContours(std::span<const Contour> input);
}
