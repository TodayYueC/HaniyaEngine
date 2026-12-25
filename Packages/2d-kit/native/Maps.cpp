// What maps are made of, how they change, and the meshes of their pieces.
#include "Maps.hpp"
#include <algorithm>
#include <cstring>

namespace kit {
using haniya::ext::nameOf;
namespace {
constexpr int down(int v) noexcept { return v >= 0 ? v / kSide : -((-v + kSide - 1) / kSide); }
constexpr Point pieceOf(Point p) noexcept { return {down(p.x), down(p.y)}; }
constexpr std::size_t indexIn(Point p) noexcept { return std::size_t(p.y - down(p.y) * kSide) * kSide + std::size_t(p.x - down(p.x) * kSide); }
constexpr bool odd(int v) noexcept { return (v & 1) != 0; }
// N, NE, E, SE, S, SW, W, NW.
constexpr Point kAround[]{{0, 1}, {1, 1}, {1, 0}, {1, -1}, {0, -1}, {-1, -1}, {-1, 0}, {-1, 1}};
}

V2 Map::middle(Point p) const noexcept {
    switch (shape) {
    case Shape::Diamond: return {float(p.x + p.y) * width / 2, float(p.y - p.x) * height / 2};
    case Shape::Hexagon: return {(float(p.x) + (odd(p.y) == odd(stagger) ? 0.5f : 0.f)) * width + width / 2, float(p.y) * (height + side) / 2 + height / 2};
    default: return {(float(p.x) + 0.5f) * width, (float(p.y) + 0.5f) * height};
    }
}
std::vector<V2> Map::outline() const {
    const float w = width / 2, h = height / 2, s = side / 2;
    switch (shape) {
    case Shape::Diamond: return {{0, -h}, {w, 0}, {0, h}, {-w, 0}};
    case Shape::Hexagon: return s > 0 ? std::vector<V2>{{0, -h}, {w, -s}, {w, s}, {0, h}, {-w, s}, {-w, -s}} : std::vector<V2>{{0, -h}, {w, 0}, {0, h}, {-w, 0}};
    default: return {{-w, -h}, {w, -h}, {w, h}, {-w, h}};
    }
}
Point Map::across(Point p, int edge) const noexcept {
    if (shape == Shape::Square) {
        constexpr Point to[]{{0, -1}, {1, 0}, {0, 1}, {-1, 0}};
        return {p.x + to[edge].x, p.y + to[edge].y};
    }
    if (shape == Shape::Diamond) {
        constexpr Point to[]{{1, 0}, {0, 1}, {-1, 0}, {0, -1}};
        return {p.x + to[edge].x, p.y + to[edge].y};
    }
    const int right = odd(p.y) == odd(stagger) ? 1 : 0;  // Of the rows above and below.
    if (side > 0) {
        const Point to[]{{right, -1}, {1, 0}, {right, 1}, {right - 1, 1}, {-1, 0}, {right - 1, -1}};
        return {p.x + to[edge].x, p.y + to[edge].y};
    }
    const Point to[]{{right, -1}, {right, 1}, {right - 1, 1}, {right - 1, -1}};
    return {p.x + to[edge].x, p.y + to[edge].y};
}
Point Map::cellAt(V2 at) const noexcept {
    const auto whole = [](float v) { return int(std::floor(v)); };
    if (shape == Shape::Square) return {whole(at.x / width), whole(at.y / height)};
    if (shape == Shape::Diamond) {
        const float a = at.x / width, b = at.y / height;
        return {whole(a - b + 0.5f), whole(a + b + 0.5f)};
    }
    // The nearest of those whose middle is around, measured as the cell is wide and high.
    const int row = whole(at.y / ((height + side) / 2));
    Point best;
    float least = 1e30f;
    const auto corners = outline();
    for (int y = row - 1; y <= row + 1; ++y)
        for (int x = whole(at.x / width) - 1; x <= whole(at.x / width) + 1; ++x) {
            const V2 d = at - middle({x, y});
            float outside = -1e30f;
            for (std::size_t i = 0; i < corners.size(); ++i) {
                const V2 a = corners[i], b = corners[(i + 1) % corners.size()];
                outside = std::max(outside, -cross(b - a, d - a) / std::sqrt(dot(b - a, b - a)));
            }
            if (outside < least) least = outside, best = {x, y};
        }
    return best;
}
std::uint32_t Map::layer(std::string_view name) const {
    for (std::uint32_t i = 0; i < layers.size(); ++i) if (layers[i].name == name) return i;
    std::string known;
    for (const auto& l : layers) known += (known.empty() ? "" : ", ") + l.name;
    wrong("map " + key + " has no layer \"" + std::string(name) + "\"; it has " + (known.empty() ? "none" : known), HANIYA_EXT_MISSING);
}
Cell Map::get(std::uint32_t layer, Point p) const noexcept {
    const auto& pieces = layers[layer].pieces;
    const auto it = pieces.find(pieceOf(p));
    return it == pieces.end() ? kEmpty : it->second.cells[indexIn(p)];
}

Maps::Maps(Kit& kit) : table("kit2d.TileMap", {textColumn("map")}), kit_(kit) {}

void Maps::set(const std::string& key) {
    kit_.atlas(key);
    if (const auto it = setNames.find(key); it != setNames.end()) return void(sets[it->second]->version = 0);
    setNames.emplace(key, std::uint32_t(sets.size()));
    sets.push_back(std::make_unique<TileSet>());
    sets.back()->key = key;
    for (std::uint32_t i = 0; i < kit_.atlases.size(); ++i) if (kit_.atlases[i]->key == key) sets.back()->atlas = i;
}

std::uint32_t TileSet::number(std::string_view terrain) const {
    for (std::uint32_t i = 0; i < terrains.size(); ++i) if (terrains[i].name == terrain) return i;
    std::string known;
    for (const auto& t : terrains) known += (known.empty() ? "" : ", ") + t.name;
    wrong("tile set " + key + " has no terrain \"" + std::string(terrain) + "\"; it has " + (known.empty() ? "none" : known), HANIYA_EXT_MISSING);
}

void Maps::read(TileSet& s, const Json& j) {
    const auto& atlas = *kit_.atlases[s.atlas];
    s.tiles.assign(atlas.frames.size(), {});
    s.terrains.clear(), s.moving.clear(), s.still = atlas.frames;
    const auto tile = [&](std::int64_t n, const std::string& where) {
        if (n < 0 || n >= std::int64_t(s.tiles.size())) wrong("tile set " + s.key + ": " + where + " names tile " + std::to_string(n) + ", but its picture has " + std::to_string(s.tiles.size()), HANIYA_EXT_OUT_OF_RANGE);
        return std::uint32_t(n);
    };
    for (const auto& [number, t] : j.at("tiles").items()) {
        auto& k = s.tiles[tile(std::stoll(number), "tiles")];
        k.solid = t.value("solid", false), k.opaque = t.value("opaque", k.solid), k.kind = t.value("kind", "");
        if (t.contains("data")) k.data = t["data"].dump();
        if (t.contains("shape")) {
            for (const auto& p : t["shape"]) k.shape.push_back({p[0], p[1]});
            float area = 0;
            for (std::size_t i = 0; i < k.shape.size(); ++i) area += cross(k.shape[i], k.shape[(i + 1) % k.shape.size()]);
            if (k.shape.size() < 3 || area == 0) wrong("tile set " + s.key + ": the shape of tile " + number + " needs three corners or more that are not in a line");
            if (area < 0) std::ranges::reverse(k.shape);
        }
        if (t.contains("animation")) {
            float end = 0;
            for (const auto& f : t["animation"]) k.frames.push_back(tile(f[0], "an animation")), k.ends.push_back(end += f[1].get<float>());
            if (!(end > 0)) wrong("tile set " + s.key + ": the animation of tile " + number + " takes no time");
            s.moving.push_back(std::uint32_t(std::stoul(number)));
        }
    }
    for (const auto& t : j.at("terrains")) {
        Terrain terrain;
        terrain.name = t.at("name");
        t.at("joins").get_to(terrain.joins);
        for (const auto& [mask, tiles] : t.at("tiles").items()) {
            auto& [bits, list] = terrain.tiles.emplace_back();
            bits = std::uint8_t(std::stoul(mask));
            for (const std::int64_t n : tiles) {
                auto& of = s.tiles[tile(n, "terrain " + terrain.name)].terrain;
                if (of >= 0 && of != std::int32_t(s.terrains.size())) wrong("tile set " + s.key + ": tile " + std::to_string(n) + " belongs to two terrains");
                of = std::int32_t(s.terrains.size()), list.push_back(std::uint32_t(n));
            }
        }
        if (terrain.tiles.empty()) wrong("tile set " + s.key + ": terrain " + terrain.name + " has no tiles");
        for (int mask = 0; mask < 256; ++mask) {
            // The tile that is wrong at the fewest sides; corners count less, and only where both sides beside them belong to it.
            int least = 1 << 20;
            for (std::size_t i = 0; i < terrain.tiles.size(); ++i) {
                int off = 0;
                for (int b = 0; b < 8; ++b)
                    if ((terrain.tiles[i].first ^ mask) >> b & 1) off += b & 1 ? 1 : 8;
                if (off < least) least = off, terrain.best[std::size_t(mask)] = std::int32_t(i);
            }
        }
        s.terrains.push_back(std::move(terrain));
    }
}

void Maps::load(const HaniyaSystemCtx* ctx) {
    const auto data = [&](const std::string& key, std::uint64_t& version) {
        HaniyaBufferView bytes{};
        call([&](HaniyaExtError* err) { return ctx->data(ctx->ctx, key.c_str(), &bytes, &version, err); });
        return std::string_view(static_cast<const char*>(bytes.data), bytes.count);
    };
    for (auto& s : sets) {
        std::uint64_t version = 0;
        const auto bytes = data(s->key + ".rules", version);
        version = version * 31 + kit_.atlases[s->atlas]->version;
        if (version == s->version) continue;
        read(*s, Json::parse(bytes));
        s->version = version;
        all.each([&](Map& m) { if (std::ranges::find(m.sets, std::uint32_t(&s - sets.data())) != m.sets.end()) m.version = 0; });
    }
    // Tiles that move: their frame is that of another tile for a while.
    for (auto& s : sets) {
        auto& atlas = *kit_.atlases[s->atlas];
        const double now = double(ctx->tick) * ctx->dt;
        for (const auto tile : s->moving) {
            const auto& k = s->tiles[tile];
            const float at = float(std::fmod(now, double(k.ends.back())));
            const auto i = std::min(std::size_t(std::ranges::upper_bound(k.ends, at) - k.ends.begin()), k.ends.size() - 1);
            if (std::memcmp(&atlas.frames[tile], &s->still[k.frames[i]], sizeof(Frame)) != 0) atlas.frames[tile] = s->still[k.frames[i]], ++atlas.changes;
        }
    }
    table.read(ctx);
    for (const auto entity : table.gone()) all.take(entity);
    for (std::size_t row = 0; row < table.size(); ++row) {
        const auto entity = table.entity(row);
        const std::string key(table.text(0, row));
        auto* m = all.find(entity);
        if (m && m->key == key && key.empty()) continue;
        if (m && m->key != key) all.take(entity), m = nullptr;
        if (!m) m = &all.add(entity), m->key = key;
        if (key.empty()) continue;
        std::uint64_t version = 0;
        const auto bytes = data(key, version);
        if (version == m->version) continue;
        try {
            fill(ctx, *m, bytes);
        } catch (const haniya::ext::Failure& f) {
            wrong(nameOf(ctx, entity) + ": map " + key + ": " + f.message, f.code);
        }
        m->version = version;
        if (const auto saved = restored_.find(entity); saved != restored_.end()) {
            for (const auto& [layer, piece] : saved->second) {
                if (layer >= m->layers.size()) continue;  // The game has fewer now.
                auto& p = m->layers[layer].pieces[piece.first];
                if (piece.second.size() != sizeof(p.cells)) wrong("the saved cells of map " + key + " are damaged", HANIYA_EXT_CORRUPT);
                std::memcpy(p.cells.data(), piece.second.data(), sizeof(p.cells));
                p.count = std::uint32_t(kSide * kSide - std::ranges::count(p.cells, kEmpty)), p.edited = true, ++p.edits;
                m->dirty.emplace_back(layer, piece.first);
            }
            restored_.erase(saved);
        }
    }
}

// JSON up to a zero, then the cells of layer after layer, rows from the bottom.
void Maps::fill(const HaniyaSystemCtx*, Map& m, std::string_view bytes) {
    const auto end = bytes.find('\0');
    if (end == bytes.npos) wrong("this is no map; tiles.map makes them", HANIYA_EXT_CORRUPT);
    const auto j = Json::parse(bytes.substr(0, end));
    bytes.remove_prefix((end + 4) / 4 * 4);
    const std::string shape = j.at("shape");
    m.shape = shape == "square" ? Shape::Square : shape == "isometric" ? Shape::Diamond : Shape::Hexagon;
    m.width = j.at("cell")[0], m.height = j.at("cell")[1], m.side = j.at("side"), m.stagger = j.at("stagger"), m.objects = j.at("objects").dump();
    m.sets.clear();
    for (const std::string name : j.at("sets")) {
        const auto it = setNames.find(name);
        if (it == setNames.end()) wrong("there is no tile set \"" + name + "\"; tiles.set makes them", HANIYA_EXT_MISSING);
        m.sets.push_back(it->second);
    }
    for (std::uint32_t i = 0; i < m.layers.size(); ++i) for (const auto& [at, piece] : m.layers[i].pieces) m.dirty.emplace_back(i, at);
    m.layers.clear();
    struct Wish { std::uint32_t layer; Point at; std::uint32_t terrain; };
    std::vector<Wish> wishes;
    for (const auto& l : j.at("layers")) {
        const auto index = std::uint32_t(m.layers.size());
        auto& layer = m.layers.emplace_back();
        layer.name = l.at("name"), layer.z = l.at("z"), layer.alpha = l.at("alpha"), layer.visible = l.at("visible");
        const int x0 = l.at("x"), y0 = l.at("y"), w = l.at("width"), h = l.at("height");
        const auto size = std::size_t(w) * std::size_t(h) * 4;
        if (bytes.size() < size) wrong("its cells are cut short", HANIYA_EXT_CORRUPT);
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                Cell c;
                std::memcpy(&c, bytes.data() + (std::size_t(y) * std::size_t(w) + std::size_t(x)) * 4, 4);
                if (c == kEmpty) continue;
                const Point at{x0 + x, y0 + y};
                if (c < kEmpty) {
                    // Any tile of it, until its neighbours are there too.
                    wishes.push_back({index, at, std::uint32_t(-2 - c)});
                    const auto set = std::uint32_t(-2 - c) >> 20, terrain = std::uint32_t(-2 - c) & 0xfffff;
                    c = Cell(set << 20 | sets[m.sets.at(set)]->terrains.at(terrain).tiles[0].second[0]);
                }
                if (setOf(c) >= m.sets.size() || tileOf(c) >= sets[m.sets[setOf(c)]]->tiles.size())
                    wrong("layer " + layer.name + " has tile " + std::to_string(tileOf(c)) + " at " + std::to_string(at.x) + ", " + std::to_string(at.y) + ", but " +
                          (setOf(c) >= m.sets.size() ? "no such tile set" : "tile set " + sets[m.sets[setOf(c)]]->key + " has " + std::to_string(sets[m.sets[setOf(c)]]->tiles.size())), HANIYA_EXT_OUT_OF_RANGE);
                auto& piece = layer.pieces.try_emplace(pieceOf(at)).first->second;
                if (!piece.count) piece.cells.fill(kEmpty);
                piece.cells[indexIn(at)] = c, ++piece.count;
            }
        bytes.remove_prefix(size);
        for (const auto& [at, piece] : layer.pieces) m.dirty.emplace_back(index, at);
    }
    for (const auto& w : wishes) m.layers[w.layer].pieces.at(pieceOf(w.at)).cells[indexIn(w.at)] = chosen(m, w.layer, w.at, w.terrain >> 20, w.terrain & 0xfffff);
    ++m.edits;
}

