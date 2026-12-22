#pragma once
// Antialiased 2D drawing into RGBA8 pixels on the CPU. Colours are sRGB with straight alpha and
// are blended as they are, like an HTML canvas; y points down.
#include <haniya/content/Content.hpp>
#include <array>
#include <span>

namespace haniya::content::canvas {
struct Point {
    double x = 0, y = 0;
    bool operator==(const Point&) const = default;
};

// x' = a x + c y + e, y' = b x + d y + f
struct Matrix {
    double a = 1, b = 0, c = 0, d = 1, e = 0, f = 0;
    Point operator()(Point p) const noexcept { return {a * p.x + c * p.y + e, b * p.x + d * p.y + f}; }
    double area() const noexcept { return a * d - b * c; }
    std::optional<Matrix> inverse() const noexcept;
};

struct Line {
    std::vector<Point> points;
    bool closed = false;
};
using Path = std::vector<Line>;

// Path commands, each followed by its coordinates: 0 move x y, 1 line x y, 2 quadratic (4 numbers),
// 3 cubic (6 numbers), 4 close. Curves become lines that stay within `tolerance` of them once
// multiplied by `scale`.
Result<Path> flatten(std::span<const double> commands, double scale, double tolerance = .1);

enum class Cap : std::uint8_t { Butt, Round, Square };
enum class Join : std::uint8_t { Miter, Round, Bevel };
struct Stroke {
    double width = 1, miterLimit = 10;
    Cap cap = Cap::Butt;
    Join join = Join::Miter;
};
// The area a pen covers, as pieces that overlap but all wind the same way after `matrix`.
Path outline(const Path& path, const Stroke& stroke, const Matrix& matrix);

struct Stop {
    double offset;
    std::array<float, 4> color;  // 0..1
};
struct Picture {
    std::span<const std::uint8_t> pixels;  // RGBA8
    std::uint32_t width = 0, height = 0;
};
struct Paint {
    enum class Kind : std::uint8_t { Solid, Linear, Radial, Picture, Erase } kind = Kind::Solid;
    std::array<float, 4> color{0, 0, 0, 1};
    std::vector<Stop> stops;    // Ordered by offset; at least one.
    Point from, to;             // Gradient line, or the centres of both circles.
    double fromRadius = 0, toRadius = 0;
    Picture picture;            // Covers the unit square of paint space.
    Matrix matrix;              // Paint space to pixels.
};

struct Surface {
    std::span<std::uint8_t> pixels;  // width * height * 4
    std::uint32_t width = 0, height = 0;
    std::span<const std::uint8_t> clip;  // One coverage byte per pixel; empty draws everywhere.
    float alpha = 1;
};
// Open lines are closed. Nonzero winding unless evenOdd.
void fill(const Surface&, const Path&, const Paint&, bool evenOdd = false);
// Coverage of a path as bytes, multiplied with `within` unless that is empty.
std::vector<std::uint8_t> mask(std::uint32_t width, std::uint32_t height, const Path&, bool evenOdd, std::span<const std::uint8_t> within);
}
