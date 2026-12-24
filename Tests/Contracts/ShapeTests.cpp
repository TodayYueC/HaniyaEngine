// M2-D geometry: contour validation at scale and against a brute-force reference, solids,
// merging, tangents, ray tests, and content graphs beyond the old node, depth and size caps.
#include <haniya/content/Graph.hpp>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <iostream>
#include <map>
#include <numbers>
#include <random>
#include <stdexcept>

namespace c = haniya::content;
namespace r = haniya::render;
using haniya::base::Vec3;
#define CHECK(...) do { if (!(__VA_ARGS__)) throw std::runtime_error(#__VA_ARGS__ " at " + std::to_string(__LINE__)); } while(false)

template<class T> T take(c::Result<T> result) {
    if (auto* e = std::get_if<c::Error>(&result)) throw std::runtime_error(e->path + ": " + e->message);
    return std::get<T>(std::move(result));
}
template<class T> std::string reason(const c::Result<T>& result) {
    if (auto* e = std::get_if<c::Error>(&result)) return e->message;
    return {};
}
void ok(c::Status status) {
    if (status) throw std::runtime_error(status->path + ": " + status->message);
}
bool has(const std::string& text, std::string_view part) { return text.find(part) != std::string::npos; }
// The fastest of three runs: what the work takes, without the pauses of a busy computer.
double seconds(auto&& work) {
    double best = 1e9;
    for (int i = 0; i < 3; ++i) {
        const auto from = std::chrono::steady_clock::now();
        work();
        best = std::min(best, std::chrono::duration<double>(std::chrono::steady_clock::now() - from).count());
    }
    return best;
}

c::Contour circle(std::size_t points, float radius, float x = 0, float y = 0, float wobble = 0) {
    c::Contour ring;
    for (std::size_t i = 0; i < points; ++i) {
        const double a = 2 * std::numbers::pi * double(i) / double(points), rad = radius * (1 + wobble * std::sin(a * 97));
        ring.push_back({float(x + rad * std::cos(a)), float(y + rad * std::sin(a))});
    }
    return ring;
}

// What the sweep must agree with: every pair of edges, on small integer coordinates.
bool simple(const std::vector<c::Contour>& rings) {
    struct Edge { std::array<long long, 4> p; std::size_t ring, index, count; };
    std::vector<Edge> edges;
    for (std::size_t k = 0; k < rings.size(); ++k)
        for (std::size_t i = 0; i < rings[k].size(); ++i) {
            const auto a = rings[k][i], b = rings[k][(i + 1) % rings[k].size()];
            edges.push_back({{(long long)a.x, (long long)a.y, (long long)b.x, (long long)b.y}, k, i, rings[k].size()});
        }
    const auto side = [](long long ax, long long ay, long long bx, long long by, long long cx, long long cy) {
        const auto v = (bx - ax) * (cy - ay) - (by - ay) * (cx - ax);
        return (v > 0) - (v < 0);
    };
    for (std::size_t i = 0; i < edges.size(); ++i)
        for (std::size_t j = i + 1; j < edges.size(); ++j) {
            const auto &e = edges[i], &f = edges[j];
            const bool next = e.ring == f.ring && f.index == e.index + 1, wrap = e.ring == f.ring && e.index == 0 && f.index + 1 == e.count;
            const auto [ax, ay, bx, by] = e.p;
            const auto [cx, cy, dx, dy] = f.p;
            if (next || wrap) {  // Neighbours may only share their corner.
                const auto px = next ? ax : bx, py = next ? ay : by, qx = next ? bx : ax, qy = next ? by : ay, sx = next ? dx : cx, sy = next ? dy : cy;
                if (side(px, py, qx, qy, sx, sy) == 0 && (px - qx) * (sx - qx) + (py - qy) * (sy - qy) >= 0) return false;
                continue;
            }
            if (std::max(ax, bx) < std::min(cx, dx) || std::max(cx, dx) < std::min(ax, bx) ||
                std::max(ay, by) < std::min(cy, dy) || std::max(cy, dy) < std::min(ay, by)) continue;
            if (side(ax, ay, bx, by, cx, cy) * side(ax, ay, bx, by, dx, dy) <= 0 && side(cx, cy, dx, dy, ax, ay) * side(cx, cy, dx, dy, bx, by) <= 0) return false;
        }
    return true;
}