Map& Maps::map(Entity e) {
    if (auto* m = all.find(e); m && !m->layers.empty()) return *m;
    wrong(table.row(e) >= 0 ? "the map of this entity is not there yet: a TileMap is ready in the step after it was added" : "this entity has no TileMap", HANIYA_EXT_MISSING);
}
const TileKind& Maps::kind(const Map& m, Cell c) const { return sets[m.sets[setOf(c)]]->tiles[tileOf(c)]; }

bool Maps::same(const Map& m, std::uint32_t layer, Point p, std::uint32_t set, const Terrain& t) const {
    const auto c = m.get(layer, p);
    if (c == kEmpty || setOf(c) != set) return false;
    const auto& s = *sets[m.sets[set]];
    const auto of = s.tiles[tileOf(c)].terrain;
    return of >= 0 && (s.terrains[std::size_t(of)].name == t.name || std::ranges::find(t.joins, s.terrains[std::size_t(of)].name) != t.joins.end());
}
Cell Maps::chosen(const Map& m, std::uint32_t layer, Point p, std::uint32_t set, std::uint32_t terrain) const {
    const auto& t = sets[m.sets[set]]->terrains[terrain];
    int mask = 0;
    for (int i = 0; i < 8; i += 2) mask |= same(m, layer, {p.x + kAround[i].x, p.y + kAround[i].y}, set, t) << i;
    for (int i = 1; i < 8; i += 2)
        if (mask >> (i - 1) & 1 && mask >> ((i + 1) % 8) & 1) mask |= same(m, layer, {p.x + kAround[i].x, p.y + kAround[i].y}, set, t) << i;
    const auto& list = t.tiles[std::size_t(t.best[std::size_t(mask)])].second;
    // One of several by its place, so that it stays the same however often it is asked.
    auto h = PointHash{}(p) * 0xff51afd7ed558ccdull;
    return Cell(set << 20 | list[std::size_t(h >> 33) % list.size()]);
}

