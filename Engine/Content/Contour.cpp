#include "Contour.hpp"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <set>

namespace haniya::content {
namespace {
Error invalid(std::size_t ring, const char* message) {
    return {ErrorCode::InvalidValue, "rings[" + std::to_string(ring + 1) + "]", message};
}

// Sign of an exact sum: the running total is kept as parts that do not overlap (Shewchuk).
int signOfSum(const std::array<double, 6>& terms) {
    std::array<double, 6> parts{};
    std::size_t count = 0;
    for (double x : terms) {
        std::size_t kept = 0;
        for (std::size_t i = 0; i < count; ++i) {
            const double y = parts[i], sum = x + y, tail = sum - x;
            const double error = (x - (sum - tail)) + (y - tail);
            if (error != 0) parts[kept++] = error;
            x = sum;
        }
        if (x != 0) parts[kept++] = x;
        count = kept;
    }
    return !count ? 0 : parts[count - 1] > 0 ? 1 : -1;
}

// 1 when c lies left of the line from a to b, -1 when right of it, 0 when exactly on it.
int side(Point a, Point b, Point c) {
    const double l = (b[0] - a[0]) * (c[1] - a[1]), r = (b[1] - a[1]) * (c[0] - a[0]);
    const double value = l - r;
    if (std::abs(value) > 4e-16 * (std::abs(l) + std::abs(r))) return value > 0 ? 1 : -1;
    return signOfSum({b[0] * c[1], -b[0] * a[1], -a[0] * c[1], -b[1] * c[0], b[1] * a[0], a[1] * c[0]});
}

bool touches(Point a, Point b, Point c, Point d) {
    for (unsigned axis : {0u, 1u})
        if (std::max(a[axis], b[axis]) < std::min(c[axis], d[axis]) ||
            std::max(c[axis], d[axis]) < std::min(a[axis], b[axis])) return false;
    return side(a, b, c) * side(a, b, d) <= 0 && side(c, d, a) * side(c, d, b) <= 0;
}

// Shamos and Hoey's sweep. Vertices are visited from left to right (then upwards) while the edges
// crossing the sweep line stay sorted from bottom to top. Two edges can only meet after having
// been neighbours in that order, so testing neighbours finds the first contact.
class Sweep {
public:
    explicit Sweep(const std::vector<Ring>& rings) : active_(Below{this}) {
        std::size_t total = 0;
        for (const auto& ring : rings) total += ring.size();
        vertices_.reserve(total);
        for (std::size_t k = 0; k < rings.size(); ++k) {
            const auto first = std::uint32_t(vertices_.size()), n = std::uint32_t(rings[k].size());
            for (std::uint32_t i = 0; i < n; ++i)
                vertices_.push_back({rings[k][i], first + (i + 1) % n, first + (i + n - 1) % n, std::uint32_t(k)});
        }
        where_.assign(total, active_.end());
        checked_.assign(rings.size(), false);
    }

    Status run() {
        std::vector<std::uint32_t> order(vertices_.size());
        for (std::uint32_t i = 0; i < order.size(); ++i) order[i] = i;
        std::sort(order.begin(), order.end(), [&](auto a, auto b) { return vertices_[a].at < vertices_[b].at; });
        for (std::size_t i = 1; i < order.size(); ++i)
            if (vertices_[order[i - 1]].at == vertices_[order[i]].at) return contact(order[i - 1], order[i]);
        for (const auto v : order) {
            const std::array<std::uint32_t, 2> edges{vertices_[v].previous, v};  // Edge i leaves vertex i.
            for (const auto e : edges)
                if (right(e) == v)
                    if (auto error = remove(e)) return error;
            for (const auto e : edges)
                if (left(e) == v)
                    if (auto error = insert(e)) return error;
        }
        return {};
    }

private:
    struct Vertex {
        Point at;
        std::uint32_t next, previous, ring;
    };
    struct Below {
        Sweep* sweep;
        bool operator()(std::uint32_t a, std::uint32_t b) const { return sweep->below(a, b); }
    };
    using Active = std::set<std::uint32_t, Below>;

    bool forward(std::uint32_t e) const { return vertices_[e].at < vertices_[vertices_[e].next].at; }
    std::uint32_t left(std::uint32_t e) const { return forward(e) ? e : vertices_[e].next; }
    std::uint32_t right(std::uint32_t e) const { return forward(e) ? vertices_[e].next : e; }
    Point at(std::uint32_t v) const { return vertices_[v].at; }

