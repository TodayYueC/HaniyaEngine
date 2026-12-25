// Levels of detail: what they keep, when there are none, and one copy of what is made twice.
#include <haniya/content/Geometry.hpp>
#include <haniya/content/Graph.hpp>
#include <haniya/content/Levels.hpp>
#include <haniya/content/Codec.hpp>
#include <algorithm>
#include <cmath>
#include <iostream>
#include <map>
#include <set>
#include <stdexcept>

using namespace haniya;
using render::MeshData;

#define CHECK(x) do { if (!(x)) throw std::runtime_error("line " + std::to_string(__LINE__) + ": " #x); } while (false)

namespace {
void ok(const render::Status& s) { if (s) throw std::runtime_error(s->path + ": " + s->message); }
template<class T> T value(base::Result<T> r) {
    if (auto* e = std::get_if<base::Error>(&r)) throw std::runtime_error(e->path + ": " + e->message);
    return std::get<T>(std::move(r));
}
const content::ByteLimit plenty{};

// Vertices on edges that only one triangle has, by position.
std::set<std::tuple<float, float, float>> outline(const MeshData& m, const std::uint32_t* indices, std::size_t count) {
    using Point = std::tuple<float, float, float>;
    std::map<std::pair<Point, Point>, int> edges;
    const auto at = [&](std::size_t i) { const auto p = m.positions[indices[i]]; return Point{p.x, p.y, p.z}; };
    for (std::size_t i = 0; i < count; i += 3)
        for (int k = 0; k < 3; ++k) {
            auto a = at(i + std::size_t(k)), b = at(i + std::size_t(k + 1) % 3);
            if (b < a) std::swap(a, b);
            ++edges[{a, b}];
        }
    std::set<Point> out;
    for (const auto& [edge, uses] : edges)
        if (uses == 1) out.insert(edge.first), out.insert(edge.second);
    return out;
}

void show(const char* name, const MeshData& m) {
    std::cout << name << ": " << m.indices.size() / 3;
    for (const auto& l : m.levels) std::cout << " > " << l.count / 3 << " (" << l.error << ")";
    std::cout << "\n";
}

void chains() {
    auto ball = value(content::sphere(1, 96, 48, plenty));
    ok(content::addLevels(ball));
    ok(render::validate(ball));
    show("sphere", ball);
    CHECK(ball.levels.size() >= 5 && ball.levels.front().error < .01f && ball.levels.back().count / 3 < 128);

    auto ground = value(content::plane(10, 10, 64, 64, plenty));
    ok(content::addLevels(ground));
    show("plane", ground);
    CHECK(!ground.levels.empty() && ground.levels.size() == 5);
    // Tiles of a ground still meet: the outline has every vertex it had.
    const auto full = outline(ground, ground.indices.data(), ground.indices.size());
    for (const auto& l : ground.levels) CHECK(outline(ground, ground.levelIndices.data() + l.first, l.count) == full);

    // A painted plane is as flat, but its picture is in the vertices.
    auto painted = value(content::plane(10, 10, 64, 64, plenty));
    for (const auto p : painted.positions) painted.colors.push_back({.5f + .5f * std::sin(p.x * 3), .5f, .5f + .5f * std::cos(p.z * 3), 1});
    ok(content::addLevels(painted));
    show("painted", painted);
    CHECK(painted.levels.size() < 5 || painted.levels.back().error > ground.levels.back().error * 2);

    // Faceted: no two triangles share a vertex.
    MeshData faceted;
    for (const auto i : ball.indices) faceted.positions.push_back(ball.positions[i]), faceted.indices.push_back(std::uint32_t(faceted.indices.size()));
    ok(render::computeNormals(faceted));
    ok(content::addLevels(faceted));
    show("faceted", faceted);
    CHECK(!faceted.levels.empty());

    // Parts have levels of their own, and meet as before.
    auto two = value(content::plane(10, 10, 32, 32, plenty));
    for (auto& p : two.positions) p.y = std::sin(p.x) * std::cos(p.z);
    const auto half = std::uint32_t(two.indices.size() / 2);
    two.submeshes = {{0, half, 0}, {half, half, 1}};
    ok(content::addLevels(two));
    ok(render::validate(two));
    show("two parts", two);
    for (const auto& l : two.levels) {
        const auto& part = two.submeshes[l.part];
        CHECK(outline(two, two.levelIndices.data() + l.first, l.count) == outline(two, two.indices.data() + part.first, part.count));
    }
    CHECK(two.levels.front().part == 0 && two.levels.back().part == 1);

    ok(content::addLevels(two, {0}));
    CHECK(two.levels.empty());
    CHECK(content::addLevels(two, {4, 1.5f})->code == base::ErrorCode::OutOfRange);
    CHECK(!content::wantsLevels(value(content::plane(1, 1, 2, 2, plenty))));
}
}