void Maps::put(Map& m, std::uint32_t layer, Point p, Cell c) {
    if (c != kEmpty) {
        if (c < 0 || setOf(c) >= m.sets.size()) wrong("map " + m.key + " has no tile set for this cell");
        if (const auto& s = *sets[m.sets[setOf(c)]]; tileOf(c) >= s.tiles.size()) wrong("tile set " + s.key + " has " + std::to_string(s.tiles.size()) + " tiles, not one with the number " + std::to_string(tileOf(c)), HANIYA_EXT_OUT_OF_RANGE);
    }
    const auto at = pieceOf(p);
    auto& pieces = m.layers[layer].pieces;
    auto it = pieces.find(at);
    if (it == pieces.end()) {
        if (c == kEmpty) return;
        it = pieces.try_emplace(at).first;
        it->second.cells.fill(kEmpty);
    }
    auto& piece = it->second;
    auto& cell = piece.cells[indexIn(p)];
    if (cell == c) return;
    piece.count += std::uint32_t(c != kEmpty) - std::uint32_t(cell != kEmpty);
    cell = c, ++piece.edits, piece.edited = true, ++m.edits;
    if (std::ranges::find(m.dirty, std::pair{layer, at}) == m.dirty.end()) m.dirty.emplace_back(layer, at);
}