    bool below(std::uint32_t a, std::uint32_t b) {
        const auto al = left(a), bl = left(b);
        if (al == bl) return side(at(bl), at(right(b)), at(right(a))) < 0;
        const bool later = at(bl) < at(al);  // a starts after b, so its start can be placed against b.
        const int s = later ? side(at(bl), at(right(b)), at(al)) : -side(at(al), at(right(a)), at(bl));
        if (!s) met_ = {a, b};
        return s < 0;
    }

    Status contact(std::uint32_t a, std::uint32_t b) const {
        const auto ka = vertices_[a].ring, kb = vertices_[b].ring;
        return invalid(std::max(ka, kb), ka == kb ? "self-intersection" : "contours touch or intersect");
    }

    Status neighbours(std::uint32_t a, std::uint32_t b) const {
        if (vertices_[a].next == b || vertices_[b].next == a) return {};  // They share a corner, no more.
        if (touches(at(a), at(vertices_[a].next), at(b), at(vertices_[b].next))) return contact(a, b);
        return {};
    }

    Status insert(std::uint32_t e) {
        met_.reset();
        const auto it = active_.insert(e).first;
        if (met_) return contact(met_->first, met_->second);
        where_[e] = it;
        const bool lowest = it == active_.begin();
        if (!lowest)
            if (auto error = neighbours(*std::prev(it), e)) return error;
        if (std::next(it) != active_.end())
            if (auto error = neighbours(e, *std::next(it))) return error;
        const auto ring = vertices_[e].ring;
        if (!checked_[ring]) {
            // The leftmost corner of a ring: what lies just below tells what surrounds it.
            checked_[ring] = true;
            if (ring) {
                const bool solid = !lowest && forward(*std::prev(it));  // Solid lies left of, so above, a forward edge.
                if (!solid) {
                    const bool inHole = !lowest && vertices_[*std::prev(it)].ring;
                    return invalid(ring, inHole ? "nested holes" : "hole outside outer contour");
                }
            }
        }
        return {};
    }

    Status remove(std::uint32_t e) {
        const auto it = active_.erase(where_[e]);
        if (it != active_.end() && it != active_.begin()) return neighbours(*std::prev(it), *it);
        return {};
    }

    std::vector<Vertex> vertices_;
    std::optional<std::pair<std::uint32_t, std::uint32_t>> met_;
    Active active_;
    std::vector<Active::iterator> where_;
    std::vector<bool> checked_;
};
}

Result<std::vector<Ring>> prepareContours(std::span<const Contour> input) {
    if (input.empty()) return invalid(0, "expected outer contour");
    std::size_t total = 0;
    std::vector<Ring> rings;
    rings.reserve(input.size());
    for (std::size_t k = 0; k < input.size(); ++k) {
        const auto n = input[k].size();
        if (n < 3) return invalid(k, "expected at least three points");
        total += n;
        if (total > UINT32_MAX / 6) return Error{ErrorCode::OutOfRange, "rings", "more points than a mesh with 32-bit indices can hold"};
        Ring all, ring;
        all.reserve(n);
        for (auto p : input[k]) {
            if (!std::isfinite(p.x) || !std::isfinite(p.y)) return invalid(k, "coordinates must be finite");
            all.push_back({p.x, p.y});
        }
        ring.reserve(n);
        for (std::size_t i = 0; i < n; ++i) {
            const auto a = all[(i + n - 1) % n], b = all[i], c = all[(i + 1) % n];
            if (a == b) return invalid(k, "repeated point");
            if (side(a, b, c)) ring.push_back(b);
            else if ((b[0] - a[0]) * (c[0] - b[0]) + (b[1] - a[1]) * (c[1] - b[1]) <= 0) return invalid(k, "contour doubles back on itself");
        }
        // The turn at an extreme corner gives the direction even when the area underflows.
        const auto low = std::size_t(std::min_element(ring.begin(), ring.end()) - ring.begin()), m = ring.size();
        const bool counterClockwise = side(ring[(low + m - 1) % m], ring[low], ring[(low + 1) % m]) > 0;
        if (counterClockwise != (k == 0)) std::reverse(ring.begin(), ring.end());
        rings.push_back(std::move(ring));
    }
    if (auto error = Sweep(rings).run()) {
        // A ring that crosses itself usually meets the others too. Name the cause, not the consequence.
        for (std::size_t k = 0; k < rings.size() && rings.size() > 1; ++k) {
            const std::vector<Ring> alone{rings[k]};
            if (Sweep(alone).run()) return invalid(k, "self-intersection");
        }
        return *error;
    }
    return rings;
}
}
