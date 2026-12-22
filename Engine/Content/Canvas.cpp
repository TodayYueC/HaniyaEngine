#include <haniya/content/Canvas.hpp>
#include <algorithm>
#include <cmath>

namespace haniya::content::canvas {
namespace {
// Signed area coverage. Each cell holds how much the winding changes there, so a running sum
// along a row gives the exact covered part of every pixel, whatever the number of edges.
class Coverage {
public:
    Coverage(std::uint32_t width, std::uint32_t height, const Path& path) {
        double left = width, top = height, right = 0, bottom = 0;
        for (const auto& line : path)
            for (auto p : line.points) {
                left = std::min(left, p.x), right = std::max(right, p.x);
                top = std::min(top, p.y), bottom = std::max(bottom, p.y);
            }
        x0 = std::uint32_t(std::clamp(std::floor(left), 0., double(width)));
        y0 = std::uint32_t(std::clamp(std::floor(top), 0., double(height)));
        x1 = std::uint32_t(std::clamp(std::ceil(right), double(x0), double(width)));
        y1 = std::uint32_t(std::clamp(std::ceil(bottom), double(y0), double(height)));
        if (x0 == x1 || y0 == y1) return;
        stride_ = x1 - x0 + 2;
        cells_.assign(stride_ * (y1 - y0), 0);
        for (const auto& line : path)
            for (std::size_t i = 0; i < line.points.size(); ++i)
                edge(line.points[i], line.points[(i + 1) % line.points.size()]);
    }

    // Calls visit(x, y, coverage) for every covered pixel, row by row.
    template<class F> void each(bool evenOdd, F&& visit) const {
        if (cells_.empty()) return;
        for (std::uint32_t y = y0; y < y1; ++y) {
            const float* row = cells_.data() + stride_ * (y - y0);
            double sum = 0;
            for (std::uint32_t x = x0; x < x1; ++x) {
                sum += row[x - x0];
                double cover = std::abs(sum);
                if (evenOdd) {
                    cover = std::fmod(cover, 2);
                    if (cover > 1) cover = 2 - cover;
                }
                if (cover > 1 / 512.) visit(x, y, float(std::min(cover, 1.)));
            }
        }
    }

private:
    void edge(Point a, Point b) {
        if (a.y == b.y) return;
        a.x -= x0, b.x -= x0, a.y -= y0, b.y -= y0;
        const double sign = a.y < b.y ? 1 : -1;
        if (sign < 0) std::swap(a, b);
        const double height = y1 - y0, slope = (b.x - a.x) / (b.y - a.y);
        const double from = std::max(a.y, 0.), to = std::min(b.y, height);
        for (double y = from; y < to;) {
            const auto row = std::size_t(y);
            const double next = std::min(std::floor(y) + 1, to);
            span(cells_.data() + stride_ * row, a.x + (y - a.y) * slope, a.x + (next - a.y) * slope, (next - y) * sign);
            y = next;
        }
    }

    // Part of an edge inside one row: it goes from xa to xb while covering `height` of the row.
    void span(float* row, double xa, double xb, double height) {
        if (xa > xb) std::swap(xa, xb);
        const double width = x1 - x0;
        if (xb <= 0) {
            row[0] += float(height);
            return;
        }
        if (xa >= width) return;
        if (xa < 0 || xb > width) {  // Split at the borders; what is left of them still covers the row.
            const double perX = height / (xb - xa);
            if (xa < 0) {
                row[0] += float(-xa * perX);
                height += xa * perX;
                xa = 0;
            }
            if (xb > width) {
                height -= (xb - width) * perX;
                xb = width;
            }
            if (xa >= xb) return;
        }
        const auto first = std::size_t(xa);
        const auto last = std::max(first, std::size_t(std::ceil(xb)) - (xb > 0 ? 1 : 0));
        if (first == last) {
            const double right = (xa + xb) / 2 - double(first);  // Covered part lies right of the edge.
            row[first] += float(height * (1 - right));
            row[first + 1] += float(height * right);
            return;
        }
        const double perX = height / (xb - xa);
        double carried = 0;  // Winding already handed to earlier cells.
        for (std::size_t x = first; x <= last; ++x) {
            const double l = std::max(xa, double(x)), r = std::min(xb, double(x + 1));
            const double part = (r - l) * perX, inside = part * (double(x + 1) - (l + r) / 2);
            const double total = (l - xa) * perX + inside;  // Coverage of this pixel by this edge.
            row[x] += float(total - carried);
            carried = total;
        }
        row[last + 1] += float(height - carried);
    }

