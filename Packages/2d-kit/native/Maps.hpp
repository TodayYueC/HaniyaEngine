#pragma once
// Maps of tiles: which tile lies where, in pieces of 32 x 32 that are made when something lies in them.
#include "Kit.hpp"
#include <array>

namespace kit {
// A cell: 20 bits of tile, 8 of tile set (its place in the list of the map), then how it is turned. -1 is empty; -2 - n asks for terrain n when a map is loaded.
using Cell = std::int32_t;
constexpr Cell kEmpty = -1, kFlipXBit = 1 << 28, kFlipYBit = 1 << 29, kSwapBit = 1 << 30;
constexpr std::uint32_t tileOf(Cell c) noexcept { return std::uint32_t(c) & 0xfffff; }
constexpr std::uint32_t setOf(Cell c) noexcept { return std::uint32_t(c) >> 20 & 0xff; }
constexpr int kSide = 32;

struct TileKind {
    bool solid = false, opaque = false;
    std::vector<V2> shape;          // Of what is solid, from the middle of the cell, a cell being 1 x 1; empty is all of it.
    std::string kind;               // Such as "water".
    std::int32_t terrain = -1;      // Which one it is part of.
    std::vector<std::uint32_t> frames;
    std::vector<float> ends;
    std::string data;               // JSON, for scripts.
};
struct Terrain {
    std::string name;
    std::vector<std::string> joins;             // Others that count as the same.
    std::vector<std::pair<std::uint8_t, std::vector<std::uint32_t>>> tiles;  // Which neighbours belong to it: N 1, NE 2, E 4, SE 8, S 16, SW 32, W 64, NW 128.
    std::array<std::int32_t, 256> best{};       // Into `tiles`, for every case.
};
struct TileSet {
    std::string key;                // Its rules are the data of <key>.rules, its pictures the atlas <key>.
    std::uint64_t version = 0;
    std::uint32_t atlas = 0;
    std::vector<TileKind> tiles;
    std::vector<Terrain> terrains;
    std::vector<std::uint32_t> moving;          // Tiles with several frames.
    std::vector<Frame> still;                   // The frames as they were loaded.
    std::uint32_t number(std::string_view terrain) const;  // Or wrong.
};

struct Point { int x = 0, y = 0; auto operator<=>(const Point&) const = default; };
struct PointHash { std::size_t operator()(Point p) const noexcept { return std::size_t((std::uint64_t(std::uint32_t(p.x)) << 32 | std::uint32_t(p.y)) * 0x9e3779b97f4a7c15ull >> 13); } };

struct Piece {
    std::array<Cell, kSide * kSide> cells;
    std::uint32_t count = 0;        // Of cells that are not empty.
    std::uint32_t edits = 0;        // Another number when a cell changed.
    bool edited = false;            // Unlike what was loaded.
    std::vector<std::pair<V2, V2>> edges;  // Where light ends, with what is solid on the left. Of this piece only.
    std::uint32_t edgesOf = ~0u;    // The edits, of it and those beside it, that they are made of.
};
struct Layer {
    std::string name;
    float z = 0, alpha = 1;
    bool visible = true;
    std::unordered_map<Point, Piece, PointHash> pieces;
};
struct Thing { std::string json; };

enum class Shape : std::uint8_t { Square, Diamond, Hexagon };

struct Map {
    Entity entity = 0;
    std::string key;
    std::uint64_t version = 0;
    Shape shape = Shape::Square;
    float width = 1, height = 1, side = 0;      // Of a cell in units; how long the upright sides of a hexagon are.
    int stagger = 1;                            // Which rows of hexagons lie half a cell to the right.
    std::vector<std::uint32_t> sets;            // Into Maps::sets.
    std::vector<Layer> layers;
    std::string objects;                        // JSON, for scripts.
    std::uint32_t edits = 0;
    std::vector<std::pair<std::uint32_t, Point>> dirty;  // Pieces whose picture is old: layer and place.

    V2 middle(Point p) const noexcept;          // Of a cell, in the space of the entity.
    Point cellAt(V2 at) const noexcept;
    std::vector<V2> outline() const;            // Of a cell around its middle, counter-clockwise.
    Point across(Point p, int edge) const noexcept;  // The cell on the other side of an edge of that.
    std::uint32_t layer(std::string_view name) const;
    Cell get(std::uint32_t layer, Point p) const noexcept;
};

class Maps {
public:
    explicit Maps(Kit& kit);
    void set(const std::string& key);
    void load(const HaniyaSystemCtx* ctx);      // Sets, maps of new entities, and tiles that move on.

    Map& map(Entity e);
    const TileKind& kind(const Map& m, Cell c) const;
    void put(Map& m, std::uint32_t layer, Point p, Cell c);
    void paint(Map& m, std::uint32_t layer, std::span<const Point> cells, std::string_view terrain);  // "" takes it away.
    bool solid(const Map& m, Point p, std::span<const std::uint32_t> layers, bool light = false) const;

    // positions, uvs, uvs1 of the tiles of a piece; ranges of indices for each set as set, first, count.
    void mesh(const Map& m, std::uint32_t layer, Point piece, std::vector<float>& out, std::vector<std::uint32_t>& ranges) const;
    // Closed lines around what is solid, that on the left: a count of points, then those.
    void outlines(const Map& m, std::span<const std::uint32_t> layers, std::optional<std::array<int, 4>> box, std::vector<float>& out) const;
    const std::vector<std::pair<V2, V2>>& lightEdges(Map& m, std::uint32_t layer, Point piece, Piece& p);
    bool way(const Map& m, std::span<const std::uint32_t> layers, Point from, Point to, const Json& how, std::vector<float>& out) const;

    std::string save() const;
    void restore(const Json& saved, std::span<const Entity> entities);

    ByName<std::uint32_t> setNames;
    std::vector<std::unique_ptr<TileSet>> sets;
    ByEntity<Map> all;
    Table table;

private:
    void read(TileSet& s, const Json& j);
    void fill(const HaniyaSystemCtx* ctx, Map& m, std::string_view bytes);
    Cell chosen(const Map& m, std::uint32_t layer, Point p, std::uint32_t set, std::uint32_t terrain) const;
    bool same(const Map& m, std::uint32_t layer, Point p, std::uint32_t set, const Terrain& t) const;
    void edges(const Map& m, std::span<const std::uint32_t> layers, Point p, bool light, const std::vector<V2>& outline, std::vector<std::pair<V2, V2>>& out, std::optional<std::array<int, 4>> box = {}) const;

    Kit& kit_;
    std::vector<std::string> waiting_;          // Sets that were told, before their files are there.
    std::map<Entity, std::vector<std::pair<std::uint32_t, std::pair<Point, std::string>>>> restored_;
};
// Lines from edges that meet, without corners where they go straight on: a count of points, then those. Those that close say it with a negative count.
void chain(std::vector<std::pair<V2, V2>>& edges, float grain, std::vector<float>& out);
}