void Maps::paint(Map& m, std::uint32_t layer, std::span<const Point> cells, std::string_view terrain) {
    if (m.shape == Shape::Hexagon) wrong("terrains are for square and isometric maps");
    std::uint32_t set = 0, number = 0;
    if (!terrain.empty()) {
        const auto has = [&](std::uint32_t s) { return std::ranges::any_of(sets[s]->terrains, [&](const auto& t) { return t.name == terrain; }); };
        const auto it = std::ranges::find_if(m.sets, has);
        if (it == m.sets.end()) (void)sets[m.sets.at(0)]->number(terrain);
        set = std::uint32_t(it - m.sets.begin()), number = sets[*it]->number(terrain);
    }
    for (const auto p : cells) put(m, layer, p, terrain.empty() ? kEmpty : Cell(set << 20 | sets[m.sets[set]]->terrains[number].tiles[0].second[0]));
    // Then all that see one of them.
    std::vector<Point> seen(cells.begin(), cells.end());
    for (const auto p : cells) for (const auto d : kAround) seen.push_back({p.x + d.x, p.y + d.y});
    std::ranges::sort(seen);
    seen.erase(std::unique(seen.begin(), seen.end()), seen.end());
    for (const auto p : seen) {
        const auto c = m.get(layer, p);
        if (c == kEmpty) continue;
        const auto of = kind(m, c).terrain;
        if (of >= 0) put(m, layer, p, chosen(m, layer, p, setOf(c), std::uint32_t(of)));
    }
}

