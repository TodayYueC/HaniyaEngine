// Rays against a world: compared with testing every triangle, while things move, change and disappear.
#include <haniya/render/Rays.hpp>
#include <chrono>
#include <cmath>
#include <iostream>
#include <random>
#include <stdexcept>

namespace r = haniya::render;
namespace w = haniya::world;
using haniya::base::Vec3;
#define CHECK(...) do { if (!(__VA_ARGS__)) throw std::runtime_error(#__VA_ARGS__ " at " + std::to_string(__LINE__)); } while(false)

namespace {
template<class T> T value(haniya::base::Result<T> result) {
    if (auto* e = std::get_if<haniya::base::Error>(&result)) throw std::runtime_error(e->path + ": " + e->message);
    return std::get<T>(std::move(result));
}
void ok(w::Status status) {
    if (status) throw std::runtime_error(status->path + ": " + status->message);
}
double ms(auto&& work) {
    const auto from = std::chrono::steady_clock::now();
    work();
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - from).count();
}

// A bumpy ball with two material slots.
r::MeshData ball(int rings, float wobble) {
    r::MeshData m;
    for (int i = 0; i <= rings; ++i)
        for (int k = 0; k <= 2 * rings; ++k) {
            const float a = 3.14159265f * float(i) / float(rings), b = 3.14159265f * float(k % (2 * rings)) / float(rings), rad = 1 + wobble * std::sin(5 * a) * std::cos(3 * b);
            m.positions.push_back({rad * std::sin(a) * std::cos(b), rad * std::cos(a), rad * std::sin(a) * std::sin(b)});
            m.normals.push_back({0, 1, 0});
            m.uvs.push_back({float(k) / float(2 * rings), float(i) / float(rings)});
        }
    for (int i = 0; i < rings; ++i)
        for (int k = 0; k < 2 * rings; ++k) {
            const std::uint32_t at = std::uint32_t(i * (2 * rings + 1) + k), below = at + std::uint32_t(2 * rings) + 1;
            for (auto v : {at, at + 1, below, at + 1, below + 1, below}) m.indices.push_back(v);
        }
    const auto half = std::uint32_t(m.indices.size() / 6 * 3);
    m.submeshes = {{0, half, 0}, {half, std::uint32_t(m.indices.size()) - half, 1}};
    return m;
}

struct Game {
    r::Resources res;
    w::World world;
    r::MaterialHandle material;
    Game() {
        ok(r::install(world));
        auto tx = res.begin();
        material = value(tx.material({}, "plain"));
        ok(tx.commit());
    }
    r::MeshHandle mesh(r::MeshData data) {
        auto tx = res.begin();
        const auto h = value(tx.mesh(std::move(data), "mesh"));
        ok(tx.commit());
        return h;
    }
    w::EntityHandle put(r::MeshHandle mesh, w::Transform at, std::uint32_t layers = 1) {
        const auto e = value(world.create());
        ok(world.setTransform(e, at));
        r::MeshInstance m;
        m.mesh = mesh;
        m.materials[0] = material;
        m.materials[1] = material;
        m.layers = layers;
        ok(world.add(e, m));
        return e;
    }
};

// Every triangle of everything, in the space of its mesh.
std::vector<r::RayScene::Hit> slow(Game& g, const r::RayScene::Query& q) {
    std::vector<r::RayScene::Hit> hits;
    const auto direction = q.direction * (1 / haniya::base::length(q.direction));
    ok(g.world.each<const r::MeshInstance>([&](w::EntityHandle e, const r::MeshInstance& m) {
        if (!(m.layers & q.layers)) return;
        const auto inverse = *value(g.world.worldTransform(e)).inverse();
        const auto& mesh = *g.res.mesh(m.mesh);
        std::optional<r::TriangleHit> best;
        for (std::uint32_t t = 0; t < mesh.indices.size() / 3; ++t)
            if (const auto hit = r::meets(mesh, t, inverse.point(q.origin), inverse.direction(direction), q.far, q.backFaces); hit && (!best || hit->distance < best->distance)) best = hit;
        if (best) hits.push_back({e, m.mesh, float(best->distance), {}, {}, {}, {}, best->triangle, 0});
    }));
    std::ranges::stable_sort(hits, {}, &r::RayScene::Hit::distance);
    return hits;
}

