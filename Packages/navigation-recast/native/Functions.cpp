// What scripts tell, and the registration.
#include "Queries.hpp"

namespace nav {
std::shared_ptr<Source> heights(std::span<const float> values, std::uint32_t side, float width, float depth) {
    if (side < 2 || values.size() != std::size_t(side) * side) wrong("heights must be a square of at least 2 x 2 numbers, row after row");
    auto out = std::make_shared<Source>();
    const float dx = width / float(side - 1), dz = depth / float(side - 1);
    std::vector<std::uint32_t> at(values.size(), ~0u);  // A height that is no number is a hole.
    for (std::uint32_t i = 0; i < values.size(); ++i) {
        if (values[i] != values[i]) continue;
        at[i] = std::uint32_t(out->points.size());
        out->points.push_back({float(i % side) * dx - width / 2, values[i], float(i / side) * dz - depth / 2});
    }
    const auto triangle = [&](std::uint32_t a, std::uint32_t b, std::uint32_t c) {
        if (at[a] != ~0u && at[b] != ~0u && at[c] != ~0u) out->indices.insert(out->indices.end(), {at[a], at[b], at[c]});
    };
    for (std::uint32_t z = 0; z + 1 < side; ++z)
        for (std::uint32_t x = 0; x + 1 < side; ++x) {
            const auto i = z * side + x;
            triangle(i, i + side, i + 1), triangle(i + 1, i + side, i + side + 1);
        }
    return out;
}

namespace {
using namespace haniya::ext;

std::vector<std::string> lines(const std::string& text) {
    std::vector<std::string> out;
    for (std::size_t at = 0; at < text.size();) {
        const auto end = std::min(text.find('\n', at), text.size());
        out.push_back(text.substr(at, end - at)), at = end + 1;
    }
    return out;
}

void configure(Navigation& n, const Args& a, HaniyaValue&) {
    auto o = n.options;
    const auto v = a.span<float>(0);
    std::uint32_t* const all[]{&o.threads, &o.pieces, &o.delay, &o.ways};
    for (std::size_t i = 0; i < 4; ++i) if (v[i] == v[i]) *all[i] = std::uint32_t(v[i]);
    if (!o.pieces || !o.ways) wrong("nav.configure: pieces and ways are at least 1");
    n.configure(o);
}
// name, [radius, height, climb, slope, cell, rise, tile, edge, detail, smallest], key of baked data
void mesh(Navigation& n, const Args& a, HaniyaValue&) {
    const auto v = a.span<float>(1);
    Settings s;
    const auto put = [&](std::size_t i, auto& to) { if (v[i] == v[i]) to = std::remove_reference_t<decltype(to)>(v[i]); };
    put(0, s.radius), put(1, s.height), put(2, s.climb), put(3, s.slope), put(4, s.cell), put(5, s.rise), put(6, s.tile), put(7, s.edge), put(8, s.detail), put(9, s.smallest);
    n.declare(a.text(0), s, a.text(2));
}
void filter(Navigation& n, const Args& a, HaniyaValue&) { n.filter(a.text(0), lines(a.text(1)), a.span<float>(2)); }
void areaName(Navigation& n, const Args& a, HaniyaValue& out) { n.answers.text = n.areaName(std::uint8_t(a.number(0))), out = makeString(n.answers.text); }

void put(Navigation& n, const Args& a, HaniyaValue&) {
    const auto positions = a.span<float>(1);
    const auto indices = a.span<std::uint32_t>(2);
    if (positions.size() % 3 || indices.size() % 3) wrong("positions and indices come in threes");
    auto s = std::make_shared<Source>();
    s->points.resize(positions.size() / 3);
    if (!positions.empty()) std::memcpy(static_cast<void*>(s->points.data()), positions.data(), positions.size_bytes());
    for (const auto i : indices) if (i >= s->points.size()) wrong("index " + std::to_string(i) + " is past the last of " + std::to_string(s->points.size()) + " positions", HANIYA_EXT_OUT_OF_RANGE);
    s->indices.assign(indices.begin(), indices.end());
    s->area = n.area(a.text(3)), s->solid = a.number(4) != 0;
    s->finish();
    n.source(a.text(0), std::move(s));
}
// name, heights, side, [width, depth, x, y, z], area
void putHeights(Navigation& n, const Args& a, HaniyaValue&) {
    const auto size = a.span<float>(3);
    auto s = heights(a.span<float>(1), std::uint32_t(a.number(2)), size[0], size[1]);
    for (auto& p : s->points) p = p + V3{size[2], size[3], size[4]};
    s->area = n.area(a.text(4));
    s->finish();
    n.source(a.text(0), std::move(s));
}
void drop(Navigation& n, const Args& a, HaniyaValue& out) {
    const auto name = a.text(0);
    out = makeBool(n.put.contains(name));
    n.source(name, nullptr);
}
void settle(Navigation& n, const Args&, HaniyaValue&) { n.settle(); }

// For each mesh: pieces, polygons, pieces that wait, version.
void meshes(Navigation& n, const Args&, HaniyaValue& out) {
    auto& c = n.answers.counts;
    c.assign({n.milliseconds, n.crowd.milliseconds, double(n.crowd.table.size()), double(n.crowd.planned)});
    for (const auto& m : n.meshes)
        c.insert(c.end(), {double(std::count_if(m->tiles.begin(), m->tiles.end(), [](const auto& t) { return t.second.ref != 0; })), double(m->polygons), double(m->waiting.size() + m->jobs.size()), double(m->version)});
    out = makeBuffer(std::span<const double>(c));
}
void meshNames(Navigation& n, const Args&, HaniyaValue& out) {
    n.answers.text.clear();
    for (const auto& m : n.meshes) n.answers.text += m->name + "\n";
    out = makeString(n.answers.text);
}
// entity -> [] or what it does, partial, arrived, waits for a way, then the corners it sees; "its goal" is the last
void walker(Navigation& n, const Args& a, HaniyaValue& out) {
    auto& v = n.answers.numbers;
    v.clear();
    if (const auto* w = n.crowd.walkers.find(a.entity(0)); w && w->mesh) {
        v.assign({float(w->doing), float(w->partial), float(w->arrived), float(w->asks)});
        for (int i = 0; i < w->corners * 3; ++i) v.push_back(w->corner[i]);
        v.insert(v.end(), {w->goal.x, w->goal.y, w->goal.z});
    }
    give(n, out);
}
void walkers(Navigation& n, const Args&, HaniyaValue& out) { out = makeBuffer(std::span<const Entity>(n.crowd.table.entities())); }
void save(Navigation& n, const Args&, HaniyaValue& out) {
    n.answers.links.clear();
    n.answers.text = toText(n.save(n.answers.links));
    out = makeString(n.answers.text);
}
void restore(Navigation& n, const Args& a, HaniyaValue&) {
    const auto list = a.span<Entity>(1);
    n.restore(fromText(a.text(0)), {list.begin(), list.end()});
}

std::int32_t begin(void* user, const HaniyaSystemCtx* ctx, HaniyaExtError* err) {
    return caught(err, [&] { static_cast<Navigation*>(user)->ready(ctx); });
}
std::int32_t walk(void* user, const HaniyaSystemCtx* ctx, HaniyaExtError* err) {
    return caught(err, [&] { static_cast<Navigation*>(user)->walk(ctx); });
}

std::int32_t start(const HaniyaHostApi* api, HaniyaExtensionDesc* desc, HaniyaExtError* err) {
    if (!Host(api).valid()) return fail(err, HANIYA_EXT_UNSUPPORTED, "the package was built for another engine");
    auto own = std::make_unique<Navigation>(api);
    const auto& host = own->host;
    struct Entry {
        const char *name, *signature;
        HaniyaTsNativeFn fn;
    };
    constexpr Entry functions[]{
        {"nav_configure", "(options: Float32Array) => void", run<configure>},
        {"nav_mesh", "(name: string, settings: Float32Array, baked: string) => void", run<mesh>},
        {"nav_filter", "(name: string, areas: string, costs: Float32Array) => void", run<filter>},
        {"nav_areaName", "(area: number) => string", run<areaName>},
        {"nav_put", "(name: string, positions: Float32Array, indices: Uint32Array, area: string, solid: boolean) => void", run<put>},
        {"nav_putHeights", "(name: string, heights: Float32Array, side: number, place: Float32Array, area: string) => void", run<putHeights>},
        {"nav_drop", "(name: string) => boolean", run<drop>},
        {"nav_settle", "() => void", run<settle>},
        {"nav_meshes", "() => Float64Array", run<meshes>},
        {"nav_meshNames", "() => string", run<meshNames>},
        {"nav_walker", "(entity: EntityId) => Float32Array", run<walker>},
        {"nav_walkers", "() => BigUint64Array", run<walkers>},
        {"nav_save", "() => string", run<save>},
        {"nav_restore", "(state: string, entities: BigUint64Array) => void", run<restore>},
    };
    for (const auto& f : functions)
        if (const auto code = host.registerFunction(f.name, f.signature, f.fn, own.get(), err)) return code;
    if (const auto code = registerQueries(host, own.get(), err)) return code;
    if (const auto code = registerBaking(host, err)) return code;
    constexpr HaniyaEventField arrived[]{{"entity", HANIYA_FIELD_ENTITY}, {"reached", HANIYA_FIELD_BOOL}};
    constexpr HaniyaEventField crossing[]{{"entity", HANIYA_FIELD_ENTITY}, {"link", HANIYA_FIELD_ENTITY}, {"from", HANIYA_FIELD_VEC3}, {"to", HANIYA_FIELD_VEC3}, {"seconds", HANIYA_FIELD_F32}};
    if (const auto code = host.registerEvent("navigation.Arrived", arrived, err)) return code;
    if (const auto code = host.registerEvent("navigation.Crossing", crossing, err)) return code;
    constexpr const char* reads[]{"navigation.Ground", "navigation.Block", "navigation.Link", "navigation.Agent", "core.Transform", "core.MeshInstance"};
    constexpr const char* writes[]{"navigation.Agent", "core.Transform", "navigation.Arrived", "navigation.Crossing"};
    constexpr const char* before[]{"physics.step?", "physics2d.step?"};  // Bodies go where their entities were put in the same step.
    if (const auto code = host.registerSystem("navigation.ready", HANIYA_PHASE_BEGIN, reads, {}, begin, own.get(), {}, {}, err)) return code;
    if (const auto code = host.registerSystem("navigation.walk", HANIYA_PHASE_PHYSICS, {}, writes, walk, own.get(), {}, before, err)) return code;
    desc->struct_size = sizeof(*desc);
    desc->name = "navigation_recast", desc->version = "1.0.0", desc->license = "MIT";
    desc->state = own.release();
    return HANIYA_EXT_OK;
}
}
}

extern "C" HANIYA_EXT_EXPORT std::int32_t haniya_extension_register(const HaniyaHostApi* host, HaniyaExtensionDesc* desc, HaniyaExtError* err) { return nav::start(host, desc, err); }
extern "C" HANIYA_EXT_EXPORT void haniya_extension_unregister(void* state) { delete static_cast<nav::Navigation*>(state); }
