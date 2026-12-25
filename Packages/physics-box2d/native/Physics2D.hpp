#pragma once
// The physics world of one game: what its entities ask for in components, as bodies of Box2D.
#include <box2d/box2d.h>
#include <haniya/ext_table.hpp>
#include <algorithm>
#include <array>
#include <map>
#include <tuple>
#include <memory>
#include <unordered_map>

namespace physics2d {
using haniya::ext::ByEntity;
using haniya::ext::Host;
using haniya::ext::Row;
using haniya::ext::Table;
using haniya::ext::wrong;
using Entity = std::uint64_t;
using Points = std::vector<b2Vec2>;

// The columns of the components in src/components.ts.
namespace collider { enum { Shape, Baked, Layer, Size, Center, Turn, Friction, Bounce, Density, Sensor, Surface, Rolling, OneWay }; }
namespace body { enum { Kind, Mass, Velocity, Spin, Gravity, Damping, SpinDamping, Bullet, Sleeps, Asleep, Turns }; }
namespace joint {
enum { Kind, Motor, To, Anchor, ToAnchor, Axis, Min, Max, Spring, SpringDamping, Target, Strength, Collide, Breaks, Broken, Force, At };
}
struct Tables {
    Tables();
    Table colliders, bodies, joints;
    template<class Fn> void each(Fn&& fn) { for (auto* t : {&colliders, &bodies, &joints}) fn(*t); }
};

// In metres, on the plane of x and y.
struct Pose {
    b2Vec2 p{0, 0};
    b2Rot q{1, 0};
    b2Vec2 scale{1, 1};
    float z = 0;                       // In units; this and
    std::array<float, 4> tilt{0, 0, 0, 1};  // how it leans out of the plane stay as they are.
    b2Vec2 to(b2Vec2 local) const { return b2Add(p, b2RotateVector(q, local)); }
    b2Vec2 from(b2Vec2 world) const { return b2InvRotateVector(q, b2Sub(world, p)); }
    b2WorldTransform transform() const { return {p, q}; }
};
bool near(const Pose& a, const Pose& b);  // The same to a hair.

// Shapes.cpp. Convex pieces that a polygon of Box2D can hold.
std::vector<Points> piecesOf(const Points& corners, std::vector<std::uint32_t> triangles);
std::vector<Points> piecesOfOutline(Points outline);
Points hullOf(Points cloud);

struct Outline {  // One that a script put: pieces, or a line that is solid on one side.
    std::vector<Points> pieces;
    Points line;
    bool loop = false;
    std::uint64_t version = 0;
};

enum class Role : std::uint8_t { Fixed, Body };
enum : std::uint8_t { kNew = 1, kShape = 2, kSettings = 4, kPose = 8, kVelocity = 16, kSleep = 32, kBuilt = 64 };
struct Thing {
    Entity entity = 0;
    b2BodyId id = b2_nullBodyId;
    Role role = Role::Fixed;
    Pose pose;
    std::vector<Entity> colliders, held;  // held: joints.
    bool moved = false;    // The game moves it: a kinematic body whose Transform is set.
    bool carried = false;  // It was, and stands still again.
    bool below = false;    // Another body above it carries it along in the scene.
    std::uint8_t todo = 0;
};
struct Placed {
    Entity entity = 0, owner = 0;
    Pose pose;  // In the space of the owner, with the scale in the world.
    std::vector<b2ShapeId> shapes;
    b2ChainId chain = b2_nullChainId;
    std::vector<Entity> shows;
    std::vector<std::uint64_t> meshes, versions;
    std::uint64_t version = 0;
};
struct Hinged {
    Entity entity = 0, a = 0, b = 0;  // a holds the joint, b is 0 for the world.
    b2Transform own{}, other{};       // Where, in the spaces of both.
    float length = 0;
    bool framed = false;
    b2JointId id = b2_nullJointId;
};
struct ShapeInfo {
    std::uint16_t generation = 0;
    Entity owner = 0, part = 0;
    bool sensor = false, oneWay = false;
};
struct Found {  // By a question about the world.
    float question, distance;
    b2Vec2 point, normal;
    Entity owner, part;
};
// What was handed to the script last; it reads it before it asks again. Not thread_local: such lists keep a library loaded on Linux.
struct Answers {
    std::vector<Found> found;
    std::vector<float> rows;
    std::vector<double> numbers;
    std::vector<Entity> entities, asked, saved;
    std::string text;
};

struct Push {
    enum Kind : std::uint32_t { Impulse, Force, Twist, Torque } kind;
    Entity entity;
    b2Vec2 value, at;
    bool hasPoint;
};
struct Settings {
    float unitsPerMetre = 1;
    std::uint32_t steps = 4, threads = 1;
    float sleepSpeed = 0.05f;
};
struct Touch {
    std::uint64_t a, b;  // Shapes.
    Entity entityA, entityB, partA, partB;
    bool sensor;
};

struct Physics2D {
    explicit Physics2D(const HaniyaHostApi*);
    ~Physics2D();