void agrees(Game& g, r::RayScene& rays, std::mt19937& random, int count) {
    std::uniform_real_distribution<float> place(-12, 12);
    std::size_t met = 0;
    for (int i = 0; i < count; ++i) {
        r::RayScene::Query q;
        q.origin = {place(random), place(random), place(random)};
        q.direction = i % 5 == 0 ? Vec3{0, -1, 0} : Vec3{place(random), place(random), place(random)} * .5f - q.origin;  // Mostly through the crowd.
        q.backFaces = i % 2 == 0;
        q.layers = i % 3 == 0 ? 2u : ~0u;
        if (i % 7 == 0) q.far = 5;
        const auto wanted = slow(g, q), all = rays.cast(g.world, g.res, q, true), first = rays.cast(g.world, g.res, q, false);
        CHECK(all.size() == wanted.size());
        CHECK(first.size() == (wanted.empty() ? 0 : 1));
        for (std::size_t k = 0; k < all.size(); ++k) CHECK(all[k].entity == wanted[k].entity && all[k].triangle == wanted[k].triangle && all[k].distance == wanted[k].distance);
        if (!first.empty()) CHECK(first[0].entity == wanted[0].entity && first[0].triangle == wanted[0].triangle);
        met += all.size();
    }
    if (count >= 50) std::cout << "  " << count << " rays, " << met << " hits\n";
    CHECK(count < 50 || met > std::size_t(count) / 4);
}

void testAgainstAll() {
    Game g;
    std::mt19937 random(7);
    std::uniform_real_distribution<float> place(-10, 10), unit(-1, 1), size(.3f, 2);
    const auto smooth = g.mesh(ball(8, 0)), bumpy = g.mesh(ball(12, .3f));
    std::vector<w::EntityHandle> all;
    const auto anywhere = [&] {
        w::Transform t{{place(random), place(random), place(random)}, haniya::base::axisAngle({unit(random), unit(random), unit(random)}, 3 * unit(random)), {size(random), size(random), size(random)}};
        if (random() % 4 == 0) t.scale.x = -t.scale.x;  // Mirrored.
        return t;
    };
    for (int i = 0; i < 60; ++i) all.push_back(g.put(i % 2 ? smooth : bumpy, anywhere(), 1u << (i % 3)));
    r::RayScene rays;
    agrees(g, rays, random, 300);
    // Moved one by one, told of it, also what hangs below another.
    ok(g.world.setParent(all[1], all[0], false));
    ok(g.world.setParent(all[2], all[1], false));
    rays.look();
    agrees(g, rays, random, 50);
    for (int i = 0; i < 30; ++i) {
        const auto e = all[random() % 5];
        ok(g.world.setTransform(e, anywhere()));
        rays.moved(e);
        agrees(g, rays, random, 8);
    }
    // Without a ray for a long time no notes pile up, and the next one still finds everything where it is.
    for (int i = 0; i < 5000; ++i) {
        const auto e = all[3 + random() % 50];
        ok(g.world.setTransform(e, anywhere()));
        rays.moved(e);
        CHECK(rays.noted() <= 61);
    }
    agrees(g, rays, random, 50);
    r::RayScene unused;
    for (int i = 0; i < 5000; ++i) unused.moved(all[0]);
    CHECK(unused.noted() == 0);
    // Everything else: another mesh, layers, one less, one more, another shape behind the same handle.
    g.world.find<r::MeshInstance>(all[4])->mesh = smooth;
    g.world.find<r::MeshInstance>(all[5])->layers = 6;
    ok(g.world.destroy(all[7]));
    g.put(bumpy, anywhere());
    rays.look();
    agrees(g, rays, random, 100);
    auto tx = g.res.begin();
    ok(tx.replace(bumpy, ball(6, -.4f)));
    ok(tx.commit());
    rays.look();
    agrees(g, rays, random, 100);
}

