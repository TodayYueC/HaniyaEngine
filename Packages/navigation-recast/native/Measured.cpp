// Ground that was measured while the game was built, and the data it is kept in.
#include "Queries.hpp"

namespace nav {
namespace {
constexpr char kMagic[8]{'H', 'N', 'A', 'V', 'M', 'S', 'H', '1'};
using Bytes = std::vector<std::uint8_t>;
void number(Bytes& to, std::uint32_t v) {
    for (; v >= 128; v >>= 7) to.push_back(static_cast<std::uint8_t>(v | 128));
    to.push_back(static_cast<std::uint8_t>(v));
}
std::uint32_t folded(int v) noexcept { return v < 0 ? std::uint32_t(-v) * 2 - 1 : std::uint32_t(v) * 2; }
int unfolded(std::uint32_t v) noexcept { return v & 1 ? -int(v / 2) - 1 : int(v / 2); }

struct Take {
    const std::uint8_t *at, *end;
    [[noreturn]] static void damaged() { wrong("the data of a navigation mesh is damaged", HANIYA_EXT_CORRUPT); }
    std::uint8_t byte() { return at < end ? *at++ : (damaged(), std::uint8_t{}); }
    std::uint32_t number() {
        std::uint32_t v = 0;
        for (int shift = 0; shift < 35; shift += 7) {
            const auto b = byte();
            v |= std::uint32_t(b & 127) << shift;
            if (b < 128) return v;
        }
        damaged();
    }
    template<class T> T raw() {
        T v;
        if (std::size_t(end - at) < sizeof(T)) damaged();
        std::memcpy(&v, at, sizeof(T)), at += sizeof(T);
        return v;
    }
    Bytes bytes() {
        const auto size = number();
        if (std::size_t(end - at) < size) damaged();
        Bytes out(at, at + size);
        at += size;
        return out;
    }
};
// What a span most likely is: the one in the same place of the column before, or something on top of the last.
Span guess(const std::vector<Span>& before, const std::vector<Span>& now) {
    if (now.size() < before.size()) return before[now.size()];
    if (now.empty()) return {};
    return {now.back().high, now.back().high, now.back().area};
}
template<class T> void raw(Bytes& to, const T& v) {
    const auto* p = reinterpret_cast<const std::uint8_t*>(&v);
    to.insert(to.end(), p, p + sizeof(T));
}
void bytes(Bytes& to, const Bytes& v) { number(to, std::uint32_t(v.size())), to.insert(to.end(), v.begin(), v.end()); }
}

Bytes packColumns(const std::vector<std::vector<Span>>& columns) {
    Bytes out;
    const std::vector<Span> none;
    for (std::size_t i = 0; i < columns.size();) {
        const auto& before = i ? columns[i - 1] : none;
        std::uint32_t same = 0;
        while (i < columns.size() && columns[i] == before) ++same, ++i;
        number(out, same);
        if (i == columns.size()) break;
        const auto& left = i ? columns[i - 1] : none;
        std::vector<Span> now;
        number(out, std::uint32_t(columns[i].size()));
        for (const auto& s : columns[i++]) {
            const auto g = guess(left, now);
            number(out, folded(s.low - g.low)), number(out, folded(s.high - g.high) * 2 + (s.area != g.area));
            if (s.area != g.area) out.push_back(s.area);
            now.push_back(s);
        }
    }
    return out;
}

std::vector<std::vector<Span>> unpackColumns(const Bytes& packed, std::size_t count) {
    std::vector<std::vector<Span>> out;
    out.reserve(count);
    Take in{packed.data(), packed.data() + packed.size()};
    const std::vector<Span> none;
    while (out.size() < count) {
        for (auto same = in.number(); same--;) {
            if (out.size() == count) Take::damaged();
            out.push_back(out.empty() ? none : std::vector<Span>(out.back()));
        }
        if (out.size() == count) break;
        std::vector<Span> now;
        const auto& before = out.empty() ? none : out.back();
        for (auto n = in.number(); n--;) {
            auto s = guess(before, now);
            s.low = static_cast<std::uint16_t>(s.low + unfolded(in.number()));
            const auto high = in.number();
            s.high = static_cast<std::uint16_t>(s.high + unfolded(high / 2));
            if (high & 1) s.area = in.byte();
            if (s.low >= s.high || s.high > 8191 || s.area >= kKinds) Take::damaged();
            now.push_back(s);
        }
        out.push_back(std::move(now));
    }
    return out;
}

std::shared_ptr<const BakedCells> unpack(std::string_view data, Settings& settings) {
    Take in{reinterpret_cast<const std::uint8_t*>(data.data()), reinterpret_cast<const std::uint8_t*>(data.data()) + data.size()};
    for (const char c : kMagic) if (in.byte() != std::uint8_t(c)) wrong("this is no navigation mesh; gen.navmesh makes them", HANIYA_EXT_CORRUPT);
    settings = in.raw<Settings>();
    auto out = std::make_shared<BakedCells>();
    for (auto n = in.number(); n--;) {
        const auto cell = in.raw<Cell>();
        auto& b = (*out)[cell];
        b.ground.bottom = in.raw<float>(), b.ground.top = in.raw<float>(), b.ground.hash = in.raw<std::uint64_t>();
        b.ground.packed = in.bytes(), b.bytes = in.bytes();
    }
    return out;
}

namespace {
constexpr HaniyaOpParamDesc kParams[]{{"radius", 0.4}, {"height", 1.8}, {"climb", 0.4}, {"slope", 0.85}, {"cell", 0.15}, {"rise", 0.1}, {"tile", 64}, {"edge", 12}, {"detail", 0.15}, {"smallest", 8}};

std::int32_t bake(void*, const HaniyaOpRequest* r, const HaniyaContentOutput* out, HaniyaExtError* err) {
    using namespace haniya::ext;
    return caught(err, [&] {
        const auto value = [&](std::size_t i) { return float(paramOf(r, kParams[i].name, kParams[i].default_value)); };
        Settings s;
        s.radius = value(0), s.height = value(1), s.climb = value(2), s.slope = value(3), s.cell = value(4), s.rise = value(5);
        s.tile = std::int32_t(value(6)), s.edge = value(7), s.detail = value(8), s.smallest = std::int32_t(value(9));
        s.check("gen.navmesh");
        const auto& model = r->inputs[0];
        auto source = std::make_shared<Source>();
        std::vector<std::array<float, 16>> places;
        for (const auto& node : nodesOf(model)) {
            std::array<float, 16> m;
            std::copy_n(node.matrix, 16, m.begin());
            if (node.parent >= 0) {
                const auto& p = places[std::size_t(node.parent)];
                auto made = m;
                for (std::size_t c = 0; c < 4; ++c)
                    for (std::size_t k = 0; k < 4; ++k) made[c * 4 + k] = p[k] * m[c * 4] + p[4 + k] * m[c * 4 + 1] + p[8 + k] * m[c * 4 + 2] + p[12 + k] * m[c * 4 + 3];
                m = made;
            }
            places.push_back(m);
            const bool mirrored = m[0] * (m[5] * m[10] - m[6] * m[9]) - m[4] * (m[1] * m[10] - m[2] * m[9]) + m[8] * (m[1] * m[6] - m[2] * m[5]) < 0;
            for (std::uint32_t i = 0; i < node.mesh_count; ++i) {
                const auto& mesh = model.meshes[node.meshes[i]];
                if (mesh.topology != HANIYA_TRIANGLES) continue;
                const auto first = std::uint32_t(source->points.size());
                for (std::uint32_t v = 0; v < mesh.vertex_count; ++v) {
                    const float* p = mesh.positions + v * 3;
                    source->points.push_back({m[0] * p[0] + m[4] * p[1] + m[8] * p[2] + m[12], m[1] * p[0] + m[5] * p[1] + m[9] * p[2] + m[13], m[2] * p[0] + m[6] * p[1] + m[10] * p[2] + m[14]});
                }
                for (std::uint32_t k = 0; k + 2 < mesh.index_count; k += 3)
                    for (const auto one : {0u, mirrored ? 2u : 1u, mirrored ? 1u : 2u}) source->indices.push_back(first + mesh.indices[k + one]);
            }
        }
        if (source->indices.empty()) wrong("the model has no triangles to walk on");
        source->finish();
        World world;
        world.sources.push_back(source);
        Mesh all("gen.navmesh", 1, s, nullptr);
        all.dirty(source->bounds), all.sort();
        std::vector<Piece> pieces(all.waiting.size());
        Workers workers;
        workers.resize(std::max(1u, std::thread::hardware_concurrency() / 2));
        workers.all(pieces.size(), 1, [&](std::size_t i, std::size_t) { pieces[i] = build(s, world, all.waiting[i].x, all.waiting[i].z, 0, nullptr, true); });
        Bytes data(std::begin(kMagic), std::end(kMagic));
        raw(data, s);
        number(data, std::uint32_t(std::count_if(pieces.begin(), pieces.end(), [](const Piece& p) { return p.hash != 0; })));
        for (std::size_t i = 0; i < pieces.size(); ++i) {
            const auto& p = pieces[i];
            if (!p.hash) continue;
            raw(data, all.waiting[i]), raw(data, p.measured.bottom), raw(data, p.measured.top), raw(data, p.measured.hash);
            bytes(data, p.measured.packed), bytes(data, p.bytes);
        }
        out->data(out->ctx, "navigation-recast mesh", data.data(), data.size());
    });
}
}

std::int32_t registerBaking(const haniya::ext::Host& host, HaniyaExtError* err) {
    static const HaniyaOpInputDesc inputs[]{{"model", HANIYA_CONTENT_MODEL, 0}};
    HaniyaOperatorDesc d{};
    d.name = "navmesh", d.version = 1, d.output = HANIYA_CONTENT_DATA;
    d.summary = "The navigation mesh of a model that stands at the origin, for nav.mesh(name, { baked }): large worlds start at once, and more can come on top of it.";
    d.params = kParams, d.param_count = std::uint32_t(std::size(kParams)), d.inputs = inputs, d.input_count = 1, d.evaluate = bake;
    return host.registerOperator(d, err);
}
}