    // System.cpp
    void start();
    void clear();
    void sync(const HaniyaSystemCtx*);
    void step(const HaniyaSystemCtx*);
    void push(const HaniyaSystemCtx*);
    void writeBodies(const HaniyaSystemCtx*);
    void emitContacts(const HaniyaSystemCtx*);
    std::vector<Pose> poses(const HaniyaSystemCtx*, std::span<const Entity>) const;

    // Bodies.cpp
    void syncBodies(const HaniyaSystemCtx*);
    void destroy(Entity);
    void build(const HaniyaSystemCtx*, Thing&);
    void shape(const HaniyaSystemCtx*, Thing&, Entity collider);
    void unshape(Placed&);
    void apply(Thing&, std::size_t row, std::uint8_t what);
    Entity ownerOf(const HaniyaSystemCtx*, Entity collider) const;
    Thing* holderOf(const HaniyaSystemCtx*, Entity) const;
    const ShapeInfo* infoOf(b2ShapeId) const;
    std::uint32_t layerOf(std::string_view name) const;

    // Joints.cpp
    void syncJoints(const HaniyaSystemCtx*);
    void readJoints(const HaniyaSystemCtx*);
    void dropJoint(Hinged&);

    // State.cpp
    std::string save(std::vector<Entity>&);
    void restore(std::string_view, std::vector<Entity>);
    void applyRestore();

    Host host;
    Settings settings;
    b2Vec2 gravity{0, -9.81f};  // In metres.
    std::vector<std::string> layers{"default"};
    std::vector<std::uint64_t> meets{~0ull};  // For every layer, the bits of those that it meets.
    std::map<std::string, Outline, std::less<>> outlines;
    std::uint64_t outlineCount = 0;

    b2WorldId world = b2_nullWorldId;
    b2BodyId ground = b2_nullBodyId;  // Holds what is held to the world.
    Tables tables;
    ByEntity<Thing> things;
    ByEntity<Placed> placed;
    ByEntity<Hinged> joints;
    std::vector<ShapeInfo> infos;  // By index of the shape.
    std::map<std::pair<std::uint64_t, std::uint64_t>, Touch> touching;
    using Pair = std::tuple<Entity, Entity, bool>;  // Two parts, and whether one is a sensor.
    static Pair pairOf(const Touch& t) { return {std::min(t.partA, t.partB), std::max(t.partA, t.partB), t.sensor}; }
    std::map<Pair, int> pairs;  // How many of their shapes touch.
    std::vector<Push> pushes;
    std::uint64_t seen = 0, structure = ~0ull, tick = 0;
    float seconds = 0;  // Of a step.
    bool remake = false, resumed = false;
    double milliseconds = 0;
    Answers answers;

    struct Saved {
        std::uint64_t tick;
        std::string bytes;
        std::vector<Entity> entities;
    };
    std::unique_ptr<Saved> saved;

    float in() const { return 1 / settings.unitsPerMetre; }  // From units to metres.
    b2Vec2 in(const float* v) const { return {v[0] * in(), v[1] * in()}; }
};
inline std::uint64_t packed(b2ShapeId id) { return std::uint64_t(std::uint32_t(id.index1)) << 32 | id.generation; }

int32_t registerFunctions(const Host&, Physics2D*, HaniyaExtError*);
int32_t registerQueries(const Host&, Physics2D*, HaniyaExtError*);
}