void testAnswer() {
    Game g;
    r::MeshData quad;
    quad.positions = {{-1, 0, 1}, {1, 0, 1}, {1, 0, -1}, {-1, 0, -1}};
    quad.normals.assign(4, {0, 1, 0});
    quad.uvs = {{0, 1}, {1, 1}, {1, 0}, {0, 0}};
    quad.indices = {0, 1, 2, 0, 2, 3};
    quad.submeshes = {{0, 3, 0}, {3, 3, 1}};
    const auto mesh = g.mesh(quad);
    const auto floor = g.put(mesh, {{0, 1, 0}, {}, {4, 1, 4}}), mirror = g.put(mesh, {{0, 3, 0}, {}, {-1, 1, 1}}, 2);
    r::RayScene rays;
    r::RayScene::Query q{{-.5f, 10, -.75f}, {0, -2, 0}, std::numeric_limits<float>::infinity(), ~0u, false, false, {}};
    auto hits = rays.cast(g.world, g.res, q, true);
    CHECK(hits.size() == 2 && hits[0].entity == mirror && hits[1].entity == floor);
    CHECK(hits[0].distance == 7 && hits[1].distance == 9 && hits[1].point == Vec3{-.5f, 1, -.75f});
    CHECK(hits[0].normal == Vec3{0, 1, 0} && hits[1].normal == Vec3{0, 1, 0});  // Of the side that is drawn, mirrored or not.
    CHECK(hits[1].slot == 1 && hits[1].triangle == 1 && std::abs(hits[1].uv.x - .4375f) < 1e-6f && std::abs(hits[1].uv.y - .40625f) < 1e-6f);
    CHECK(std::abs(hits[0].uv.x - .75f) < 1e-6f && hits[0].slot == 1);
    q.layers = 1;
    CHECK(rays.cast(g.world, g.res, q, false).front().entity == floor);
    q.layers = ~0u;
    q.far = 7.5f;
    CHECK(rays.cast(g.world, g.res, q, true).size() == 1);
    q.far = 100;
    const std::array except{mirror};
    q.except = except;
    CHECK(rays.cast(g.world, g.res, q, false).front().entity == floor);
    ok(g.world.setParent(floor, mirror, true));
    rays.look();
    CHECK(rays.cast(g.world, g.res, q, true).empty());  // With what is below it.
    q.except = {};
    g.world.find<r::MeshInstance>(mirror)->pickable = false;
    rays.look();
    q.pickable = true;
    CHECK(rays.cast(g.world, g.res, q, true).size() == 1);
    q.pickable = false;
    // From below there is nothing to see, unless backs count.
    q.origin.y = -5, q.direction = {0, 1, 0};
    CHECK(rays.cast(g.world, g.res, q, true).empty());
    q.backFaces = true;
    CHECK(rays.cast(g.world, g.res, q, true).size() == 2);
    // Canvas things are not in space; a flat one cannot be met.
    ok(g.world.add(mirror, r::Canvas{}));
    ok(g.world.setTransform(floor, {{0, 1, 0}, {}, {1, 1, 1}}));
    rays.look();
    CHECK(rays.cast(g.world, g.res, q, true).size() == 1);
    r::RayScene empty;
    Game none;
    CHECK(empty.cast(none.world, none.res, q, true).empty());
}

void testManyThings() {
    Game g;
    const auto mesh = g.mesh(ball(16, .1f)), big = g.mesh(ball(500, .02f));
    std::vector<w::EntityHandle> all;
    for (int i = 0; i < 10000; ++i) all.push_back(g.put(mesh, {{float(i % 100) * 3, 0, float(i / 100) * 3}, {}, {1, 1, 1}}));
    g.put(big, {{150, 40, 150}, {}, {20, 20, 20}});
    r::RayScene rays;
    const auto cast = [&](int count) {
        std::size_t met = 0;
        for (int i = 0; i < count; ++i) {
            const r::RayScene::Query q{{float(i % 97) * 3, 100, float(i % 89) * 3}, {.1f, -1, .05f}, 1000, ~0u, false, false, {}};
            met += rays.cast(g.world, g.res, q, false).size();
        }
        CHECK(count < 90 || met > 0);
    };
    std::cout << "  10001 entities, " << g.res.mesh(big)->indices.size() / 3 << " triangles in the largest: first ray " << ms([&] { cast(1); });
    std::cout << " ms, first at the largest " << ms([&] { CHECK(rays.cast(g.world, g.res, {{150, 100, 150}, {0, -1, 0}, 1000, ~0u, false, false, {}}, false).size() == 1); });
    cast(97);
    rays.look();
    std::cout << " ms, first of a later system " << ms([&] { cast(1); }) << " ms, 1000 more " << ms([&] { cast(1000); });
    std::cout << " ms, 1000 that each follow a move " << ms([&] {
        for (int i = 0; i < 1000; ++i) {
            ok(g.world.setTransform(all[std::size_t(i) * 7], {{float(i % 100) * 3, 1, float(i / 10) * 3}, {}, {1, 1, 1}}));
            rays.moved(all[std::size_t(i) * 7]);
            cast(1);
        }
    }) << " ms\n";
}
}  // namespace

int main() {
    try {
        testAgainstAll();
        testAnswer();
        testManyThings();
        std::cout << "RayTests: passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "FAIL: " << e.what() << '\n';
        return 1;
    }
}
