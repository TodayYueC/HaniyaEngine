#pragma once
// Who walks on the meshes: ways, steering around each other, and links.
#include "Mesh.hpp"
#include <DetourLocalBoundary.h>
#include <DetourObstacleAvoidance.h>
#include <DetourPathCorridor.h>

namespace nav {
constexpr float kSight = 8;             // How far a walker looks for others, in its radius,
constexpr std::size_t kNeighbours = 8;  // and how many of the nearest it minds.

struct AgentColumn { enum : std::size_t { Mesh, Filter, Target, Going, Speed, Acceleration, Radius, Near, Turns, Apart, Avoids, Moves, Velocity }; };

enum class Doing : std::uint8_t {
    Idle,
    Walking,
    Crossing,  // A link.
    Lost,      // It stands where no ground is.
};

// The way of a walker that was saved, until its mesh is there to find it on.
struct Resumed {
    std::vector<Mesh::Lasting> way;
    V3 on, end;
    bool checked;
};

struct Walker {
    Entity entity = 0;
    std::uint64_t number = 0;  // In the order they came: what is added up is added up in it.
    Mesh* mesh = nullptr;
    const Filter* filter = nullptr;
    dtPathCorridor way;
    V3 at, turned{0, 0, 1};  // Where it is, and where it looks, seen from above.
    V3 velocity, wanted, next, push;
    V3 target, goal;  // Where it was told to go, and the ground nearest to that.
    V3 shown;         // The place that was written last.
    V3 from, to, start;  // Of a link that it crosses.
    float crossed = 0, crossing = 0, held = 0;  // Seconds; the last for how long others have been holding it up.
    std::uint64_t link = 0;           // Its hash.
    std::uint64_t checked = 0;        // The version of the mesh when its way was good.
    std::uint32_t steps = 0, waits = 0;
    Doing doing = Doing::Idle;
    bool placed = false, going = false, partial = false, cut = false, asks = false, arrived = false;

    std::unique_ptr<Resumed> resumed;

    // From its component, in every step.
    float speed = 0, acceleration = 0, radius = 0, height = 0, near = 0, turns = 0, apart = 0;
    bool avoids = false, moves = false;
    // Only while a step is made.
    int corners = 0;
    float corner[4 * 3]{};
    unsigned char flags[4]{};
    dtPolyRef polygons[4]{};
    std::vector<std::uint32_t> others;  // Near it, in the list of all.
    bool told = false;                  // It arrived in this step,
    bool turning = false;               // or turned.
    std::uint64_t began = 0;            // The link it began to cross in this step.
};

class Navigation;
class Crowd {
public:
    explicit Crowd(Navigation& all);
    haniya::ext::Table table;
    haniya::ext::ByEntity<Walker> walkers;
    std::uint64_t numbers = 0;
    double milliseconds = 0;
    std::uint32_t planned = 0;  // Ways looked for in the last step.

    void step(const HaniyaSystemCtx* ctx);
    void threads(std::size_t count);
    void leave(const Mesh& mesh);  // It goes: those on it start again.
    template<class Fill> void resume(Entity entity, std::uint64_t number, Fill&& fill) {
        auto& w = make(entity);
        w.number = number, fill(w);
    }

private:
    Walker& make(Entity entity);
    void look(const HaniyaSystemCtx* ctx);
    void locate(Walker& w, V3 place, float seconds, dtNavMeshQuery& query);
    void check(Walker& w, dtNavMeshQuery& query);
    void plan(Walker& w, std::size_t thread);
    void neighbours();
    void steer(Walker& w, dtNavMeshQuery& query);
    void avoid(Walker& w, std::size_t thread, dtNavMeshQuery& query);
    void move(Walker& w, float seconds);
    void part(Walker& w);
    void land(Walker& w, float seconds, dtNavMeshQuery& query);
    void arrive(Walker& w, float seconds);
    void write(const HaniyaSystemCtx* ctx);

    Navigation& all_;
    std::vector<Walker*> list_;  // By their numbers.
    std::vector<std::unique_ptr<dtObstacleAvoidanceQuery>> avoidance_;
    std::map<std::pair<int, int>, std::vector<std::uint32_t>> grid_;
};
}