void contours() {
    std::mt19937 random(7);
    std::size_t accepted = 0, rejected = 0;
    for (int round = 0; round < 60000; ++round) {
        const int n = 3 + int(random() % 6), size = 2 + int(random() % 12);
        c::Contour ring;
        for (int i = 0; i < n; ++i) ring.push_back({float(int(random() % unsigned(2 * size + 1)) - size), float(int(random() % unsigned(2 * size + 1)) - size)});
        const bool good = simple({ring});
        const auto result = c::polygon(std::span(&ring, 1));
        if (std::holds_alternative<r::MeshData>(result) != good)
            throw std::runtime_error("sweep disagrees with the reference in round " + std::to_string(round) + ": " + reason(result));
        ++(good ? accepted : rejected);
    }
    CHECK(accepted > 5000 && rejected > 5000);

    // Messages name the ring and the problem.
    const c::Contour outer{{0,0},{9,0},{9,9},{0,9}}, hole{{1,1},{4,1},{4,4},{1,4}};
    const auto why = [](std::vector<c::Contour> rings) { return reason(c::polygon(rings)); };
    CHECK(why({{{0,0},{1,1},{0,1},{1,0}}}) == "self-intersection");
    CHECK(why({outer, hole, {{.5f,2},{2,2},{2,3}}}) == "contours touch or intersect");
    CHECK(why({outer, hole, {{2,2},{3,2},{3,3}}}) == "nested holes");
    CHECK(why({outer, {{20,1},{21,1},{21,2}}}) == "hole outside outer contour");
    CHECK(why({outer, {{4,1},{9,3},{4,3}}}) == "contours touch or intersect");
    CHECK(why({{{0,0},{4,0},{2,0},{2,3}}}) == "contour doubles back on itself");
    CHECK(has(why({{{0,0},{1,0},{NAN,1}}}), "finite"));

    // Points on straight edges are fine now and change nothing.
    const auto plain = take(c::polygon(std::vector<c::Contour>{outer}, 1));
    const auto split = take(c::polygon(std::vector<c::Contour>{{{0,0},{3,0},{9,0},{9,9},{0,9},{0,5}}}, 1));
    CHECK(plain == split);

    // 200,000 points and 2,000 holes; the old limits were 2,048 points here and 131,072 in profiles.
    std::vector<c::Contour> big{circle(200000, 100, 0, 0, .001f)};
    const auto once = seconds([&] { CHECK(take(c::polygon(big)).positions.size() > 150000); });
    std::vector<c::Contour> sieve{circle(20000, 100)};
    for (int i = 0; i < 2000; ++i) sieve.push_back(circle(12, .5f, float(i % 50) * 2.5f - 61, float(i / 50) * 2.5f - 49));
    const auto holes = seconds([&] { CHECK(take(c::polygon(sieve, 2)).indices.size() > 100000); });
    // Doubling the points must not quadruple the time.
    std::vector<c::Contour> twice{circle(400000, 100, 0, 0, .001f)};
    const auto doubled = seconds([&] { (void)take(c::polygon(twice)); });
    std::cout << "contours: 200k points " << once << " s, 400k points " << doubled << " s, 2000 holes " << holes << " s\n";
    CHECK(doubled < 3.5 * once + .2);
}

// Every solid is closed, wound outwards, with unit normals facing out and uvs in [0, 1].
void solid(const char* name, const r::MeshData& m, double volume, bool closed = true) {
    ok(r::validate(m));
    double sum = 0;
    std::map<std::pair<std::array<long, 3>, std::array<long, 3>>, int> edges;
    const auto key = [](Vec3 p) { return std::array<long, 3>{std::lround(p.x * 1e4), std::lround(p.y * 1e4), std::lround(p.z * 1e4)}; };
    for (std::size_t i = 0; i < m.indices.size(); i += 3) {
        const Vec3 p[3]{m.positions[m.indices[i]], m.positions[m.indices[i + 1]], m.positions[m.indices[i + 2]]};
        const Vec3 face = cross(p[1] - p[0], p[2] - p[0]);
        sum += dot(p[0], cross(p[1], p[2])) / 6.;
        for (int k = 0; k < 3; ++k) {
            const auto v = m.indices[i + k];
            if (!(dot(face, m.normals[v]) > 0)) throw std::runtime_error(std::string(name) + ": a normal faces inwards");
            CHECK(std::abs(length(m.normals[v]) - 1) < 1e-4f);
            CHECK(m.uvs[v].x > -1e-5f && m.uvs[v].x < 1.00001f && m.uvs[v].y > -1e-5f && m.uvs[v].y < 1.00001f);
            ++edges[{key(p[k]), key(p[(k + 1) % 3])}];
        }
    }
    if (closed)
        for (const auto& [edge, count] : edges)
            if (count != 1 || !edges.contains({edge.second, edge.first})) throw std::runtime_error(std::string(name) + " is not closed");
    if (std::abs(sum - volume) > .01 * std::max(volume, 1e-3)) throw std::runtime_error(std::string(name) + " volume " + std::to_string(sum));
}

