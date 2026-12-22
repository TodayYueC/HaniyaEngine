#include <haniya/content/Canvas.hpp>
#include <algorithm>
#include <cmath>
#include <numbers>
#include <optional>

namespace haniya::content::canvas {
namespace {
constexpr double pi = std::numbers::pi;
Point operator+(Point a, Point b) { return {a.x + b.x, a.y + b.y}; }
Point operator-(Point a, Point b) { return {a.x - b.x, a.y - b.y}; }
Point operator*(Point a, double s) { return {a.x * s, a.y * s}; }
double cross(Point a, Point b) { return a.x * b.y - a.y * b.x; }
double dot(Point a, Point b) { return a.x * b.x + a.y * b.y; }
double length(Point a) { return std::hypot(a.x, a.y); }

// Lines needed so that the second difference of a curve stays below the tolerance.
int pieces(double bend, double tolerance) {
    return int(std::clamp(std::ceil(std::sqrt(bend / tolerance)), 1., 4096.));
}
}

std::optional<Matrix> Matrix::inverse() const noexcept {
    const double det = area();
    if (!(std::abs(det) > 1e-300) || !std::isfinite(det)) return std::nullopt;
    return Matrix{d / det, -b / det, -c / det, a / det, (c * f - d * e) / det, (b * e - a * f) / det};
}

Result<Path> flatten(std::span<const double> v, double scale, double tolerance) {
    Path path;
    tolerance = scale > 0 ? tolerance / scale : tolerance;
    constexpr std::size_t numbers[] = {2, 2, 4, 6, 0};
    Point pen, start;
    bool open = false;
    const auto begin = [&] {
        if (!open) path.push_back({{pen}, false});
        open = true;
    };
    for (std::size_t i = 0; i < v.size();) {
        const double op = v[i++];
        if (!(op >= 0 && op <= 4) || op != std::floor(op) || v.size() - i < numbers[int(op)])
            return Error{ErrorCode::InvalidValue, "path", "malformed path command at " + std::to_string(i - 1)};
        for (std::size_t k = 0; k < numbers[int(op)]; ++k)
            if (!std::isfinite(v[i + k])) return Error{ErrorCode::InvalidValue, "path", "coordinates must be finite"};
        const auto at = [&](std::size_t k) { return Point{v[i + k], v[i + k + 1]}; };
        switch (int(op)) {
        case 0:
            pen = start = at(0);
            open = false;
            break;
        case 1:
            begin();
            pen = at(0);
            path.back().points.push_back(pen);
            break;
        case 2: {
            begin();
            const Point a = pen, b = at(0), c = at(2);
            const int n = pieces(length(a - b * 2 + c) / 4, tolerance);
            for (int k = 1; k <= n; ++k) {
                const double t = double(k) / n, u = 1 - t;
                path.back().points.push_back(k == n ? c : a * (u * u) + b * (2 * u * t) + c * (t * t));
            }
            pen = c;
            break;
        }
        case 3: {
            begin();
            const Point a = pen, b = at(0), c = at(2), d = at(4);
            const int n = pieces(.75 * std::max(length(a - b * 2 + c), length(b - c * 2 + d)), tolerance);
            for (int k = 1; k <= n; ++k) {
                const double t = double(k) / n, u = 1 - t;
                path.back().points.push_back(k == n ? d : a * (u * u * u) + b * (3 * u * u * t) + c * (3 * u * t * t) + d * (t * t * t));
            }
            pen = d;
            break;
        }
        case 4:
            if (open) path.back().closed = true;
            pen = start;
            open = false;
            break;
        }
        i += numbers[int(op)];
    }
    return path;
}

Path outline(const Path& path, const Stroke& stroke, const Matrix& matrix) {
    Path out;
    const double r = stroke.width / 2;
    const double scale = std::sqrt(std::abs(matrix.area()));
    // Angle whose chord stays within a tenth of a pixel of the round edge.
    const double step = 2 * std::acos(std::clamp(1 - .1 / std::max(r * scale, .1), 0., 1.));
    const auto emit = [&](std::vector<Point> points) {
        double area = 0;
        for (auto& p : points) p = matrix(p);
        for (std::size_t i = 1; i + 1 < points.size(); ++i) area += cross(points[i] - points[0], points[i + 1] - points[0]);
        if (area < 0) std::reverse(points.begin(), points.end());
        if (area != 0) out.push_back({std::move(points), true});
    };
    // The part of a disc from angle `from` over `sweep`.
    const auto pie = [&](Point centre, double from, double sweep) {
        const int n = std::max(1, int(std::ceil(std::abs(sweep) / step)));
        std::vector<Point> points{centre};
        for (int i = 0; i <= n; ++i) {
            const double angle = from + sweep * i / n;
            points.push_back(centre + Point{std::cos(angle), std::sin(angle)} * r);
        }
        emit(std::move(points));
    };
    const auto join = [&](Point at, Point before, Point after) {  // Unit directions.
        const double turn = cross(before, after), along = dot(before, after);
        if (turn == 0 && along > 0) return;
        const double side = turn > 0 ? -1 : 1;  // The outside of the bend.
        const Point a = Point{-before.y, before.x} * (side * r), b = Point{-after.y, after.x} * (side * r);
        if (stroke.join == Join::Round) {
            const double from = std::atan2(a.y, a.x);
            pie(at, from, turn == 0 ? pi : std::atan2(turn, along));
            return;
        }
        const double half = std::sqrt(std::max(0., (1 + along) / 2));  // Cosine of half the turn.
        if (stroke.join == Join::Miter && half > 0 && 1 / half <= stroke.miterLimit)
            emit({at, at + a, at + (a + b) * (1 / (2 * half * half)), at + b});
        else emit({at, at + a, at + b});
    };
    for (const auto& line : path) {
        std::vector<Point> p;
        for (auto point : line.points)
            if (p.empty() || !(p.back() == point)) p.push_back(point);
        const bool closed = line.closed;
        if (closed && p.size() > 1 && p.front() == p.back()) p.pop_back();
        if (p.empty()) continue;
        if (p.size() == 1) {  // A dot.
            if (stroke.cap == Cap::Round) pie(p[0], 0, 2 * pi);
            if (stroke.cap == Cap::Square) emit({p[0] + Point{-r, -r}, p[0] + Point{r, -r}, p[0] + Point{r, r}, p[0] + Point{-r, r}});
            continue;
        }
        const std::size_t n = p.size(), count = closed ? n : n - 1;
        std::vector<Point> along(count);
        for (std::size_t i = 0; i < count; ++i) {
            const Point d = p[(i + 1) % n] - p[i];
            along[i] = d * (1 / length(d));
        }
        // Where a curve bends gently the two bars share an edge. Overlapping bars would count the
        // pixels along the inside of the bend twice.
        std::vector<std::optional<Point>> shared(n);
        for (std::size_t i = closed ? 0 : 1; i < count; ++i) {
            const std::size_t last = (i + count - 1) % count;
            const double half = std::sqrt(std::max(0., (1 + dot(along[last], along[i])) / 2));
            if (half < .99 || r * scale * (1 / half - 1) > .1) continue;
            const double reach = r * std::sqrt(1 - half * half) / half;
            if (reach * 2 > std::min(length(p[i] - p[(i + n - 1) % n]), length(p[(i + 1) % n] - p[i]))) continue;
            const Point sum = along[last] + along[i];
            shared[i] = Point{-sum.y, sum.x} * (r / (2 * half * half));
        }
        for (std::size_t i = 0; i < count; ++i) {
            Point a = p[i], b = p[(i + 1) % n];
            const Point across = Point{-along[i].y, along[i].x} * r;
            const Point first = shared[i].value_or(across), second = shared[(i + 1) % n].value_or(across);
            if (!closed && stroke.cap == Cap::Square) {
                if (i == 0) a = a - along[i] * r;
                if (i + 1 == count) b = b + along[i] * r;
            }
            emit({a - first, b - second, b + second, a + first});
            if ((closed || i) && !shared[i]) join(p[i], along[(i + count - 1) % count], along[i]);
        }
        if (!closed && stroke.cap == Cap::Round) {
            pie(p.front(), std::atan2(along.front().y, along.front().x) + pi / 2, pi);
            pie(p.back(), std::atan2(along.back().y, along.back().x) - pi / 2, pi);
        }
    }
    return out;
}
}