namespace {
bool refused(const MeshData& m, std::string_view path) {
    const auto e = render::validate(m);
    return e && e->path.find(path) != std::string::npos;
}

void clusters() {
    auto hills = value(content::plane(100, 100, 256, 256, plenty));
    for (auto& p : hills.positions) p.y = 4 * std::sin(p.x * .3f) * std::cos(p.z * .2f);
    auto again = hills, few = hills;
    ok(content::addLevels(hills));
    ok(render::validate(hills));
    show("hills", hills);
    CHECK(hills.clusters.size() == 8 && hills.levels.front().cluster == render::MeshLevel::whole && hills.levels.front().count / 3 <= 8 * 512);
    // The first levels of all clusters are the mesh: every triangle once.
    const auto triangles = [&](const MeshData& m, const std::uint32_t* at, std::size_t count) {
        std::multiset<std::array<std::uint32_t, 3>> out;
        for (std::size_t i = 0; i < count; i += 3) {
            std::array t{at[i], at[i + 1], at[i + 2]};
            std::rotate(t.begin(), std::ranges::min_element(t), t.end());
            out.insert(t);
        }
        CHECK(!m.indices.empty());
        return out;
    };
    auto all = triangles(hills, hills.indices.data(), hills.indices.size());
    for (std::uint32_t c = 0; c < hills.clusters.size(); ++c) {
        std::set<std::tuple<float, float, float>> full;
        for (const auto& l : hills.levels) {
            if (l.cluster != c) continue;
            const auto* at = hills.levelIndices.data() + l.first;
            if (l.error == 0 && full.empty()) {
                for (const auto& t : triangles(hills, at, l.count)) {
                    const auto it = all.find(t);
                    CHECK(it != all.end());
                    all.erase(it);
                }
                full = outline(hills, at, l.count);
                for (std::size_t i = 0; i < l.count; ++i) {
                    const auto p = hills.positions[at[i]];
                    const auto& box = hills.clusters[c];
                    CHECK(p.x >= box.low.x && p.x <= box.high.x && p.y >= box.low.y && p.y <= box.high.y && p.z >= box.low.z && p.z <= box.high.z);
                }
            }
            // Neighbours meet whichever levels they are drawn with.
            CHECK(outline(hills, at, l.count) == full);
        }
    }
    CHECK(all.empty());
    ok(content::addLevels(again));  // On other threads, with the same result.
    CHECK(again == hills);
    ok(content::addLevels(few, {16, .5f, 32, 0}));
    CHECK(few.clusters.empty() && !few.levels.empty() && few.levels.front().count / 3 == 65536);

    auto bad = hills;
    bad.clusters[0].low.x = 1e9f;
    CHECK(refused(bad, "clusters"));
    bad = hills, bad.levels.back().cluster = 99;
    CHECK(refused(bad, "cluster"));
    bad = hills, std::swap(bad.levels[0], bad.levels[1]);
    CHECK(refused(bad, "levels"));
    bad = hills, bad.levelIndices[5] = 1u << 30;
    CHECK(refused(bad, "levelIndices"));
    bad = hills, bad.levels[1].first = std::uint32_t(bad.levelIndices.size());
    CHECK(refused(bad, "levels"));

    content::ModelAsset model;
    model.meshes.push_back({"hills", "Hills", hills, {}});
    const auto bytes = content::encode(content::Value(model));
    CHECK(value(content::decodeValue(bytes, "x")) == content::Value(model));
}

// Static models of a graph get levels beside what was made; others, and those somebody decided about, stay as they are.
void graphs() {
    content::Graph graph("levels");
    const auto node = [](std::string key, content::Lifetime lifetime) {
        content::Node n;
        n.key = std::move(key), n.op = "sphere", n.params = {{"radius", 1}, {"segments", 48}, {"rings", 24}}, n.lifetime = lifetime;
        return n;
    };
    std::vector nodes{node("rock", content::Lifetime::Static), node("wave", content::Lifetime::Load), node("own", content::Lifetime::Static)};
    content::Node off;
    off.key = "plain", off.op = "levels", off.params = {{"count", 0}}, off.inputs = {"own"};
    nodes.push_back(off);
    const auto registry = content::Registry::standard();
    ok(graph.update(registry, nodes));
    graph.addLevels();
    const auto mesh = [&](const char* key) -> const MeshData& { return std::get<content::ModelAsset>(*graph.products().at(key).shown()).meshes[0].data; };
    CHECK(!mesh("rock").levels.empty() && mesh("wave").levels.empty() && mesh("plain").levels.empty() && mesh("plain").levelsChosen);
    CHECK(std::get<content::ModelAsset>(*graph.products().at("rock").value).meshes[0].data.levels.empty());
    const auto* before = graph.products().at("rock").shown().get();
    ok(graph.update(registry, nodes));
    graph.addLevels();
    CHECK(graph.products().at("rock").shown().get() == before);  // Nothing changed, nothing is made again.
}
}

