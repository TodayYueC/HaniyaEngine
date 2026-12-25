#pragma once
// What characters walk on and what is in their way, and the piece of a navigation mesh that is made of it.
#include <haniya/ext_table.hpp>
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <map>
#include <string>
#include <vector>

namespace nav {
using haniya::ext::wrong;
using Entity = std::uint64_t;

struct V3 {
    float x = 0, y = 0, z = 0;
    bool operator==(const V3&) const = default;
};
inline V3 operator+(V3 a, V3 b) noexcept { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline V3 operator-(V3 a, V3 b) noexcept { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline V3 operator*(V3 a, float s) noexcept { return {a.x * s, a.y * s, a.z * s}; }
inline float dot(V3 a, V3 b) noexcept { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline float length(V3 a) noexcept { return std::sqrt(dot(a, a)); }
inline float flat(V3 a) noexcept { return std::sqrt(a.x * a.x + a.z * a.z); }

struct Box {
    V3 low{1e30f, 1e30f, 1e30f}, high{-1e30f, -1e30f, -1e30f};
    bool empty() const noexcept { return low.x > high.x; }
    void add(V3 p) noexcept {
        low = {std::min(low.x, p.x), std::min(low.y, p.y), std::min(low.z, p.z)};
        high = {std::max(high.x, p.x), std::max(high.y, p.y), std::max(high.z, p.z)};
    }
    void add(const Box& b) noexcept { if (!b.empty()) add(b.low), add(b.high); }
    // Seen from above.
    bool meets(const Box& b) const noexcept { return low.x <= b.high.x && high.x >= b.low.x && low.z <= b.high.z && high.z >= b.low.z; }
};

struct Hash {
    std::uint64_t value = 0xcbf29ce484222325ull;
    void add(const void* data, std::size_t size) noexcept;
    template<class T> void add(const T& v) noexcept { static_assert(std::is_trivially_copyable_v<T>); add(&v, sizeof(v)); }
};

// Recast has 63 kinds of ground. The plain one is the last; names take the others.
constexpr std::uint8_t kBlocked = 0, kPlain = 63;

// Triangles in the world. They never change; another shape is another source.
struct Source {
    std::vector<V3> points;
    std::vector<std::uint32_t> indices;
    std::uint8_t area = kPlain;
    bool solid = false;  // Nobody stands on it.
    Box bounds;
    std::uint64_t hash = 0;
    void finish();  // Bounds, hash and the grid, after the triangles are there.
    template<class Each> void near(const Box& box, Each&& each) const {  // Every triangle that may be there, once, in their order.
        if (!bounds.meets(box)) return;
        const auto [x0, x1] = columns(box.low.x, box.high.x, 0);
        const auto [z0, z1] = columns(box.low.z, box.high.z, 2);
        std::vector<std::uint32_t> found;
        for (int z = z0; z <= z1; ++z)
            for (int x = x0; x <= x1; ++x)
                for (auto i = starts_[std::size_t(z * across_ + x)]; i < starts_[std::size_t(z * across_ + x) + 1]; ++i) found.push_back(cells_[i]);
        std::sort(found.begin(), found.end());
        found.erase(std::unique(found.begin(), found.end()), found.end());
        for (const auto t : found) each(t);
    }

private:
    std::pair<int, int> columns(float from, float to, int axis) const noexcept;
    int across_ = 1;       // The grid has as many rows and columns.
    float cell_[3]{};      // Size of a cell, by axis.
    std::vector<std::uint32_t> starts_, cells_;
};

// An upright shape that changes the ground within, or takes it away.
struct Mark {
    std::vector<V3> outline;  // Convex, seen from above; y is not used.
    float low = 0, high = 0;
    std::uint8_t area = kBlocked;
    Box bounds;
    std::uint64_t hash = 0;
    void finish(const std::vector<V3>& corners);  // Around these.
};

// A way that is no ground: a jump, a ladder, a door between two places.
struct Way {
    Entity entity = 0;
    V3 from, to;
    float radius = 0.5f;
    bool both = false;
    std::uint8_t area = kPlain;
    std::uint64_t hash = 0;
    void finish();
};

struct Settings {
    float radius = 0.4f, height = 1.8f, climb = 0.4f, slope = 0.85f;  // Of the characters; the slope in radians.
    float cell = 0.15f, rise = 0.1f;  // Of what the ground is measured in, across and up.
    std::int32_t tile = 64;           // Cells along the side of a piece.
    float edge = 12, detail = 0.15f;  // How long edges may be, and how far off heights.
    std::int32_t smallest = 8;        // Islands of fewer cells across are left out.
    bool operator==(const Settings&) const = default;
    float side() const noexcept { return float(tile) * cell; }
    int border() const noexcept { return int(std::ceil(radius / cell)) + 3; }
    void check(const std::string& name) const;
};

// Ground that was measured before, while the game was built; more can come on top of it.
struct Measured {
    std::vector<std::uint8_t> packed;  // Column after column, as what is other than in the one before it.
    float bottom = 0, top = 0;
    std::uint64_t hash = 0;
};
struct Span {
    std::uint16_t low = 0, high = 0;
    std::uint8_t area = 0;
    bool operator==(const Span&) const = default;
};
std::vector<std::uint8_t> packColumns(const std::vector<std::vector<Span>>& columns);
std::vector<std::vector<Span>> unpackColumns(const std::vector<std::uint8_t>& packed, std::size_t count);
struct Baked {
    Measured ground;
    std::vector<std::uint8_t> bytes;  // The piece when nothing else is there.
};

// All that is there at one moment.
struct World {
    std::vector<std::shared_ptr<const Source>> sources;
    std::vector<std::shared_ptr<const Mark>> marks;
    std::vector<std::shared_ptr<const Way>> ways;
};

struct Piece {
    std::uint64_t hash = 0;                // Of what it was made of.
    bool same = false;                     // As before: there is nothing to do.
    std::vector<std::uint8_t> bytes;       // For Detour; none where nobody can stand.
    Measured measured;                     // Only when asked for.
};
// The piece (x, z) of a mesh. `before` is the hash of the one that is there.
Piece build(const Settings&, const World&, int x, int z, std::uint64_t before, const Baked* baked, bool keepMeasured);
// The box of a piece with what lies around it and matters to it.
Box around(const Settings&, int x, int z);
}
