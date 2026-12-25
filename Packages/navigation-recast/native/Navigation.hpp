#pragma once
// Everything the package knows: what is walked on, the meshes made of it, and who walks.
#include "Mesh.hpp"
#include "Walker.hpp"
#include <haniya/ext_save.hpp>
#include <memory>
#include <optional>

namespace nav {
using haniya::ext::ByEntity;
using haniya::ext::Column;
using haniya::ext::Row;
using haniya::ext::Table;
using haniya::ext::textColumn;

// In the order of the fields in src/components.ts.
struct GroundColumn { enum : std::size_t { Area, Solid }; };
struct BlockColumn { enum : std::size_t { Kind, Size, Center, Area }; };
struct LinkColumn { enum : std::size_t { From, To, Both, Radius, Area }; };

struct Options {
    std::uint32_t threads = 0;  // Beside that of the game; 0 is half of what the computer has.
    std::uint32_t pieces = 8;   // Sent to the workers in a step,
    std::uint32_t delay = 4;    // and put in place so many steps later, on every computer.
    std::uint32_t ways = 64;    // Of walkers, looked for in a step.
};

// What an entity gives to the world, and what it was made of.
struct Placed {
    Entity entity = 0;
    std::vector<Entity> parts;  // It and what hangs on it, as far as it counts,
    std::vector<std::uint64_t> meshes, versions;  // and what they show.
    std::shared_ptr<const Source> source;
    std::shared_ptr<const Mark> mark;
    std::shared_ptr<const Way> way;
    Box bounds() const { return source ? source->bounds : mark ? mark->bounds : Box{}; }
};

class Navigation {
public:
    explicit Navigation(const HaniyaHostApi* api);
    haniya::ext::Host host;
    Workers workers;
    Options options;
    std::vector<std::unique_ptr<Mesh>> meshes;  // The first one is that of everybody who names none.
    std::vector<std::string> areas;             // Kinds 1 and on; the plain one has no name.
    std::map<std::string, Filter, std::less<>> filters;
    Crowd crowd;
    double milliseconds = 0;
    std::uint64_t tick = 0;

    Table grounds, blocks, links, walking;  // The last one only says who has an Agent.
    ByEntity<Placed> placed[3];  // Of each table.
    std::map<std::string, std::shared_ptr<const Source>, std::less<>> put;

    // Settings.cpp
    void configure(const Options& o);
    void declare(const std::string& name, const Settings& s, const std::string& bakedKey);
    std::uint8_t area(const std::string& name);  // Its number; a new name gets one.
    std::string areaName(std::uint8_t number) const;
    void filter(const std::string& name, const std::vector<std::string>& areas, std::span<const float> costs);
    const Filter& filterOf(std::string_view name) const;
    Mesh& mesh(std::string_view name);
    void source(const std::string& name, std::shared_ptr<const Source> next);

    // System.cpp
    void ready(const HaniyaSystemCtx* ctx);  // Begins a step: what changed is found and made anew.
    void walk(const HaniyaSystemCtx* ctx);   // Everybody takes a step.
    void settle();                           // All that waits, now.
    Entity linkOf(std::uint64_t id) const;   // The entity with the Link that a mesh knows by this number, or 0.

    // State.cpp
    std::string save(std::vector<Entity>& entities);
    void restore(std::string_view bytes, std::vector<Entity> entities);

    // What functions hand out stays here until they are called again.
    struct Answers {
        std::vector<float> numbers;
        std::vector<double> counts;
        std::vector<std::uint64_t> longs;
        std::vector<Entity> links;
        std::string text;
    } answers;

private:
    void sync(const HaniyaSystemCtx* ctx);
    void look(const HaniyaSystemCtx* ctx, Table& table, ByEntity<Placed>& known, int kind, std::uint64_t since);
    void ground(const HaniyaSystemCtx* ctx, std::size_t row, Placed& p);
    void block(const HaniyaSystemCtx* ctx, std::size_t row, Placed& p);
    void link(const HaniyaSystemCtx* ctx, std::size_t row, Placed& p);
    void changed(const Placed& before, const Placed& now);
    void dirty(const Box& box);
    void dirty(const Way& way);
    static void dirty(Mesh& m, const Way& way);
    void everything(Mesh& m);  // All that is known, for a mesh that knows nothing.
    void loadBaked(const HaniyaSystemCtx* ctx);
    std::shared_ptr<const World> world();
    void applyRestore(const HaniyaSystemCtx* ctx);

    struct Waiting { std::string name, key; Settings settings; };
    std::vector<Waiting> toLoad_;  // Meshes whose ground was measured while the game was built.
    std::shared_ptr<const World> world_;
    std::vector<Entity> parts_;  // Only while the world is looked at.
    std::vector<std::uint64_t> shown_, versions_;
    std::uint64_t seen_ = 0, eras_ = 0;
    struct Saved;
    bool restoring() const;  // What this step does is put back when it ends.
    std::shared_ptr<Saved> saved_;
};
}
