// The shortest way from cell to cell.
#include "Maps.hpp"
#include <algorithm>
#include <queue>

namespace kit {
bool Maps::way(const Map& m, std::span<const std::uint32_t> layers, Point from, Point to, const Json& how, std::vector<float>& out) const {
    // The part of the world where tiles lie.
    Point low{1 << 30, 1 << 30}, high{-(1 << 30), -(1 << 30)};
    for (const auto& l : m.layers)
        for (const auto& [at, piece] : l.pieces) {
            if (!piece.count) continue;
            low = {std::min(low.x, at.x), std::min(low.y, at.y)}, high = {std::max(high.x, at.x + 1), std::max(high.y, at.y + 1)};
        }
    low = {low.x * kSide, low.y * kSide}, high = {high.x * kSide, high.y * kSide};
    const auto inside = [&](Point p) { return p.x >= low.x && p.y >= low.y && p.x < high.x && p.y < high.y; };
    if (!inside(from) || !inside(to)) return false;
    const auto width = std::size_t(high.x - low.x), height = std::size_t(high.y - low.y);
    const auto index = [&](Point p) { return std::size_t(p.y - low.y) * width + std::size_t(p.x - low.x); };

    const bool diagonal = m.shape != Shape::Hexagon && how.value("diagonal", true), empty = how.value("empty", true), near = how.value("near", false);
    ByName<float> prices;
    float cheapest = 1;
    if (how.contains("costs"))
        for (const auto& [kind, price] : how["costs"].items()) {
            const float p = price.is_null() ? INFINITY : price.get<float>();  // JSON has no word for what cannot be crossed.
            if (!(p > 0)) wrong("the cost of \"" + kind + "\" has to be above 0");
            prices[kind] = p, cheapest = std::min(cheapest, p);
        }
    ByName<bool> closed;  // Cells that the question itself closes: "x,y".
    if (how.contains("closed")) for (const auto& c : how["closed"]) closed[std::to_string(c[0].get<int>()) + "," + std::to_string(c[1].get<int>())] = true;
    std::vector<float> known(width * height, -1);  // What entering a cell costs; asked once.
    const auto price = [&](Point p) {
        auto& k = known[index(p)];
        if (k >= 0) return k;
        float most = 0;
        bool any = false;
        const auto look = [&](std::uint32_t layer) {
            const auto c = m.get(layer, p);
            if (c == kEmpty) return;
            any = true;
            const auto& tile = kind(m, c);
            if (tile.solid) most = INFINITY;
            else if (const auto it = prices.find(tile.kind); it != prices.end()) most = std::max(most, it->second);
        };
        if (layers.empty()) for (std::uint32_t i = 0; i < m.layers.size(); ++i) look(i);
        else for (const auto i : layers) look(i);
        if (!any && !empty) most = INFINITY;
        if (!closed.empty() && closed.contains(std::to_string(p.x) + "," + std::to_string(p.y))) most = INFINITY;
        return k = most == 0 ? 1 : most;
    };
    const float slant = std::sqrt(2.f);
    const auto left = [&](Point p) {  // Never more than what is left, so that the way is the shortest.
        const V2 d = m.middle(to) - m.middle(p);
        if (m.shape == Shape::Hexagon) return cheapest * std::max(std::abs(d.y) / ((m.height + m.side) / 2), std::abs(d.x) / m.width);
        const auto dx = float(std::abs(to.x - p.x)), dy = float(std::abs(to.y - p.y));
        return cheapest * (diagonal ? std::max(dx, dy) + (slant - 1) * std::min(dx, dy) : dx + dy);
    };
    struct Open { float whole, done; std::uint32_t at; };
    // Of ways that are as long, the one that is further; then by place, the same everywhere.
    const auto later = [](const Open& a, const Open& b) { return std::tuple{a.whole, -a.done, a.at} > std::tuple{b.whole, -b.done, b.at}; };
    std::priority_queue<Open, std::vector<Open>, decltype(later)> open(later);
    std::vector<float> best(width * height, INFINITY);
    std::vector<std::uint32_t> before(width * height, ~0u);
    const auto start = std::uint32_t(index(from));
    best[start] = 0, open.push({left(from), 0, start});
    auto closest = start;
    float distance = left(from);
    const auto edges = m.outline().size();
    while (!open.empty()) {
        const auto o = open.top();
        open.pop();
        if (o.done > best[o.at]) continue;
        const Point p{low.x + int(o.at % width), low.y + int(o.at / width)};
        if (const float d = left(p); d < distance) distance = d, closest = o.at;
        if (p == to) break;
        const auto step = [&](Point q, float length) {
            if (!inside(q)) return;
            const float done = o.done + price(q) * length;
            const auto i = index(q);
            if (done < best[i]) best[i] = done, before[i] = o.at, open.push({done + left(q), done, std::uint32_t(i)});
        };
        if (m.shape == Shape::Hexagon) {
            for (int i = 0; i < int(edges); ++i) step(m.across(p, i), 1);
            continue;
        }
        bool free[4];
        constexpr Point to4[]{{0, -1}, {1, 0}, {0, 1}, {-1, 0}};
        for (int i = 0; i < 4; ++i) {
            const Point q{p.x + to4[i].x, p.y + to4[i].y};
            free[i] = inside(q) && price(q) < INFINITY;
            if (free[i]) step(q, 1);
        }
        if (diagonal)  // Not around a corner that is solid.
            for (int i = 0; i < 4; ++i)
                if (free[i] && free[(i + 1) % 4]) step({p.x + to4[i].x + to4[(i + 1) % 4].x, p.y + to4[i].y + to4[(i + 1) % 4].y}, slant);
    }
    const auto goal = std::uint32_t(index(to));
    const bool there = best[goal] < INFINITY;
    if (!there && !near) return false;
    std::vector<std::uint32_t> way;
    for (auto at = there ? goal : closest; at != ~0u; at = before[at]) way.push_back(at);
    std::ranges::reverse(way);
    out.push_back(there ? 1.f : 0.f), out.push_back(best[there ? goal : closest]);
    for (const auto at : way) out.push_back(float(low.x + int(at % width))), out.push_back(float(low.y + int(at / width)));
    return true;
}
}