void solids() {
    constexpr double pi = std::numbers::pi;
    solid("sphere", take(c::sphere(2, 128, 64)), 4 / 3. * pi * 8);
    solid("cylinder", take(c::cylinder(1, 1, 3, 128, true)), pi * 3);
    solid("cone", take(c::cylinder(0, 1, 3, 128, true)), pi);
    solid("inverted cone", take(c::cylinder(1, 0, 3, 128, true)), pi);
    solid("frustum", take(c::cylinder(1, 2, 3, 128, true)), pi * 7);
    solid("capsule", take(c::capsule(1, 2, 128, 32)), pi * 2 + 4 / 3. * pi);
    solid("round capsule", take(c::capsule(1, 0, 64, 32)), 4 / 3. * pi);
    solid("torus", take(c::torus(3, 1, 128, 64)), 2 * pi * pi * 3);
    solid("plane", take(c::plane(4, 6, 3, 5)), 0, false);
    const auto plane = take(c::plane(4, 6, 1, 1));
    CHECK(plane.positions.front() == Vec3{-2, 0, -3} && plane.uvs.front() == r::Vec2{0, 0} && plane.uvs.back() == r::Vec2{1, 1});

    CHECK(!reason(c::sphere(0, 8, 4)).empty() && !reason(c::sphere(1, 2, 4)).empty() && !reason(c::sphere(NAN, 8, 4)).empty());
    CHECK(!reason(c::cylinder(-1, 1, 1, 8, true)).empty() && !reason(c::cylinder(0, 0, 1, 8, true)).empty());
    CHECK(!reason(c::torus(1, 2, 8, 8)).empty() && !reason(c::capsule(1, -1, 8, 4)).empty());
    CHECK(has(reason(c::sphere(1, 4000000000u, 4000000000u)), "32-bit"));
    const auto small = reason(c::sphere(1, 4096, 4096, {std::size_t(16) << 20}));
    CHECK(has(small, "limit is 16 MiB") && has(small, "limits.resourceMemoryMiB"));
}

