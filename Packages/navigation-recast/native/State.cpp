// All of it as bytes, and worlds that go on from them as they would have.
#include "Queries.hpp"

namespace nav {
using haniya::ext::Reader;
using haniya::ext::Writer;
namespace {
constexpr std::uint32_t kFormat = 1;
using Bytes = std::vector<std::uint8_t>;

template<class IO, class T> void bytes(IO& io, T& all) {
    std::uint32_t size = std::uint32_t(all.size());
    io(size);
    if constexpr (IO::reads) {
        const auto from = io.take(size);
        all.assign(from.begin(), from.end());
    } else io.bytes.append(reinterpret_cast<const char*>(all.data()), size);
}
template<class IO, class T> void plain(IO& io, T& all) { io.list(all, [&](auto& v) { io(v); }); }

// What stands for a thing in the world that is made again from its entity: enough to see whether it is still the same.
struct Stub {
    Entity entity = 0;
    std::uint32_t kind = 0;
    std::uint64_t hash = 0;
    Box bounds;
    Way way;
};
struct SavedTile {
    Cell cell;
    std::uint64_t hash = 0;
    Bytes bytes;  // Only of those that are not what the world says any more.
};
struct SavedJob {
    Cell cell;
    std::uint64_t left = 0, hash = 0;
    bool same = false;
    Bytes bytes;
};
struct SavedMesh {
    std::string name, baked;
    Settings settings;
    bool fresh = false;
    std::uint64_t sorted = 0;
    std::vector<SavedTile> tiles;  // In the order they came.
    std::vector<Cell> waiting;
    std::vector<SavedJob> jobs;
};
struct SavedPut {
    std::string name;
    Source source;
};
struct SavedFilter {
    std::string name;
    std::array<float, kKinds> costs{};
};
struct SavedWalker {
    Entity entity = 0;
    std::uint64_t number = 0, link = 0;
    std::vector<Mesh::Lasting> way;
    V3 on, end;  // Of its way.
    V3 places[8];
    float crossed = 0, crossing = 0, held = 0;
    std::uint32_t steps = 0, waits = 0;
    Doing doing = Doing::Idle;
    bool flags[7]{};
};
template<class W> auto placesOf(W& w) { return std::tie(w.at, w.velocity, w.target, w.goal, w.shown, w.from, w.to, w.start); }
template<class W> auto flagsOf(W& w) { return std::tie(w.placed, w.going, w.partial, w.cut, w.asks, w.arrived); }
}

struct Navigation::Saved {
    std::uint64_t since = 0;
    std::vector<Entity> entities;
    Options options;
    std::vector<std::string> areas;
    std::vector<SavedFilter> filters;
    std::vector<SavedPut> put;
    std::vector<Stub> stubs;
    std::vector<SavedMesh> meshes;
    std::vector<SavedWalker> walkers;
    std::uint64_t eras = 0, numbers = 0;

