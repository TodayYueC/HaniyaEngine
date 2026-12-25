// What scripts ask of maps, and how they change them.
#include "Maps.hpp"
#include <algorithm>
#include <sstream>

namespace kit {
using haniya::ext::makeBuffer;
using haniya::ext::makeString;
namespace {
std::vector<std::uint32_t> layersOf(const Map& m, const std::string& names) {  // Line by line; none is all of them.
    std::vector<std::uint32_t> out;
    std::istringstream in(names);
    for (std::string name; std::getline(in, name);) out.push_back(m.layer(name));
    return out;
}
void give(Kit& k, HaniyaValue& out) { out = makeBuffer(std::span<const float>(k.answers.numbers)); }

void set(Kit& k, const Args& a, HaniyaValue&) { k.maps->set(a.text(0)); }
void get(Kit& k, const Args& a, HaniyaValue& out) {
    const auto& m = k.maps->map(a.entity(0));
    const auto layer = m.layer(a.text(1));
    const int x = a.whole(2), y = a.whole(3), w = a.whole(4), h = a.whole(5);
    auto& cells = k.answers.cells;
    cells.clear();
    for (int j = 0; j < h; ++j)
        for (int i = 0; i < w; ++i) cells.push_back(m.get(layer, {x + i, y + j}));
    out = makeBuffer(std::span<const std::int32_t>(cells));
}
void put(Kit& k, const Args& a, HaniyaValue&) {
    auto& m = k.maps->map(a.entity(0));
    const auto layer = m.layer(a.text(1));
    const auto n = a.span<std::int32_t>(2);
    for (std::size_t i = 0; i + 2 < n.size(); i += 3) k.maps->put(m, layer, {n[i], n[i + 1]}, n[i + 2]);
}
void paint(Kit& k, const Args& a, HaniyaValue&) {
    auto& m = k.maps->map(a.entity(0));
    const auto n = a.span<std::int32_t>(2);
    k.maps->paint(m, m.layer(a.text(1)), {reinterpret_cast<const Point*>(n.data()), n.size() / 2}, a.text(3));
}
void cellAt(Kit& k, const Args& a, HaniyaValue& out) {
    const auto p = k.maps->map(a.entity(0)).cellAt({float(a.number(1)), float(a.number(2))});
    k.answers.numbers = {float(p.x), float(p.y)};
    give(k, out);
}
void middle(Kit& k, const Args& a, HaniyaValue& out) {
    const auto p = k.maps->map(a.entity(0)).middle({a.whole(1), a.whole(2)});
    k.answers.numbers = {p.x, p.y};
    give(k, out);
}
void outlines(Kit& k, const Args& a, HaniyaValue& out) {
    const auto& m = k.maps->map(a.entity(0));
    const auto b = a.span<std::int32_t>(2);
    k.answers.numbers.clear();
    k.maps->outlines(m, layersOf(m, a.text(1)), b.size() == 4 ? std::optional(std::array{b[0], b[1], b[0] + b[2], b[1] + b[3]}) : std::nullopt, k.answers.numbers);
    give(k, out);
}
void way(Kit& k, const Args& a, HaniyaValue& out) {
    const auto& m = k.maps->map(a.entity(0));
    k.answers.numbers.clear();
    (void)k.maps->way(m, layersOf(m, a.text(1)), {a.whole(2), a.whole(3)}, {a.whole(4), a.whole(5)}, Json::parse(a.text(6)), k.answers.numbers);
    give(k, out);
}
void about(Kit& k, const Args& a, HaniyaValue& out) {
    const auto& m = k.maps->map(a.entity(0));
    Json layers = Json::array(), sets = Json::array();
    Point low{1 << 30, 1 << 30}, high{-(1 << 30), -(1 << 30)};
    for (const auto& l : m.layers) {
        std::uint64_t count = 0;
        for (const auto& [at, piece] : l.pieces) {
            if (!piece.count) continue;
            count += piece.count;
            for (int i = 0; i < kSide * kSide; ++i) {
                if (piece.cells[std::size_t(i)] == kEmpty) continue;
                const int x = at.x * kSide + i % kSide, y = at.y * kSide + i / kSide;
                low = {std::min(low.x, x), std::min(low.y, y)}, high = {std::max(high.x, x + 1), std::max(high.y, y + 1)};
            }
        }
        layers.push_back({{"name", l.name}, {"z", l.z}, {"alpha", l.alpha}, {"visible", l.visible}, {"tiles", count}});
    }
    for (const auto s : m.sets) sets.push_back(k.maps->sets[s]->key);
    const bool any = low.x < high.x;
    static constexpr const char* shapes[]{"square", "isometric", "hexagonal"};
    out = makeString(k.answers.text = Json{{"map", m.key}, {"shape", shapes[int(m.shape)]}, {"cell", {m.width, m.height}}, {"sets", sets}, {"layers", layers},
        {"bounds", any ? Json{{"x", low.x}, {"y", low.y}, {"width", high.x - low.x}, {"height", high.y - low.y}} : Json()}, {"objects", Json::parse(m.objects)}}.dump());
}
void tile(Kit& k, const Args& a, HaniyaValue& out) {
    const auto& m = k.maps->map(a.entity(0));
    const Cell c = a.whole(1);
    const auto& s = *k.maps->sets[m.sets.at(setOf(c))];
    const auto& t = s.tiles.at(tileOf(c));
    Json j{{"set", s.key}, {"tile", tileOf(c)}, {"solid", t.solid}, {"opaque", t.opaque}, {"kind", t.kind}};
    if (t.terrain >= 0) j["terrain"] = s.terrains[std::size_t(t.terrain)].name;
    if (!t.data.empty()) j["data"] = Json::parse(t.data);
    out = makeString(k.answers.text = j.dump());
}
void setsOf(Kit& k, const Args& a, HaniyaValue& out) {
    k.answers.text.clear();
    for (const auto s : k.maps->map(a.entity(0)).sets) k.answers.text += k.maps->sets[s]->key + "\n";
    out = makeString(k.answers.text);
}
void solid(Kit& k, const Args& a, HaniyaValue& out) {
    const auto& m = k.maps->map(a.entity(0));
    out = haniya::ext::makeBool(k.maps->solid(m, {a.whole(2), a.whole(3)}, layersOf(m, a.text(1))));
}
void setLayer(Kit& k, const Args& a, HaniyaValue&) {
    auto& m = k.maps->map(a.entity(0));
    auto& l = m.layers[m.layer(a.text(1))];
    const auto n = a.span<float>(2);
    if (n[0] == n[0]) l.z = n[0];
    if (n[1] == n[1]) l.alpha = n[1];
    if (n[2] == n[2]) l.visible = n[2] != 0;
    ++m.edits;
}
void maps(Kit& k, const Args&, HaniyaValue& out) {
    k.answers.entities.clear();
    k.maps->all.each([&](const Map& m) { if (!m.layers.empty()) k.answers.entities.push_back(m.entity); });
    out = makeBuffer(std::span<const std::uint64_t>(k.answers.entities));
}
// z, alpha and visible of each layer; first how often the map changed.
void layerNumbers(Kit& k, const Args& a, HaniyaValue& out) {
    const auto& m = k.maps->map(a.entity(0));
    auto& n = k.answers.numbers;
    n = {float(m.edits % (1u << 24))};
    for (const auto& l : m.layers) n.insert(n.end(), {l.z, l.alpha, l.visible ? 1.f : 0.f});
    give(k, out);
}
// Layer, x and y of pieces to draw anew. They count as done then.
void dirty(Kit& k, const Args& a, HaniyaValue& out) {
    auto& m = k.maps->map(a.entity(0));
    std::ranges::sort(m.dirty);
    m.dirty.erase(std::unique(m.dirty.begin(), m.dirty.end()), m.dirty.end());
    k.answers.cells.clear();
    for (const auto& [layer, at] : m.dirty) k.answers.cells.insert(k.answers.cells.end(), {std::int32_t(layer), at.x, at.y});
    m.dirty.clear();
    out = makeBuffer(std::span<const std::int32_t>(k.answers.cells));
}
void mesh(Kit& k, const Args& a, HaniyaValue& out) {
    const auto& m = k.maps->map(a.entity(0));
    k.answers.numbers.clear(), k.answers.whole.clear();
    if (const auto layer = std::uint32_t(a.whole(1)); layer < m.layers.size()) k.maps->mesh(m, layer, {a.whole(2), a.whole(3)}, k.answers.numbers, k.answers.whole);
    for (std::size_t i = 0; i < k.answers.whole.size(); i += 3) k.answers.whole[i] = k.maps->sets[m.sets[k.answers.whole[i]]]->atlas;
    give(k, out);
}
void ranges(Kit& k, const Args&, HaniyaValue& out) { out = makeBuffer(std::span<const std::uint32_t>(k.answers.whole)); }
void redraw(Kit& k, const Args&, HaniyaValue&) {
    k.maps->all.each([](Map& m) {
        m.dirty.clear();
        for (std::uint32_t i = 0; i < m.layers.size(); ++i) for (const auto& [at, piece] : m.layers[i].pieces) m.dirty.emplace_back(i, at);
    });
}
void save(Kit& k, const Args&, HaniyaValue& out) {
    k.answers.entities.clear();
    k.maps->all.each([&](const Map& m) {
        if (std::ranges::any_of(m.layers, [](const Layer& l) { return std::ranges::any_of(l.pieces, [](const auto& p) { return p.second.edited; }); })) k.answers.entities.push_back(m.entity);
    });
    out = makeString(k.answers.text = k.maps->save());
}
void saved(Kit& k, const Args&, HaniyaValue& out) { out = makeBuffer(std::span<const std::uint64_t>(k.answers.entities)); }
void restore(Kit& k, const Args& a, HaniyaValue&) { k.maps->restore(Json::parse(a.text(0)), a.span<std::uint64_t>(1)); }

constexpr Entry kFunctions[]{
    {"kit2d_set", "(key: string) => void", run<set>},
    {"kit2d_get", "(map: bigint, layer: string, x: number, y: number, width: number, height: number) => Int32Array", run<get>},
    {"kit2d_put", "(map: bigint, layer: string, cells: Int32Array) => void", run<put>},
    {"kit2d_paint", "(map: bigint, layer: string, cells: Int32Array, terrain: string) => void", run<paint>},
    {"kit2d_cellAt", "(map: bigint, x: number, y: number) => Float32Array", run<cellAt>},
    {"kit2d_middle", "(map: bigint, x: number, y: number) => Float32Array", run<middle>},
    {"kit2d_outlines", "(map: bigint, layers: string, box: Int32Array) => Float32Array", run<outlines>},
    {"kit2d_way", "(map: bigint, layers: string, fromX: number, fromY: number, toX: number, toY: number, how: string) => Float32Array", run<way>},
    {"kit2d_about", "(map: bigint) => string", run<about>},
    {"kit2d_tile", "(map: bigint, cell: number) => string", run<tile>},
    {"kit2d_setsOf", "(map: bigint) => string", run<setsOf>},
    {"kit2d_solid", "(map: bigint, layers: string, x: number, y: number) => boolean", run<solid>},
    {"kit2d_setLayer", "(map: bigint, layer: string, numbers: Float32Array) => void", run<setLayer>},
    {"kit2d_maps", "() => BigUint64Array", run<maps>},
    {"kit2d_layers", "(map: bigint) => Float32Array", run<layerNumbers>},
    {"kit2d_dirty", "(map: bigint) => Int32Array", run<dirty>},
    {"kit2d_mesh", "(map: bigint, layer: number, x: number, y: number) => Float32Array", run<mesh>},
    {"kit2d_ranges", "() => Uint32Array", run<ranges>},
    {"kit2d_redraw", "() => void", run<redraw>},
    {"kit2d_save", "() => string", run<save>},
    {"kit2d_saved", "() => BigUint64Array", run<saved>},
    {"kit2d_restore", "(state: string, maps: BigUint64Array) => void", run<restore>},
};
}

std::int32_t registerMapFunctions(Kit& kit, HaniyaExtError* err) { return registerAll(kit, kFunctions, err); }
}
