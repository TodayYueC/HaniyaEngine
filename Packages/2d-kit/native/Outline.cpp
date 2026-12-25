// From cells to the lines around them, for physics, light and whoever else needs them.
#include "Maps.hpp"
#include <algorithm>

namespace kit {
namespace {
struct Corner { std::int64_t x, y; bool operator==(const Corner&) const = default; };
struct CornerHash { std::size_t operator()(Corner c) const noexcept { return std::size_t(std::uint64_t(c.x) * 0x9e3779b97f4a7c15ull ^ std::uint64_t(c.y) * 0xc2b2ae3d27d4eb4full); } };
}

void chain(std::vector<std::pair<V2, V2>>& edges, float grain, std::vector<float>& out) {
    // Corners that are the same up to rounding are one.
    const auto corner = [&](V2 p) { return Corner{std::llround(double(p.x) / grain), std::llround(double(p.y) / grain)}; };
    struct Edge { Corner a, b; V2 from, to; bool gone; };
    std::vector<Edge> all;
    std::unordered_map<Corner, std::vector<std::uint32_t>, CornerHash> starts;
    all.reserve(edges.size()), starts.reserve(edges.size());
    for (const auto& [a, b] : edges) {
        const Edge e{corner(a), corner(b), a, b, false};
        if (e.a == e.b) continue;
        // Two that go there and back lie between things that touch.
        bool met = false;
        if (const auto back = starts.find(e.b); back != starts.end())
            for (const auto i : back->second)
                if (!all[i].gone && all[i].b == e.a) {
                    all[i].gone = met = true;
                    break;
                }
        if (met) continue;
        starts[e.a].push_back(std::uint32_t(all.size()));
        all.push_back(e);
    }
    std::unordered_map<Corner, int, CornerHash> ends;
    for (const auto& e : all) if (!e.gone) ++ends[e.b];
    const auto next = [&](const Edge& e) -> Edge* {
        const auto found = starts.find(e.b);
        if (found == starts.end()) return nullptr;
        Edge* best = nullptr;
        double sharpest = -4;
        const double dx = double(e.b.x - e.a.x), dy = double(e.b.y - e.a.y);
        for (const auto i : found->second) {
            auto& o = all[i];
            if (o.gone) continue;
            // The sharpest turn to the left stays with the same thing where two touch at a corner.
            const double ox = double(o.b.x - o.a.x), oy = double(o.b.y - o.a.y), turn = std::atan2(dx * oy - dy * ox, dx * ox + dy * oy);
            if (turn > sharpest) sharpest = turn, best = &o;
        }
        return best;
    };
    const auto straight = [](const Edge& e, const Edge& o) {
        const auto ex = e.b.x - e.a.x, ey = e.b.y - e.a.y, ox = o.b.x - o.a.x, oy = o.b.y - o.a.y;
        return ex * oy == ey * ox && ex * ox + ey * oy > 0;
    };
    const auto follow = [&](std::size_t first) {
        std::vector<const Edge*> line;
        for (auto* e = &all[first]; e; e = next(*e)) {
            e->gone = true, line.push_back(e);
            if (e->b == all[first].a && !(starts.at(e->b).size() > 1 && next(*e))) break;
        }
        const bool closed = line.back()->b == line.front()->a;
        std::vector<V2> points;
        for (std::size_t i = 0; i < line.size(); ++i) {
            const auto* before = i ? line[i - 1] : closed ? line.back() : nullptr;
            if (!before || !straight(*before, *line[i])) points.push_back(line[i]->from);
        }
        if (!closed) points.push_back(line.back()->to);
        out.push_back(closed ? -float(points.size()) : float(points.size()));
        for (const auto& p : points) out.push_back(p.x), out.push_back(p.y);
    };
    for (std::size_t i = 0; i < all.size(); ++i)  // Open lines first, from where they begin.
        if (!all[i].gone && !ends.contains(all[i].a)) follow(i);
    for (std::size_t i = 0; i < all.size(); ++i) if (!all[i].gone) follow(i);
}

bool Maps::solid(const Map& m, Point p, std::span<const std::uint32_t> layers, bool light) const {
    const auto here = [&](std::uint32_t layer) {
        const auto c = m.get(layer, p);
        if (c == kEmpty) return false;
        const auto& k = kind(m, c);
        return light ? k.opaque : k.solid;
    };
    if (layers.empty()) {
        for (std::uint32_t i = 0; i < m.layers.size(); ++i) if (here(i)) return true;
        return false;
    }
    return std::ranges::any_of(layers, here);
}

namespace {
// The corners of what is solid in a cell, as its tile lies there.
std::vector<V2> cornersOf(const Map& m, Point p, Cell c, const TileKind& k) {
    std::vector<V2> out;
    for (auto v : k.shape) {
        if (c & kSwapBit) v = {-v.y, -v.x};
        if (c & kFlipXBit) v.x = -v.x;
        if (c & kFlipYBit) v.y = -v.y;
        out.push_back(m.middle(p) + V2{v.x * m.width, v.y * m.height});
    }
    if (bool(c & kSwapBit) != (bool(c & kFlipXBit) != bool(c & kFlipYBit))) std::ranges::reverse(out);
    return out;
}
// Adds a line in pieces that end where the corners of the neighbour lie on it, so that what touches takes each other away.
void cutLine(V2 a, V2 b, std::span<const V2> corners, float grain, std::vector<std::pair<V2, V2>>& out) {
    std::vector<std::pair<float, V2>> on;
    const V2 along = b - a;
    const float length = dot(along, along);
    for (const auto c : corners) {
        const float t = dot(c - a, along) / length;
        if (t > 0.001f && t < 0.999f && std::abs(cross(c - a, along)) < grain * std::sqrt(length)) on.emplace_back(t, c);
    }
    std::ranges::sort(on, {}, &std::pair<float, V2>::first);
    for (const auto& [t, c] : on) out.emplace_back(a, c), a = c;
    out.emplace_back(a, b);
}
}

void Maps::edges(const Map& m, std::span<const std::uint32_t> layers, Point p, bool light, const std::vector<V2>& outline, std::vector<std::pair<V2, V2>>& out, std::optional<std::array<int, 4>> box) const {
    struct Found { const TileKind* kind = nullptr; Cell cell = kEmpty; };
    // A cell that is solid in one layer and has a shape in another is solid.
    const auto look = [&](Point q) {
        Found shaped;
        if (box && (q.x < (*box)[0] || q.y < (*box)[1] || q.x >= (*box)[2] || q.y >= (*box)[3])) return shaped;
        for (std::uint32_t i = 0; i < (layers.empty() ? m.layers.size() : layers.size()); ++i) {
            const auto c = m.get(layers.empty() ? i : layers[i], q);
            if (c == kEmpty) continue;
            const auto& k = kind(m, c);
            if (!(light ? k.opaque : k.solid)) continue;
            if (k.shape.empty()) return Found{&k, c};
            if (!shaped.kind) shaped = {&k, c};
        }
        return shaped;
    };
    const auto own = look(p);
    if (!own.kind) return;
    const auto at = m.middle(p);
    const float grain = std::min(m.width, m.height) / 1024;
    if (own.kind->shape.empty()) {
        for (int i = 0; i < int(outline.size()); ++i) {
            const auto q = m.across(p, i);
            const auto beside = look(q);
            if (beside.kind && beside.kind->shape.empty()) continue;
            cutLine(at + outline[std::size_t(i)], at + outline[(std::size_t(i) + 1) % outline.size()], beside.kind ? cornersOf(m, q, beside.cell, *beside.kind) : std::vector<V2>{}, grain, out);
        }
        return;
    }
    std::vector<V2> corners;  // Of the shapes around it.
    for (int i = 0; i < int(outline.size()); ++i) {
        const auto q = m.across(p, i);
        if (const auto beside = look(q); beside.kind && !beside.kind->shape.empty()) {
            const auto more = cornersOf(m, q, beside.cell, *beside.kind);
            corners.insert(corners.end(), more.begin(), more.end());
        } else if (beside.kind) for (const auto v : outline) corners.push_back(m.middle(q) + v);
    }
    const auto points = cornersOf(m, p, own.cell, *own.kind);
    for (std::size_t i = 0; i < points.size(); ++i) cutLine(points[i], points[(i + 1) % points.size()], corners, grain, out);
}

void Maps::outlines(const Map& m, std::span<const std::uint32_t> layers, std::optional<std::array<int, 4>> box, std::vector<float>& out) const {
    const auto outline = m.outline();
    std::vector<std::pair<V2, V2>> found;
    // Cells in the order of the map, so that the same map gives the same lines.
    std::vector<Point> places;
    for (std::uint32_t i = 0; i < m.layers.size(); ++i)
        if (layers.empty() || std::ranges::find(layers, i) != layers.end())
            for (const auto& [at, piece] : m.layers[i].pieces) if (piece.count) places.push_back(at);
    std::ranges::sort(places);
    places.erase(std::unique(places.begin(), places.end()), places.end());
    for (const auto at : places)
        for (int y = 0; y < kSide; ++y)
            for (int x = 0; x < kSide; ++x) edges(m, layers, {at.x * kSide + x, at.y * kSide + y}, false, outline, found, box);
    chain(found, std::min(m.width, m.height) / 1024, out);
}

const std::vector<std::pair<V2, V2>>& Maps::lightEdges(Map& m, std::uint32_t layer, Point at, Piece& p) {
    std::uint32_t edits = 1;
    for (int y = -1; y <= 1; ++y)
        for (int x = -1; x <= 1; ++x)
            if (const auto it = m.layers[layer].pieces.find({at.x + x, at.y + y}); it != m.layers[layer].pieces.end()) edits += it->second.edits * 9 + 1;
    if (p.edgesOf == edits) return p.edges;
    p.edgesOf = edits, p.edges.clear();
    const auto outline = m.outline();
    std::vector<std::pair<V2, V2>> found;
    const std::uint32_t only[]{layer};
    for (int y = 0; y < kSide; ++y)
        for (int x = 0; x < kSide; ++x) edges(m, only, {at.x * kSide + x, at.y * kSide + y}, true, outline, found);
    std::vector<float> lines;
    chain(found, std::min(m.width, m.height) / 1024, lines);
    for (std::size_t i = 0; i < lines.size();) {
        const auto count = std::size_t(std::abs(lines[i]));
        const auto* points = reinterpret_cast<const V2*>(&lines[i + 1]);
        for (std::size_t k = 0; k + 1 < count; ++k) p.edges.emplace_back(points[k], points[k + 1]);
        if (lines[i] < 0) p.edges.emplace_back(points[count - 1], points[0]);
        i += 1 + count * 2;
    }
    return p.edges;
}
}