    template<class IO> void body(IO& io) {
        std::uint32_t format = kFormat;
        io(format);
        if (format != kFormat) wrong("the navigation was saved by another version of @haniya/navigation-recast");
        io(options), io(eras), io(numbers);
        io.list(areas, [&](auto& a) { io.text(a); });
        io.list(filters, [&](auto& f) { io.text(f.name), io(f.costs); });
        io.list(put, [&](auto& p) { io.text(p.name), plain(io, p.source.points), plain(io, p.source.indices), io(p.source.area), io(p.source.solid); });
        io.list(stubs, [&](auto& s) { io.entity(s.entity), io(s.kind), io(s.hash), io(s.bounds), io(s.way.from), io(s.way.to); });
        io.list(meshes, [&](auto& m) {
            io.text(m.name), io.text(m.baked), io(m.settings), io(m.fresh), io(m.sorted);
            io.list(m.tiles, [&](auto& t) { io(t.cell), io(t.hash), bytes(io, t.bytes); });
            plain(io, m.waiting);
            io.list(m.jobs, [&](auto& j) { io(j.cell), io(j.left), io(j.hash), io(j.same), bytes(io, j.bytes); });
        });
        io.list(walkers, [&](auto& w) {
            io.entity(w.entity), io(w.number), io(w.link), plain(io, w.way), io(w.on), io(w.end), io(w.places);
            io(w.crossed), io(w.crossing), io(w.held), io(w.steps), io(w.waits), io(w.doing), io(w.flags);
        });
    }
};
bool Navigation::restoring() const { return saved_ && saved_->since == tick; }

std::string Navigation::save(std::vector<Entity>& entities) {
    Saved s;
    s.options = options, s.areas = areas, s.eras = eras_, s.numbers = crowd.numbers;
    for (const auto& [name, f] : filters) s.filters.push_back({name, f.costs});
    for (const auto& [name, source] : put) s.put.push_back({name, *source});
    for (std::uint32_t kind = 0; kind < 3; ++kind)
        placed[kind].each([&](Placed& p) {
            s.stubs.push_back({p.entity, kind, p.source ? p.source->hash : p.mark ? p.mark->hash : p.way ? p.way->hash : 0, p.bounds(), p.way ? *p.way : Way{}});
        });
    for (const auto& m : meshes) {
        SavedMesh to{m->name, m->bakedKey, m->settings, m->fresh, m->sorted, {}, m->waiting, {}};
        std::set<Cell> open(m->waiting.begin(), m->waiting.end());
        for (const auto& j : m->jobs) {
            const auto& piece = j.piece.get();
            to.jobs.push_back({j.cell, j.due > tick ? j.due - tick : 0, piece.hash, piece.same, piece.bytes});
            open.insert(j.cell);
        }
        std::vector<std::pair<Cell, const Mesh::Tile*>> tiles;
        for (const auto& [cell, tile] : m->tiles) tiles.push_back({cell, &tile});
        std::sort(tiles.begin(), tiles.end(), [](const auto& a, const auto& b) { return a.second->came < b.second->came; });
        for (const auto& [cell, tile] : tiles) to.tiles.push_back({cell, tile->hash, open.contains(cell) ? tile->bytes : Bytes{}});
        s.meshes.push_back(std::move(to));
    }
    crowd.walkers.each([&](Walker& w) {
        SavedWalker to;
        to.entity = w.entity, to.number = w.number, to.link = w.link;
        if (w.mesh) for (int i = 0; i < w.way.getPathCount(); ++i) to.way.push_back(w.mesh->lasting(w.way.getPath()[i]));
        std::copy_n(w.way.getPos(), 3, raw(to.on)), std::copy_n(w.way.getTarget(), 3, raw(to.end));
        std::tie(to.places[0], to.places[1], to.places[2], to.places[3], to.places[4], to.places[5], to.places[6], to.places[7]) = placesOf(w);
        to.crossed = w.crossed, to.crossing = w.crossing, to.held = w.held, to.steps = w.steps, to.waits = w.waits, to.doing = w.doing;
        std::tie(to.flags[0], to.flags[1], to.flags[2], to.flags[3], to.flags[4], to.flags[5]) = flagsOf(w);
        to.flags[6] = w.mesh && w.checked == w.mesh->version;
        s.walkers.push_back(std::move(to));
    });
    Writer out{{}, entities};
    s.body(out);
    return std::move(out.bytes);
}

void Navigation::restore(std::string_view from, std::vector<Entity> entities) {
    auto next = std::make_shared<Saved>();
    Reader in{from, entities};
    next->body(in);
    next->since = tick, next->entities = std::move(entities);
    saved_ = std::move(next);
}

void Navigation::applyRestore(const HaniyaSystemCtx* ctx) {
    const auto from = std::move(saved_);
    configure(from->options);
    areas = from->areas, filters.clear(), put.clear(), world_ = nullptr;
    for (const auto& f : from->filters) filters[f.name].costs = f.costs;
    for (auto& p : from->put) p.source.finish(), put.emplace(p.name, std::make_shared<Source>(std::move(p.source)));
    eras_ = std::max(eras_, from->eras);

    std::vector<std::unique_ptr<Mesh>> before = std::move(meshes);
    meshes.clear(), toLoad_.clear();
    for (const auto& m : from->meshes) {
        declare(m.name, m.settings, m.baked);
        // What was there keeps its baked ground and what it knows of late.
        for (auto& old : before)
            if (old && old->name == m.name && old->bakedKey == m.baked && (old->settings == m.settings)) {
                old->clear(), old->era = meshes.back()->era;
                meshes.back() = std::move(old);
                std::erase_if(toLoad_, [&](const Waiting& w) { return w.name == m.name && meshes.back()->baked; });
                break;
            }
    }
    loadBaked(ctx);

    // The things of the world, first as they were then. What the game did since the last look at them is found by the next.
    walking.forget(), grounds.forget(), blocks.forget(), links.forget();
    for (auto& p : placed) p.clear();
    for (auto& m : meshes) m->clear();
    std::vector<Stub> gone;
    for (const auto& s : from->stubs) {
        if (!s.entity) {
            gone.push_back(s);
            continue;
        }
        auto& p = placed[s.kind].add(s.entity);
        if (s.kind == 0) {
            auto source = std::make_shared<Source>();
            source->hash = s.hash, source->bounds = s.bounds, p.source = std::move(source);
        } else if (s.kind == 1) {
            auto mark = std::make_shared<Mark>();
            mark->hash = s.hash, mark->bounds = s.bounds, p.mark = std::move(mark);
        } else {
            auto way = std::make_shared<Way>(s.way);
            way->hash = s.hash, p.way = std::move(way);
        }
    }
    for (std::size_t i = 0; i < meshes.size(); ++i)
        for (const auto& c : from->meshes[i].waiting) meshes[i]->dirty(c);
    for (std::size_t i = 0; i < meshes.size(); ++i) meshes[i]->sorted = std::size_t(from->meshes[i].sorted);
    for (const auto& s : gone) s.kind == 2 ? dirty(s.way) : dirty(s.bounds);
    sync(ctx);

    for (std::size_t i = 0; i < meshes.size(); ++i) {
        auto& m = *meshes[i];
        const auto& was = from->meshes[i];
        std::vector<Piece> pieces(was.tiles.size());
        workers.all(pieces.size(), 1, [&, now = world()](std::size_t k, std::size_t) {
            const auto& t = was.tiles[k];
            if (!t.bytes.empty()) pieces[k].hash = t.hash, pieces[k].bytes = t.bytes;
            else if (const auto* known = m.lately(t.hash)) pieces[k].hash = t.hash, pieces[k].bytes = *known;
            else {
                const Baked* base = nullptr;
                if (m.baked) if (const auto b = m.baked->find(t.cell); b != m.baked->end()) base = &b->second;
                pieces[k] = build(m.settings, *now, t.cell.x, t.cell.z, 0, base, false);
            }
        });
        for (std::size_t k = 0; k < pieces.size(); ++k) m.place(was.tiles[k].cell, pieces[k].hash, std::move(pieces[k].bytes));
        for (const auto& j : was.jobs) {
            std::promise<Piece> done;
            Piece piece;
            piece.hash = j.hash, piece.same = j.same, piece.bytes = j.bytes;
            done.set_value(std::move(piece));
            m.jobs.push_back({j.cell, tick + j.left, done.get_future().share()});
        }
        m.fresh = was.fresh;
    }

    crowd.table.forget(), crowd.walkers.clear();
    crowd.numbers = from->numbers;
    for (const auto& w : from->walkers) if (w.entity) crowd.resume(w.entity, w.number, [&](Walker& to) {
        to.link = w.link;
        placesOf(to) = std::tie(w.places[0], w.places[1], w.places[2], w.places[3], w.places[4], w.places[5], w.places[6], w.places[7]);
        to.crossed = w.crossed, to.crossing = w.crossing, to.held = w.held, to.steps = w.steps, to.waits = w.waits, to.doing = w.doing;
        flagsOf(to) = std::tie(w.flags[0], w.flags[1], w.flags[2], w.flags[3], w.flags[4], w.flags[5]);
        to.resumed = std::make_unique<Resumed>(Resumed{w.way, w.on, w.end, w.flags[6]});
    });
}

void Navigation::loadBaked(const HaniyaSystemCtx* ctx) {
    for (const auto& w : std::exchange(toLoad_, {})) {
        HaniyaBufferView view{};
        std::uint64_t version = 0;
        haniya::ext::call([&](HaniyaExtError* err) { return ctx->data(ctx->ctx, w.key.c_str(), &view, &version, err); });
        Settings settings;
        auto cells = unpack({static_cast<const char*>(view.data), view.count}, settings);
        auto& old = *std::find_if(meshes.begin(), meshes.end(), [&](const auto& m) { return m->name == w.name; });
        auto next = std::make_unique<Mesh>(w.name, old->era, settings, std::move(cells));
        next->bakedKey = w.key, next->threads(workers.size() + 1);
        everything(*next);
        crowd.leave(*old), old = std::move(next);
    }
}
}
