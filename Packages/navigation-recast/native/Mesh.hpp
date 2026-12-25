#pragma once
// One navigation mesh: its pieces, those that wait to be made anew, and the searches on it.
#include "Ground.hpp"
#include "Workers.hpp"
#include <DetourCommon.h>
#include <DetourMath.h>
#include <DetourNavMesh.h>
#include <DetourNavMeshQuery.h>
#include <map>
#include <memory>
#include <set>

namespace nav {
constexpr std::size_t kKinds = 64;  // Of ground.
// What each kind of ground costs; ground that costs infinitely much is not walked on.
struct Filter final : dtQueryFilter {
    std::array<float, kKinds> costs;
    float cheapest = 1;
    Filter() { costs.fill(1); }
    bool passFilter(dtPolyRef, const dtMeshTile*, const dtPoly* poly) const override { return std::isfinite(costs[poly->getArea()]); }
    float getCost(const float* a, const float* b, dtPolyRef, const dtMeshTile*, const dtPoly*, dtPolyRef, const dtMeshTile*, const dtPoly* at, dtPolyRef, const dtMeshTile*, const dtPoly*) const override {
        return dtVdist(a, b) * costs[at->getArea()];
    }
};

struct Cell {
    int x = 0, z = 0;
    auto operator<=>(const Cell&) const = default;
};
using BakedCells = std::map<Cell, Baked>;

class Mesh {
public:
    struct Tile {
        dtTileRef ref = 0;                // 0 where nobody can stand.
        std::uint64_t hash = 0, came = 0;  // When, counted in pieces: links between them are in this order.
        std::vector<std::uint8_t> bytes;  // Detour works in them.
    };
    struct Job {
        Cell cell;
        std::uint64_t due = 0;
        std::shared_future<Piece> piece;
    };
    std::string name;
    Settings settings;
    std::string bakedKey;
    std::shared_ptr<const BakedCells> baked;
    std::map<Cell, Tile> tiles;
    std::vector<Cell> waiting;  // In the order they came; a piece is in it once.
    std::size_t sorted = 0;     // So many of them are from earlier steps. Those of one step have the order of their places.
    std::vector<Job> jobs;
    std::uint64_t era;                    // No other mesh has the same, also none of the same name.
    std::uint64_t version = 1, came = 0;  // The version is another one after every change.
    bool fresh = true;                    // Nothing has been made yet.
    std::size_t polygons = 0;

    Mesh(std::string name, std::uint64_t era, const Settings& settings, std::shared_ptr<const BakedCells> baked);
    void dirty(const Box& box);
    void dirty(Cell cell);
    // Sends up to `most` pieces to the workers, and puts in place those that are due.
    std::size_t launch(Workers& workers, const std::shared_ptr<const World>& world, std::uint64_t tick, std::uint64_t delay, std::size_t most);
    void settle(std::uint64_t tick);
    // Everything that waits, before it returns.
    void finish(Workers& workers, const std::shared_ptr<const World>& world);
    void place(Cell cell, std::uint64_t hash, std::vector<std::uint8_t> bytes);
    void sort();  // Those that came since the last time.
    void clear();
    // A piece that was there lately, by its hash: who goes back in time finds it as it was.
    const std::vector<std::uint8_t>* lately(std::uint64_t hash) const;

    const dtNavMesh& net() const noexcept { return *net_; }
    void threads(std::size_t count);
    // For a thread, with room for at least so many places on its way. Larger ones replace it.
    dtNavMeshQuery& query(std::size_t thread, int nodes = 0);

    // Polygons by what lasts, the place of their piece and their number in it, for states that are saved.
    struct Lasting { std::int32_t x, z; std::uint32_t polygon; };
    Lasting lasting(dtPolyRef ref) const;
    dtPolyRef polygon(const Lasting& of) const;

private:
    void add(Tile& tile, dtTileRef at);
    void remove(const Tile& tile);
    void grow(std::size_t tilesToCome);
    std::unique_ptr<dtNavMesh> net_;
    int room_ = 256;
    std::size_t used_ = 0;  // Tiles with ground.
    std::set<Cell> queued_;
    std::map<std::uint64_t, std::vector<std::uint8_t>> lately_;
    std::vector<std::uint64_t> latelyOrder_;
    struct Search {
        std::unique_ptr<dtNavMeshQuery> query;
        int nodes = 0;
        const dtNavMesh* of = nullptr;
    };
    std::vector<Search> searches_;
};

inline const float* raw(const V3& v) noexcept { return &v.x; }
inline float* raw(V3& v) noexcept { return &v.x; }
inline V3 vec(const float* p) noexcept { return {p[0], p[1], p[2]}; }
inline V3 vec(const haniya::ext::Table& table, std::size_t column, std::size_t row) noexcept { return vec(table.at<float>(column, row)); }

// From one place to another. Detour's words for them, and never out of room.
struct Course {
    std::vector<dtPolyRef> polygons;
    V3 from, to;            // On the mesh.
    bool complete = false;  // Whether it ends where it should, and
    bool cut = false;       // whether there is more of it than was asked for.
};
struct Spot {
    dtPolyRef polygon = 0;
    V3 point;
};
Spot nearest(const Mesh&, dtNavMeshQuery&, V3 point, V3 reach, const Filter&);
Course course(Mesh&, std::size_t thread, const Spot& from, const Spot& to, const Filter&, int most);
}