void Maps::mesh(const Map& m, std::uint32_t layer, Point at, std::vector<float>& out, std::vector<std::uint32_t>& ranges) const {
    const auto it = m.layers[layer].pieces.find(at);
    if (it == m.layers[layer].pieces.end() || !it->second.count) return;
    const auto& piece = it->second;
    std::vector<float> uvs, more;
    const V2 cornerOfCell{-m.width / 2, -m.height / 2};
    for (std::uint32_t set = 0; set < m.sets.size(); ++set) {
        const auto first = std::uint32_t(out.size() / 12 * 6);
        const auto& s = *sets[m.sets[set]];
        // What is further away first, where tiles are larger than their cells.
        for (int i = 0; i < kSide * kSide; ++i) {
            const int y = kSide - 1 - i / kSide, x = i % kSide;
            const auto c = piece.cells[std::size_t(y * kSide + x)];
            if (c == kEmpty || setOf(c) != set) continue;
            const auto tile = tileOf(c);
            const auto& f = s.still[tile];
            const float w = f.width * f.unit, h = f.height * f.unit;
            const V2 low = m.middle({at.x * kSide + x, at.y * kSide + y}) + cornerOfCell;  // Larger ones stand on the bottom of their cell.
            const bool swap = c & kSwapBit;
            for (int k = 0; k < 4; ++k) {
                const float px = k == 1 || k == 2 ? 1.f : 0.f, py = k >= 2 ? 1.f : 0.f;
                out.insert(out.end(), {low.x + px * (swap ? h : w), low.y + py * (swap ? w : h), 0});
                float u = px, v = 1 - py;
                if (c & kFlipXBit) u = 1 - u;
                if (c & kFlipYBit) v = 1 - v;
                if (swap) std::swap(u, v);
                uvs.insert(uvs.end(), {u * f.width, v * f.height});
                more.insert(more.end(), {float(tile), 1});
            }
        }
        if (const auto count = std::uint32_t(out.size() / 12 * 6) - first) ranges.insert(ranges.end(), {set, first, count});
    }
    out.insert(out.end(), uvs.begin(), uvs.end());
    out.insert(out.end(), more.begin(), more.end());
}

std::string Maps::save() const {
    Json out = Json::array();
    const_cast<ByEntity<Map>&>(all).each([&](const Map& m) {
        Json pieces = Json::array();
        for (std::uint32_t i = 0; i < m.layers.size(); ++i) {
            std::vector<Point> places;
            for (const auto& [at, p] : m.layers[i].pieces) if (p.edited) places.push_back(at);
            std::ranges::sort(places);
            for (const auto at : places) {
                const auto& cells = m.layers[i].pieces.at(at).cells;
                pieces.push_back({i, at.x, at.y, haniya::ext::toText({reinterpret_cast<const char*>(cells.data()), sizeof(cells)})});
            }
        }
        if (!pieces.empty()) out.push_back({{"map", m.key}, {"pieces", std::move(pieces)}});
    });
    return out.dump();
}

void Maps::restore(const Json& saved, std::span<const Entity> entities) {
    all.clear(), table.forget(), restored_.clear();
    std::size_t i = 0;
    for (const auto& m : saved) {
        const auto entity = entities[i++];
        if (!entity) continue;
        for (const auto& p : m.at("pieces")) restored_[entity].push_back({p[0], {Point{p[1], p[2]}, haniya::ext::fromText(p[3].get<std::string>())}});
    }
}
}
