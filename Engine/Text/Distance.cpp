#include "Distance.hpp"

#include <freetype/ftoutln.h>

#include <algorithm>
#include <cmath>

namespace haniya::text {
namespace {
struct Point { float x, y; };
struct Edge { Point a, b; };

// The outline as straight pieces, in pixels.
struct Tracer {
    std::vector<Edge> edges;
    Point at{};
    static Point pixels(const FT_Vector* v) { return {float(v->x) / 64, float(v->y) / 64}; }
    void line(Point to) {
        if (to.x != at.x || to.y != at.y) edges.push_back({at, to});
        at = to;
    }
    // `bend` is how far the control points are from a straight course. The pieces stay within 1/60 of a pixel of the curve.
    static int pieces(float bend) { return std::clamp(int(std::ceil(std::sqrt(bend * 8))), 1, 64); }
    static float away(Point a, Point b, Point c) { return std::hypot(a.x - 2 * b.x + c.x, a.y - 2 * b.y + c.y); }
};

int move(const FT_Vector* to, void* user) {
    static_cast<Tracer*>(user)->at = Tracer::pixels(to);
    return 0;
}
int line(const FT_Vector* to, void* user) {
    static_cast<Tracer*>(user)->line(Tracer::pixels(to));
    return 0;
}
int conic(const FT_Vector* control, const FT_Vector* to, void* user) {
    auto& t = *static_cast<Tracer*>(user);
    const Point a = t.at, b = Tracer::pixels(control), c = Tracer::pixels(to);
    const int n = Tracer::pieces(Tracer::away(a, b, c));
    for (int i = 1; i < n; ++i) {
        const float s = float(i) / float(n), r = 1 - s;
        t.line({r * r * a.x + 2 * r * s * b.x + s * s * c.x, r * r * a.y + 2 * r * s * b.y + s * s * c.y});
    }
    t.line(c);
    return 0;
}
int cubic(const FT_Vector* first, const FT_Vector* second, const FT_Vector* to, void* user) {
    auto& t = *static_cast<Tracer*>(user);
    const Point a = t.at, b = Tracer::pixels(first), c = Tracer::pixels(second), d = Tracer::pixels(to);
    const int n = Tracer::pieces(3 * std::max(Tracer::away(a, b, c), Tracer::away(b, c, d)));
    for (int i = 1; i < n; ++i) {
        const float s = float(i) / float(n), r = 1 - s;
        const float wa = r * r * r, wb = 3 * r * r * s, wc = 3 * r * s * s, wd = s * s * s;
        t.line({wa * a.x + wb * b.x + wc * c.x + wd * d.x, wa * a.y + wb * b.y + wc * c.y + wd * d.y});
    }
    t.line(d);
    return 0;
}
}  // namespace

DistanceField distanceField(const FT_Outline& outline, std::uint32_t spread) {
    DistanceField out;
    FT_BBox box;
    FT_Outline_Get_CBox(&outline, &box);
    const auto down = [](FT_Pos v) { return int(std::floor(double(v) / 64)); };
    const auto up = [](FT_Pos v) { return int(std::ceil(double(v) / 64)); };
    const int left = down(box.xMin), right = up(box.xMax), bottom = down(box.yMin), top = up(box.yMax), pad = int(spread);
    if (left >= right || bottom >= top) return out;
    out.left = left - pad, out.top = top + pad;
    out.width = std::uint32_t(right - left + 2 * pad), out.height = std::uint32_t(top - bottom + 2 * pad);

    Tracer tracer;
    const FT_Outline_Funcs pen{move, line, conic, cubic, 0, 0};
    if (FT_Outline_Decompose(const_cast<FT_Outline*>(&outline), &pen, &tracer) != 0) return {};
    // From the top left corner, y down.
    for (auto& e : tracer.edges)
        for (Point* p : {&e.a, &e.b}) p->x -= float(out.left), p->y = float(out.top) - p->y;

    const int w = int(out.width), h = int(out.height);
    const float reach = float(spread);
    std::vector<float> nearest(std::size_t(w) * std::size_t(h), reach * reach);
    const auto pixelsNear = [reach](float low, float high, int size) {
        return std::pair{std::max(0, int(std::floor(low - reach))), std::min(size, int(std::ceil(high + reach)))};
    };
    for (const auto& [a, b] : tracer.edges) {
        const float dx = b.x - a.x, dy = b.y - a.y, scale = 1 / (dx * dx + dy * dy);
        const auto [x0, x1] = pixelsNear(std::min(a.x, b.x), std::max(a.x, b.x), w);
        const auto [y0, y1] = pixelsNear(std::min(a.y, b.y), std::max(a.y, b.y), h);
        for (int y = y0; y < y1; ++y) {
            float* const row = nearest.data() + std::size_t(y) * std::size_t(w);
            const float py = float(y) + .5f - a.y;
            for (int x = x0; x < x1; ++x) {
                const float px = float(x) + .5f - a.x;
                float along = (px * dx + py * dy) * scale;
                along = along < 0 ? 0 : along;
                along = along > 1 ? 1 : along;
                const float ex = px - along * dx, ey = py - along * dy, d = ex * ex + ey * ey;
                row[x] = d < row[x] ? d : row[x];
            }
        }
    }

    // Inside is where the outline goes around, whichever way its font draws it.
    const bool evenOdd = outline.flags & FT_OUTLINE_EVEN_ODD_FILL;
    out.pixels.resize(nearest.size());
    std::vector<std::vector<std::pair<float, int>>> crossings(out.height);
    for (const auto& [a, b] : tracer.edges) {
        const int way = a.y < b.y ? 1 : -1;
        const auto& [from, to] = way > 0 ? std::pair{a, b} : std::pair{b, a};
        for (int y = std::max(0, int(std::ceil(from.y - .5f))); y < h && float(y) + .5f < to.y; ++y)
            crossings[std::size_t(y)].emplace_back(from.x + (float(y) + .5f - from.y) * (to.x - from.x) / (to.y - from.y), way);
    }
    for (int y = 0; y < h; ++y) {
        auto& row = crossings[std::size_t(y)];
        std::sort(row.begin(), row.end());
        int around = 0;
        auto next = row.begin();
        for (int x = 0; x < w; ++x) {
            for (; next != row.end() && next->first <= float(x) + .5f; ++next) around += next->second;
            const auto at = std::size_t(y) * std::size_t(w) + std::size_t(x);
            const bool inside = evenOdd ? around & 1 : around != 0;
            const int far = int(std::sqrt(nearest[at]) / reach * 128);
            out.pixels[at] = std::uint8_t(inside ? 128 + std::min(far, 127) : 128 - far);
        }
    }
    return out;
}
}  // namespace haniya::text