void meshes() {
    auto sphere = take(c::sphere(1, 32, 16));
    ok(c::computeTangents(sphere));
    ok(r::validate(sphere));
    for (std::size_t i = 0; i < sphere.positions.size(); ++i) {
        const auto t = sphere.tangents[i];
        const Vec3 p = sphere.positions[i];
        CHECK(std::abs(dot({t.x, t.y, t.z}, sphere.normals[i])) < 1e-4f);
        if (std::abs(p.y) < .9f) {  // Eastwards: +Y cross the way out, seen from outside to the right.
            const Vec3 east = cross({0, 1, 0}, p);
            CHECK(dot({t.x, t.y, t.z}, east) * (1 / length(east)) > .99f && t.w == 1);
        }
    }
    auto mirrored = take(c::plane(1, 1, 1, 1));
    for (auto& uv : mirrored.uvs) uv.x = 1 - uv.x;
    ok(c::computeTangents(mirrored));
    CHECK(mirrored.tangents[0].x < -.99f && mirrored.tangents[0].w == -1);
    auto bare = take(c::plane(1, 1, 1, 1));
    bare.uvs.clear();
    CHECK(c::computeTangents(bare) && has(c::computeTangents(bare)->message, "uvs"));

    auto coloured = take(c::plane(1, 1, 1, 1));
    coloured.colors.assign(4, {1, 0, 0, 1});
    coloured.submeshes = {{0, 3, 0}, {3, 3, 1}};
    const auto both = take(c::merge(std::vector{sphere, coloured}, true));
    CHECK(both.positions.size() == sphere.positions.size() + 4 && both.tangents.size() == both.positions.size());
    CHECK(both.colors.front() == r::Color{} && both.colors.back() == r::Color{1, 0, 0, 1});
    const auto n = std::uint32_t(sphere.indices.size());
    CHECK(both.submeshes == std::vector<r::Submesh>{{0, n, 0}, {n, 3, 1}, {n + 3, 3, 2}});
    CHECK(take(c::merge(std::vector{bare, bare}, false)).submeshes.empty());
    CHECK(!reason(c::merge({}, false)).empty());

    const auto hit = take(c::raycast(sphere, {0, 0, 5}, {0, 0, -2}));
    CHECK(hit && std::abs(hit->distance - 4) < .02f && std::abs(hit->point.z - 1) < .02f && hit->normal.z > .98f);
    CHECK(std::abs(hit->uv.x - .5f) < .02f && std::abs(hit->uv.y - .5f) < .05f);
    CHECK(!take(c::raycast(sphere, {0, 0, 5}, {0, 0, 1})) && !take(c::raycast(sphere, {0, 0, 5}, {0, 0, -1}, 3)));
    CHECK(!take(c::raycast(sphere, {0, 0, 0}, {0, 0, -1})));  // Inside, only back faces are in the way.
    const auto back = take(c::raycast(sphere, {0, 0, 0}, {0, 0, -1}, 10, true));
    CHECK(back && std::abs(back->distance - 1) < .02f);
    CHECK(!reason(c::raycast(sphere, {}, {})).empty());
}

void graphs() {
    const auto registry = c::Registry::standard();
    // 20,000 nodes in one chain; the old caps were 4,096 nodes and a depth of 128.
    std::vector<c::Node> nodes{{"n0", "panel", {}, {}}};
    for (int i = 1; i < 20000; ++i) nodes.push_back({"n" + std::to_string(i), "smooth", {}, {"n" + std::to_string(i - 1)}});
    c::Graph chain("chain");
    ok(chain.update(registry, nodes));
    CHECK(chain.products().size() == 20000);
    nodes[0].op = "smooth";
    nodes[0].inputs = {"n19999"};
    const auto cycle = chain.update(registry, nodes);
    CHECK(cycle && cycle->code == c::ErrorCode::Cycle && chain.products().size() == 20000);

    // An 8192 x 8192 image from raw bytes; the old cap was 4,096 pixels and numbers one by one.
    c::Node image{"big", "image", {{"width", 8192}, {"height", 8192}}, {}};
    image.blobs["pixels"].assign(std::size_t(8192) * 8192 * 4, 200);
    c::Graph large("large");
    ok(large.update(registry, std::span(&image, 1)));
    CHECK(std::get<c::ImageAsset>(*large.products().at("big").value).texture.width == 8192);
    c::Graph tight("tight", {std::size_t(64) << 20});
    const auto over = tight.update(registry, std::span(&image, 1));
    CHECK(over && has(over->message, "needs 256 MiB and the limit is 64 MiB; raise limits.resourceMemoryMiB"));

    c::Node half{"half", "image", {{"width", 2}, {"height", 1}}, {}};
    half.options["format"] = "rgba16f";
    half.blobs["pixels"].assign(16, 0x3c);
    c::Graph hdr("hdr");
    ok(hdr.update(registry, std::span(&half, 1)));
    const auto& hdrImage = std::get<c::ImageAsset>(*hdr.products().at("half").value);
    CHECK(hdrImage.texture.format == r::PixelFormat::RGBA16F && !hdrImage.texture.srgb && hdrImage.usage == c::Usage::Color);
    half.blobs["pixels"].pop_back();
    CHECK(has(hdr.update(registry, std::span(&half, 1))->message, "expected 16 bytes, got 15"));
    c::Node huge{"huge", "checker", {{"width", 1e9}, {"height", 1e9}}, {}};
    CHECK(has(hdr.update(registry, std::span(&huge, 1))->message, "limits.resourceMemoryMiB"));
}

int main() try {
    contours();
    solids();
    meshes();
    graphs();
    std::cout << "shape tests passed\n";
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