// A tree of leaves that are no pixel wide each stays a tree; rivets may go one by one.
void leaves() {
    MeshData tree;
    const auto leaf = [&](MeshData& to, base::Vec3 at, float size) {
        const auto first = std::uint32_t(to.positions.size());
        for (const auto [x, y] : {std::pair{-1.f, -1.f}, {1.f, -1.f}, {1.f, 1.f}, {-1.f, 1.f}}) to.positions.push_back(at + base::Vec3{x * size, y * size, 0});
        for (const auto i : {0u, 1u, 2u, 0u, 2u, 3u}) to.indices.push_back(first + i);
    };
    for (int i = 0; i < 4000; ++i) leaf(tree, {std::sin(float(i) * 12.9f) * 2, std::sin(float(i) * 78.2f) * 2, std::sin(float(i) * 37.7f) * 2}, .02f + .0001f * float(i % 200));
    const auto area = [](const MeshData& m, const std::uint32_t* at, std::size_t count) {
        double sum = 0;
        for (std::size_t i = 0; i < count; i += 3) sum += base::length(base::cross(m.positions[at[i + 1]] - m.positions[at[i]], m.positions[at[i + 2]] - m.positions[at[i]])) / 2;
        return sum;
    };
    ok(content::addLevels(tree));
    show("leaves", tree);
    const auto all = area(tree, tree.indices.data(), tree.indices.size());
    for (const auto& l : tree.levels) {
        const auto lost = all - area(tree, &tree.levelIndices[l.first], l.count);
        CHECK(lost <= all / 9 || l.error >= .99 * std::sqrt(lost));
    }

    auto ball = value(content::sphere(1, 96, 48, plenty));
    for (int i = 0; i < 200; ++i) leaf(ball, {std::sin(float(i)), std::cos(float(i)), 1.1f}, .004f);
    ball.normals.clear(), ball.uvs.clear(), ball.tangents.clear();
    ok(content::addLevels(ball));
    show("ball with rivets", ball);
    CHECK(ball.levels.size() >= 5 && ball.levels.front().error < .02f);
}

int main() {
    try {
        chains();
        clusters();
        graphs();
        leaves();
    } catch (const std::exception& e) {
        std::cerr << e.what() << "\n";
        return 1;
    }
}
