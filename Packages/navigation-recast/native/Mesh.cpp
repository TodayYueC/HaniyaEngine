#include "Mesh.hpp"
#include <algorithm>

namespace nav {
namespace {
constexpr int kNodes = 16384;
void need(dtStatus s, const char* what) { if (dtStatusFailed(s)) wrong(std::string("navigation: ") + what + (dtStatusDetail(s, DT_OUT_OF_MEMORY) ? ": out of memory" : " failed")); }
}

Mesh::Mesh(std::string n, std::uint64_t e, const Settings& s, std::shared_ptr<const BakedCells> b) : name(std::move(n)), settings(s), baked(std::move(b)), era(e) {
    clear();
    if (baked) for (const auto& [cell, piece] : *baked) dirty(cell);
}

void Mesh::clear() {
    if (!net_) grow(1);
    // Taken away one by one: nobody who still knows a polygon of them may find another one under its number.
    for (const auto& [cell, tile] : tiles) remove(tile);
    tiles.clear(), waiting.clear(), queued_.clear(), jobs.clear(), sorted = 0;
    ++version;
}

void Mesh::threads(std::size_t count) { searches_.resize(count); }

dtNavMeshQuery& Mesh::query(std::size_t thread, int nodes) {
    auto& s = searches_[thread];
    if (!s.query) s.query = std::make_unique<dtNavMeshQuery>();
    if (s.of != net_.get() || s.nodes < nodes || !s.nodes) {
        s.nodes = std::max({nodes, s.nodes, kNodes}), s.of = net_.get();
        need(s.query->init(net_.get(), s.nodes), "searching");
    }
    return *s.query;
}

void Mesh::grow(std::size_t tilesToCome) {
    if (net_ && tilesToCome <= std::size_t(room_)) return;
    while (std::size_t(room_) < tilesToCome) room_ *= 2;
    auto next = std::make_unique<dtNavMesh>();
    dtNavMeshParams p{};
    p.tileWidth = p.tileHeight = settings.side(), p.maxTiles = room_, p.maxPolys = 1 << 20;
    need(next->init(&p), "making room for a mesh");
    if (net_)
        for (int i = 0; i < net_->getMaxTiles(); ++i) const_cast<dtMeshTile*>(std::as_const(*next).getTile(i))->salt = std::as_const(*net_).getTile(i)->salt;
    net_ = std::move(next);
    // As they came, so that everything is linked as before, and with the numbers they had.
    std::vector<Tile*> all;
    for (auto& [cell, tile] : tiles) if (tile.ref) all.push_back(&tile);
    std::sort(all.begin(), all.end(), [](const Tile* a, const Tile* b) { return a->came < b->came; });
    for (auto* tile : all) add(*tile, tile->ref);
}

void Mesh::add(Tile& tile, dtTileRef at) { need(net_->addTile(tile.bytes.data(), int(tile.bytes.size()), 0, at, &tile.ref), "adding a piece"); }

void Mesh::place(Cell cell, std::uint64_t hash, std::vector<std::uint8_t> bytes) {
    ++version;
    if (const auto it = tiles.find(cell); it != tiles.end()) {
        remove(it->second);
        if (!it->second.bytes.empty() && lately_.emplace(it->second.hash, std::move(it->second.bytes)).second) latelyOrder_.push_back(it->second.hash);
        if (latelyOrder_.size() > 256) lately_.erase(latelyOrder_.front()), latelyOrder_.erase(latelyOrder_.begin());
        tiles.erase(it);
    }
    if (!hash) return;
    if (!bytes.empty()) grow(used_ + 1);
    auto& tile = tiles[cell];
    tile.hash = hash, tile.came = ++came, tile.bytes = std::move(bytes);
    if (tile.bytes.empty()) return;
    add(tile, 0), ++used_;
    polygons += std::size_t(reinterpret_cast<const dtMeshHeader*>(tile.bytes.data())->polyCount);
}
void Mesh::remove(const Tile& tile) {
    if (!tile.ref) return;
    polygons -= std::size_t(reinterpret_cast<const dtMeshHeader*>(tile.bytes.data())->polyCount), --used_;
    need(net_->removeTile(tile.ref, nullptr, nullptr), "taking a piece away");
}

const std::vector<std::uint8_t>* Mesh::lately(std::uint64_t hash) const {
    const auto it = lately_.find(hash);
    return it == lately_.end() ? nullptr : &it->second;
}
void Mesh::sort() { std::sort(waiting.begin() + std::ptrdiff_t(sorted), waiting.end()), sorted = waiting.size(); }

void Mesh::dirty(Cell cell) { if (queued_.insert(cell).second) waiting.push_back(cell); }
void Mesh::dirty(const Box& box) {
    if (box.empty()) return;
    const float side = settings.side(), more = float(settings.border()) * settings.cell;
    const auto at = [&](float v) { return int(std::floor(v / side)); };
    for (int z = at(box.low.z - more); z <= at(box.high.z + more); ++z)
        for (int x = at(box.low.x - more); x <= at(box.high.x + more); ++x) dirty(Cell{x, z});
}

std::size_t Mesh::launch(Workers& workers, const std::shared_ptr<const World>& world, std::uint64_t tick, std::uint64_t delay, std::size_t most) {
    const auto count = std::min(most, waiting.size());
    for (std::size_t i = 0; i < count; ++i) {
        const auto cell = waiting[i];
        queued_.erase(cell);
        // Another one that is on its way comes first, and nobody knows it yet.
        const bool busy = std::any_of(jobs.begin(), jobs.end(), [&](const Job& j) { return j.cell == cell; });
        const auto it = tiles.find(cell);
        const auto before = busy ? ~0ull : it == tiles.end() ? 0 : it->second.hash;
        const Baked* base = nullptr;
        if (baked) if (const auto b = baked->find(cell); b != baked->end()) base = &b->second;
        jobs.push_back({cell, tick + delay, workers.later<Piece>([world, s = settings, cell, before, base, hold = baked] { return build(s, *world, cell.x, cell.z, before, base, false); })});
    }
    waiting.erase(waiting.begin(), waiting.begin() + std::ptrdiff_t(count)), sorted -= count;
    return count;
}

void Mesh::settle(std::uint64_t tick) {
    std::size_t done = 0;
    for (; done < jobs.size() && jobs[done].due <= tick; ++done) {
        const auto& piece = jobs[done].piece.get();
        if (!piece.same) place(jobs[done].cell, piece.hash, piece.bytes);
    }
    jobs.erase(jobs.begin(), jobs.begin() + std::ptrdiff_t(done));
}

void Mesh::finish(Workers& workers, const std::shared_ptr<const World>& world) {
    settle(~0ull), sort();
    const auto cells = std::move(waiting);
    waiting.clear(), queued_.clear(), sorted = 0;
    std::vector<Piece> pieces(cells.size());
    workers.all(cells.size(), 1, [&](std::size_t i, std::size_t) {
        const auto it = tiles.find(cells[i]);
        const Baked* base = nullptr;
        if (baked) if (const auto b = baked->find(cells[i]); b != baked->end()) base = &b->second;
        pieces[i] = build(settings, *world, cells[i].x, cells[i].z, it == tiles.end() ? 0 : it->second.hash, base, false);
    });
    grow(used_ + std::size_t(std::count_if(pieces.begin(), pieces.end(), [](const Piece& p) { return !p.bytes.empty(); })));
    for (std::size_t i = 0; i < cells.size(); ++i)
        if (!pieces[i].same) place(cells[i], pieces[i].hash, std::move(pieces[i].bytes));
}

Mesh::Lasting Mesh::lasting(dtPolyRef ref) const {
    const dtMeshTile* tile = nullptr;
    const dtPoly* poly = nullptr;
    if (!ref || dtStatusFailed(net_->getTileAndPolyByRef(ref, &tile, &poly))) return {0, 0, ~0u};
    return {tile->header->x, tile->header->y, net_->decodePolyIdPoly(ref)};
}
dtPolyRef Mesh::polygon(const Lasting& of) const {
    const auto it = tiles.find({of.x, of.z});
    if (of.polygon == ~0u || it == tiles.end() || !it->second.ref) return 0;
    const auto ref = net_->getPolyRefBase(net_->getTileByRef(it->second.ref)) | dtPolyRef(of.polygon);
    return net_->isValidPolyRef(ref) ? ref : 0;
}

Spot nearest(const Mesh&, dtNavMeshQuery& query, V3 point, V3 reach, const Filter& filter) {
    Spot out;
    need(query.findNearestPoly(raw(point), raw(reach), &filter, &out.polygon, raw(out.point)), "looking for the nearest ground");
    return out;
}

Course course(Mesh& mesh, std::size_t thread, const Spot& from, const Spot& to, const Filter& filter, int most) {
    Course out;
    out.from = from.point, out.to = to.point;
    out.polygons.resize(std::size_t(most));
    int count = 0;
    dtStatus s;
    for (int nodes = 0;; nodes = nodes ? nodes * 4 : kNodes * 4) {
        s = mesh.query(thread, nodes).findPath(from.polygon, to.polygon, raw(from.point), raw(to.point), &filter, out.polygons.data(), &count, most);
        // A search that saw everything there is needs no more room.
        if (!dtStatusDetail(s, DT_OUT_OF_NODES) || nodes >= (1 << 23)) break;
    }
    need(s, "looking for a way");
    out.polygons.resize(std::size_t(count));
    out.cut = dtStatusDetail(s, DT_BUFFER_TOO_SMALL);
    out.complete = !dtStatusDetail(s, DT_PARTIAL_RESULT);
    return out;
}
}