    std::uint32_t x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    std::size_t stride_ = 0;
    std::vector<float> cells_;
};

using Color = std::array<float, 4>;

Color sample(const std::vector<Stop>& stops, double t) {
    const auto next = std::upper_bound(stops.begin(), stops.end(), t, [](double v, const Stop& s) { return v < s.offset; });
    if (next == stops.begin()) return stops.front().color;
    if (next == stops.end()) return stops.back().color;
    const auto& a = *std::prev(next);
    const float k = float((t - a.offset) / (next->offset - a.offset));
    Color c;
    for (int i = 0; i < 4; ++i) c[i] = a.color[i] + (next->color[i] - a.color[i]) * k;
    return c;
}

// Position along a gradient between two circles, or NaN outside of it.
double radial(const Paint& p, Point at) {
    const double dx = p.to.x - p.from.x, dy = p.to.y - p.from.y, dr = p.toRadius - p.fromRadius;
    const double px = at.x - p.from.x, py = at.y - p.from.y;
    const double a = dx * dx + dy * dy - dr * dr, b = px * dx + py * dy + p.fromRadius * dr;
    const double c = px * px + py * py - p.fromRadius * p.fromRadius;
    const auto valid = [&](double t) { return p.fromRadius + t * dr >= 0; };
    if (a == 0) {
        const double t = c / (2 * b);
        return b != 0 && valid(t) ? t : std::nan("");
    }
    const double root = b * b - a * c;
    if (root < 0) return std::nan("");
    const double s = std::sqrt(root), high = std::max((b + s) / a, (b - s) / a), low = std::min((b + s) / a, (b - s) / a);
    return valid(high) ? high : valid(low) ? low : std::nan("");
}

// Bilinear with clamped edges, weighted by alpha so that transparent texels do not bleed.
Color sample(const Picture& picture, Point at) {
    const double x = at.x * picture.width - .5, y = at.y * picture.height - .5;
    const double fx = std::floor(x), fy = std::floor(y);
    const auto texel = [&](double cx, double cy) {
        const auto ix = std::size_t(std::clamp(cx, 0., picture.width - 1.)), iy = std::size_t(std::clamp(cy, 0., picture.height - 1.));
        return picture.pixels.data() + (iy * picture.width + ix) * 4;
    };
    Color sum{};
    for (int j = 0; j < 2; ++j)
        for (int i = 0; i < 2; ++i) {
            const auto* t = texel(fx + i, fy + j);
            const float weight = float((i ? x - fx : 1 - (x - fx)) * (j ? y - fy : 1 - (y - fy))) * (t[3] / 255.f);
            for (int k = 0; k < 3; ++k) sum[k] += weight * (t[k] / 255.f);
            sum[3] += weight;
        }
    if (sum[3] > 0)
        for (int k = 0; k < 3; ++k) sum[k] /= sum[3];
    return sum;
}

std::uint8_t byte(float v) { return std::uint8_t(std::clamp(v, 0.f, 1.f) * 255.f + .5f); }

void blend(std::uint8_t* pixel, const Color& c, float alpha) {
    if (alpha <= 0) return;
    if (alpha >= 1) {
        for (int k = 0; k < 3; ++k) pixel[k] = byte(c[k]);
        pixel[3] = 255;
        return;
    }
    const float under = pixel[3] / 255.f * (1 - alpha), out = alpha + under;
    for (int k = 0; k < 3; ++k) pixel[k] = byte((c[k] * alpha + pixel[k] / 255.f * under) / out);
    pixel[3] = byte(out);
}
}

void fill(const Surface& s, const Path& path, const Paint& paint, bool evenOdd) {
    const Coverage coverage(s.width, s.height, path);
    const auto draw = [&](auto&& colorAt) {
        coverage.each(evenOdd, [&](std::uint32_t x, std::uint32_t y, float cover) {
            const auto index = std::size_t(y) * s.width + x;
            if (!s.clip.empty()) cover *= s.clip[index] / 255.f;
            colorAt(s.pixels.data() + index * 4, x, y, cover * s.alpha);
        });
    };
    using Kind = Paint::Kind;
    if (paint.kind == Kind::Solid)
        return draw([&](std::uint8_t* pixel, auto, auto, float alpha) { blend(pixel, paint.color, alpha * paint.color[3]); });
    if (paint.kind == Kind::Erase)
        return draw([&](std::uint8_t* pixel, auto, auto, float alpha) {
            pixel[3] = byte(pixel[3] / 255.f * (1 - alpha));
            if (!pixel[3]) pixel[0] = pixel[1] = pixel[2] = 0;
        });
    const auto back = paint.matrix.inverse();
    if (!back) return;
    draw([&](std::uint8_t* pixel, std::uint32_t x, std::uint32_t y, float alpha) {
        const Point at = (*back)({x + .5, y + .5});
        Color c;
        if (paint.kind == Kind::Picture) {
            c = sample(paint.picture, at);
        } else {
            double t;
            if (paint.kind == Kind::Linear) {
                const double dx = paint.to.x - paint.from.x, dy = paint.to.y - paint.from.y;
                t = ((at.x - paint.from.x) * dx + (at.y - paint.from.y) * dy) / (dx * dx + dy * dy);
            } else t = radial(paint, at);
            if (std::isnan(t)) return;  // As on an HTML canvas, nothing is painted outside of the cone.
            c = sample(paint.stops, t);
        }
        blend(pixel, c, alpha * c[3]);
    });
}

std::vector<std::uint8_t> mask(std::uint32_t width, std::uint32_t height, const Path& path, bool evenOdd, std::span<const std::uint8_t> within) {
    std::vector<std::uint8_t> out(std::size_t(width) * height);
    Coverage(width, height, path).each(evenOdd, [&](std::uint32_t x, std::uint32_t y, float cover) {
        const auto index = std::size_t(y) * width + x;
        out[index] = byte(within.empty() ? cover : cover * (within[index] / 255.f));
    });
    return out;
}
}
