#pragma once
// What every animated entity plays, and how that becomes its pose once a step.
#include "Model.hpp"
#include <functional>
#include <optional>

namespace anim {
using haniya::ext::ByEntity;
using haniya::ext::Host;
using haniya::ext::Row;
using haniya::ext::Table;
using Entity = std::uint64_t;

// The columns of src/components.ts.
namespace animator { enum { Model, Sources, Names, Motion, Turns, Start, Speed }; }
namespace drives { enum { Of, Joint, Weight }; }

// Clips that run in step, such as a walk and a run: each has its share, and all are at the same part of their length.
struct Playing {
    std::string name;
    float share = 1;
    const Clip* clip = nullptr;
};
struct Group {
    std::vector<Playing> clips;
    double phase = 0;       // From 0 to 1.
    float speed = 1;
    float weight = 1;       // How much of it covers what played before,
    float fade = 0;         // and how much more of it a second adds.
    float leave = 0;        // Seconds over which a layer lets go before the clip ends.
    bool loop = true, ended = false;
    float seconds() const;
    const Playing& main() const;  // With the largest share.
};
struct Masked {
    std::string joint;
    float weight = 1;
};
struct Layer {
    int number = 0;
    std::vector<Group> groups;  // Each covers those before it.
    float weight = 1;           // As the game set it.
    float shown = 1, toward = 1, rate = 0;  // Of it, while the layer comes or goes.
    bool additive = false;
    std::string from;           // The clip whose first moment changes nothing; none is the rest pose.
    std::vector<Masked> mask;   // None: everything. With what hangs on them.
    std::vector<float> joints;  // Of the mask, for each joint.
};

// What a joint does beside the clips, for one step.
struct Goal {
    enum Kind : std::uint32_t { Reach, Look, Move, Turn, Place };
    Kind kind = Reach;
    std::vector<int> joints;
    std::vector<float> values;
};
struct Foot {
    std::string joint;
    float height = 0;        // Of the ground there above the entity; follows `wanted` in time.
    V3 normal{0, 1, 0};
    float wanted = 0;
    V3 wantedNormal{0, 1, 0};
};
struct Feet {
    std::vector<Foot> all;
    std::string hips;
    float weight = 0, toward = 0, speed = 12;
    float drop = 0;          // Of the hips.
};
struct Driven {
    int joint = 0;
    Entity by = 0;
    float weight = 1;
};

// How far the character came in a time, seen from where it stood: a turn around the upright axis, then a move.
struct Step {
    V3 move;
    Quat turn;
};
inline Step operator*(const Step& a, const Step& b) noexcept { return {a.move + anim::turn(a.turn, b.move), unit(a.turn * b.turn)}; }

struct Animator {
    Entity entity = 0;
    std::shared_ptr<const Library> library;
    std::string motion;      // The joint whose way is the way of the character.
    bool turns = false;      // Its turns as well.
    float speed = 1;
    std::vector<Layer> layers;  // By number.
    std::vector<Masked> shapes;
    std::vector<Goal> goals;
    Feet feet;
    std::vector<Driven> driven;  // For one step as well, parents first.

    // The last pose: joints in the entity, and how much of each shape.
    std::vector<Matrix> joints;
    std::vector<float> morphs;
    bool posed = false, fresh = true;  // Has one; it is to be written even if it stays the same.
    // Where it will be after the clips of a step, without goals; asked for before the step is done.
    std::vector<Matrix> ahead;
    float aheadBy = -1;
    std::uint64_t aheadTick = ~0ull;

    const Model& model() const { return *library->model; }
    Layer& layer(int number);
    void bind();  // Finds clips and joints by their names, after the content or the component changed.
};

// Blend.cpp
struct Passed {  // A mark that playing came by, or the end of a clip.
    std::string clip, name;  // No name: the end.
    int layer = 0;
    float weight = 0;
};
using Marks = std::map<std::string, std::vector<std::pair<float, std::string>>, std::less<>>;  // By clip, or model "\n" clip.
void advance(Animator&, std::vector<Layer>& layers, float seconds, const Marks* marks, std::vector<Passed>* passed);
void blend(const Animator&, const std::vector<Layer>& layers, Pose& out);
Step motionOf(const Animator&, float seconds);

// Goals.cpp
void pursue(const Model&, const Goal&, Pose&, std::vector<Matrix>& joints);
void stand(Animator&, float seconds, Pose&, std::vector<Matrix>& joints);  // Feet on the ground.

struct Bone {  // An entity that moves with a joint.
    Entity entity = 0;
    Entity of = 0;                 // The one with the pose.
    int joint = 0;
    int above = -1;                // A joint of the closest other bone it hangs on, or -1;
    std::vector<Entity> between;   // what is between them, from below.
};

class Animation {
public:
    explicit Animation(const HaniyaHostApi* api) : host(api), table("animation.Animator", columns()), drivers("animation.Drives", {{"of", HANIYA_DTYPE_U64, 1}, haniya::ext::textColumn("joint"), {"weight", HANIYA_DTYPE_F32, 1}}) {}
    // Before the game: what came or was put back in the last step can be told what to play.
    void begin(const HaniyaSystemCtx*);
    void update(const HaniyaSystemCtx*);
    // Runs now for an entity that is known, or before its first pose.
    void later(Entity, std::function<void(Animator&)>);
    Animator& need(Entity) const;

    // State.cpp
    std::string save(std::vector<Entity>& entities);
    void restore(std::string_view bytes, std::vector<Entity> entities);

    Host host;
    Table table, drivers;
    ByEntity<Animator> all;
    Libraries libraries;
    Marks marks;
    std::uint64_t tick = 0;
    double milliseconds = 0;
    struct {
        std::vector<float> numbers;
        std::vector<double> counts;
        std::string text;
        std::vector<Entity> entities;
    } answers;

private:
    static std::initializer_list<haniya::ext::Column> columns();
    void look(const HaniyaSystemCtx*);
    void lookDrivers(const HaniyaSystemCtx*);
    void pose(const HaniyaSystemCtx*, Animator&, float seconds);
    void follow(const HaniyaSystemCtx*, Animator&, Pose&);  // The entities that drive its joints.
    void place(const HaniyaSystemCtx*, std::vector<Entity>&, std::vector<HaniyaPose>&);  // What hangs on joints.
    void findBones(const HaniyaSystemCtx*);
    void tell(const HaniyaSystemCtx*, Entity, const std::vector<Passed>&);

    struct Waiting {
        Entity entity;
        std::function<void(Animator&)> run;
        std::uint64_t since;  // The step it was said in.
    };
    std::vector<Waiting> waiting_;
    std::vector<Bone> bones_;
    std::uint64_t structure_ = ~0ull;
    struct Saved {
        std::string bytes;
        std::vector<Entity> entities;
        std::uint64_t since;  // The step that asked for it: the world is as it was saved from the next one on.
    };
    std::unique_ptr<Saved> saved_;
    void applyRestore();
};
}
