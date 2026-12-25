#include "Ground.hpp"
#include <algorithm>
#include <cstring>

namespace nav {
void Hash::add(const void* data, std::size_t size) noexcept {
    const auto* p = static_cast<const std::uint8_t*>(data);
    for (; size >= 8; size -= 8, p += 8) {
        std::uint64_t v;
        std::memcpy(&v, p, 8);
        value = (value ^ v) * 0x9e3779b97f4a7c15ull;
        value ^= value >> 29;
    }
    for (; size; --size) value = (value ^ *p++) * 0x100000001b3ull;
}

std::pair<int, int> Source::columns(float from, float to, int axis) const noexcept {
    const float low = axis ? bounds.low.z : bounds.low.x;
    const auto at = [&](float v) { return int(std::clamp((v - low) / cell_[axis], 0.f, float(across_ - 1))); };
    return {at(from), at(to)};
}

void Source::finish() {
    for (const auto& p : points) bounds.add(p);
    Hash h;
    h.add(points.data(), points.size() * sizeof(V3)), h.add(indices.data(), indices.size() * sizeof(std::uint32_t)), h.add(area), h.add(solid);
    hash = h.value;
    if (indices.empty()) return;
    const auto count = std::uint32_t(indices.size() / 3);
    across_ = std::clamp(int(std::sqrt(float(count) / 16)), 1, 512);
    cell_[0] = std::max((bounds.high.x - bounds.low.x) / float(across_), 1e-6f), cell_[2] = std::max((bounds.high.z - bounds.low.z) / float(across_), 1e-6f);
    // Counted first, then put in their places.
    starts_.assign(std::size_t(across_) * across_ + 1, 0);
    const auto cover = [&](std::uint32_t t, auto&& each) {
        Box b;
        for (int k = 0; k < 3; ++k) b.add(points[indices[t * 3 + std::uint32_t(k)]]);
        const auto [x0, x1] = columns(b.low.x, b.high.x, 0);
        const auto [z0, z1] = columns(b.low.z, b.high.z, 2);
        for (int z = z0; z <= z1; ++z)
            for (int x = x0; x <= x1; ++x) each(std::size_t(z * across_ + x));
    };
    for (std::uint32_t t = 0; t < count; ++t) cover(t, [&](std::size_t c) { ++starts_[c + 1]; });
    for (std::size_t i = 1; i < starts_.size(); ++i) starts_[i] += starts_[i - 1];
    cells_.resize(starts_.back());
    auto next = starts_;
    for (std::uint32_t t = 0; t < count; ++t) cover(t, [&](std::size_t c) { cells_[next[c]++] = t; });
}

void Mark::finish(const std::vector<V3>& corners) {
    for (const auto& p : corners) bounds.add(p);
    low = bounds.low.y, high = bounds.high.y;
    // Seen from above, by Andrew's monotone chain.
    auto all = corners;
    std::sort(all.begin(), all.end(), [](V3 a, V3 b) { return a.x != b.x ? a.x < b.x : a.z < b.z; });
    const auto left = [](V3 a, V3 b, V3 c) { return (b.x - a.x) * (c.z - a.z) - (b.z - a.z) * (c.x - a.x) > 1e-9f; };
    outline.clear();
    for (int side = 0; side < 2; ++side) {
        const auto first = outline.size();
        for (const auto& p : all) {
            while (outline.size() >= first + 2 && !left(outline[outline.size() - 2], outline.back(), p)) outline.pop_back();
            outline.push_back(p);
        }
        outline.pop_back();
        std::reverse(all.begin(), all.end());
    }
    Hash h;
    for (const auto& p : outline) h.add(p.x), h.add(p.z);
    h.add(low), h.add(high), h.add(area);
    hash = h.value;
}

void Way::finish() {
    Hash h;
    h.add(from), h.add(to), h.add(radius), h.add(both), h.add(area);
    hash = h.value;
}

void Settings::check(const std::string& name) const {
    const auto need = [&](bool fine, const char* what) { if (!fine) wrong("nav.mesh(\"" + name + "\"): " + what); };
    need(radius >= 0 && std::isfinite(radius), "radius is below 0");
    need(height > 0 && std::isfinite(height), "height must be above 0");
    need(climb >= 0 && climb < height, "climb must be from 0 to less than height");
    need(slope >= 0 && slope < 1.571f, "slope is in radians, from 0 to less than a right angle");
    need(cell > 0 && rise > 0, "cell and rise must be above 0");
    need(tile >= 16 && tile <= 1024, "tile is a number of cells from 16 to 1024");
    need(height / rise >= 3, "rise is too coarse for this height; a third of it is the most");
    need(edge >= 0 && detail >= 0 && smallest >= 0, "edge, detail and smallest are not below 0");
}

Box around(const Settings& s, int x, int z) {
    const float side = s.side(), more = float(s.border()) * s.cell;
    Box b;
    b.add(V3{float(x) * side - more, 0, float(z) * side - more}), b.add(V3{float(x + 1) * side + more, 0, float(z + 1) * side + more});
    return b;
}
}
