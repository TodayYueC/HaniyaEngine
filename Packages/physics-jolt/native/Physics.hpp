#pragma once
// The physics world of one game: what its entities ask for in components, as bodies of Jolt.
#include <Jolt/Jolt.h>
#include <Jolt/Core/JobSystemThreadPool.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Character/CharacterVirtual.h>
#include <Jolt/Physics/Collision/ContactListener.h>
#include <Jolt/Physics/Collision/GroupFilter.h>
#include <Jolt/Physics/Constraints/TwoBodyConstraint.h>
#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/Physics/SoftBody/SoftBodyContactListener.h>
#include <Jolt/Physics/StateRecorderImpl.h>
#include <Jolt/Physics/Vehicle/VehicleConstraint.h>
#include <haniya/ext_table.hpp>
#include <array>
#include <map>
#include <mutex>
#include <set>
#include <unordered_map>

namespace physics {
using haniya::ext::ByEntity;
using haniya::ext::Row;
using haniya::ext::Table;
using haniya::ext::wrong;
using JPH::Quat;
using JPH::Ref;
using JPH::RefConst;
using JPH::Vec3;
using Entity = std::uint64_t;

// The columns of the components in src/components.ts.
namespace collider { enum { Shape, Baked, Layer, Size, Center, Turn, Friction, Bounce, Density, Sensor, Surface }; }
namespace body { enum { Kind, Mass, Velocity, Spin, Gravity, Damping, SpinDamping, Bullet, Sleeps, Asleep, Moves, Turns }; }
namespace joint {
enum { Kind, Motor, To, Anchor, ToAnchor, Axis, ToAxis, Side, Over, ToOver, Min, Max, Swing, MoveMin, MoveMax, TurnMin, TurnMax, Spring, SpringDamping,
       Target, TargetTurn, Strength, MotorHz, MotorDamping, Friction, Ratio, Collide, Breaks, Broken, Force, At };
}
namespace character { enum { Layer, Height, Radius, Velocity, Up, Gravity, Slope, Step, Stick, Mass, Push, Grounded, Steep, Normal, Ground, GroundVelocity, Tall }; }
namespace vehicle { enum { Kind, Forward, Throttle, Steer, Brake, HandBrake, Torque, MinRpm, MaxRpm, Gears, Reverse, ShiftUp, ShiftDown, AntiRoll, Rpm, Gear, Speed }; }
namespace wheel { enum { Radius, Width, Up, Down, Spring, Damping, Steers, Drive, Brake, HandBrake, Grip, SideGrip, Grounded, Slip, Turning }; }
namespace soft { enum { Layer, Pressure, Stretch, Bend, Iterations, Damping, Friction, Bounce, Mass, Gravity, Thickness, PinMin, PinMax }; }

struct Tables {
    Tables();
    Table colliders, bodies, joints, characters, vehicles, wheels, softs;
    template<class Fn> void each(Fn&& fn) { for (auto* t : {&colliders, &bodies, &joints, &characters, &vehicles, &wheels, &softs}) fn(*t); }
};

struct Pose {
    Vec3 position = Vec3::sZero();
    Quat rotation = Quat::sIdentity();
    Vec3 scale = Vec3::sReplicate(1);
    Vec3 to(Vec3 local) const { return position + rotation * local; }
    Vec3 from(Vec3 world) const { return rotation.Conjugated() * (world - position); }
};
// The same direction to a hair; the opposite sign of all four numbers is the same as well.
inline bool sameTurn(Quat a, Quat b) { return a.IsClose(b, 1e-10f) || a.IsClose(-b, 1e-10f); }
inline Vec3 vec(const float* v) { return {v[0], v[1], v[2]}; }
Quat quat(const float* v, const char* what);  // Throws Failure for something that is no rotation.

// One collider of a body: a sub shape when there are several.
struct Part {
    Entity entity;
    float friction, bounce;
    Vec3 surface;
    std::uint32_t layer;
    bool sensor;
    bool operator==(const Part& o) const { return entity == o.entity && friction == o.friction && bounce == o.bounce && surface == o.surface && layer == o.layer && sensor == o.sensor; }
};

enum class Role : std::uint8_t { Fixed, Body, Soft, Character };

// What an entity is to Jolt.
struct Thing {
    Entity entity = 0;
    Role role = Role::Fixed;
    JPH::BodyID id;
    std::vector<Entity> colliders;  // In the order of the parts.
    std::vector<Part> parts;
    bool mixed = false;             // The parts differ, so contacts look at the one that they touch.
    bool below = false;             // Hangs on another body, which moves it too.
    std::vector<Entity> held;       // The joints at it.
    std::uint8_t todo = 0;          // Shape and so on, during sync.
    Pose pose;                      // As last seen or written.
    bool moved = false, carried = false;  // A kinematic body that the game moved before this step, and before the last one.
};

// A collider and what it became.
struct Placed {
    Entity entity = 0, owner = 0;
    bool hangs = false;             // On another entity.
    Pose pose;                      // In the space of the owner, with the scale in the world.
    std::vector<Entity> shows;      // Whose meshes its shape is made of,
    std::vector<std::uint64_t> meshes, versions;
    std::vector<JPH::Mat44> matrices;  // and where they were then,
    std::uint64_t version = 0;      // or that of its baked data.
};

// Layers.cpp: which things meet. A group is a layer, or several for a body with parts in different ones.
class Layers final : public JPH::BroadPhaseLayerInterface, public JPH::ObjectVsBroadPhaseLayerFilter, public JPH::ObjectLayerPairFilter {
public:
    Layers() { set({"default"}, {}); }
    void set(std::vector<std::string> names, std::span<const std::uint32_t> ignored);  // Pairs of indices.
    std::uint32_t index(std::string_view name) const;  // Throws Failure for one that is not configured.
    const std::vector<std::string>& names() const { return names_; }
    bool meet(std::uint32_t a, std::uint32_t b) const { return matrix_[a * names_.size() + b] != 0; }
    JPH::ObjectLayer of(std::vector<std::uint32_t> layers, bool moving, bool sensor);
    bool among(JPH::ObjectLayer layer, const std::vector<std::uint8_t>& wanted) const;
    std::vector<std::vector<std::uint32_t>> groups;
    void regroup();

    JPH::uint GetNumBroadPhaseLayers() const override { return 2; }
    JPH::BroadPhaseLayer GetBroadPhaseLayer(JPH::ObjectLayer layer) const override { return JPH::BroadPhaseLayer(layer & 1); }
    bool ShouldCollide(JPH::ObjectLayer layer, JPH::BroadPhaseLayer other) const override { return (layer & 1) != 0 && ((layer & 2) == 0 || other.GetValue() == 1); }
    bool ShouldCollide(JPH::ObjectLayer a, JPH::ObjectLayer b) const override {
        if (((a | b) & 1) == 0 || ((a & 2) && !(b & 1)) || ((b & 2) && !(a & 1))) return false;
        return pairs_[(a >> 2) * groups.size() + (b >> 2)] != 0;
    }

private:
    std::vector<std::string> names_;
    std::vector<std::uint8_t> matrix_, pairs_;
};

// Pairs of bodies that joints keep from meeting.
class Apart final : public JPH::GroupFilter {
public:
    bool CanCollide(const JPH::CollisionGroup& a, const JPH::CollisionGroup& b) const override {
        return pairs.empty() || !pairs.contains(key(a.GetGroupID(), b.GetGroupID()));
    }
    static std::uint64_t key(std::uint32_t a, std::uint32_t b) { return a < b ? std::uint64_t(a) << 32 | b : std::uint64_t(b) << 32 | a; }
    std::map<std::uint64_t, int> pairs;
};

// Shapes.cpp
struct Made {
    RefConst<JPH::Shape> shape;
    Vec3 center = Vec3::sZero();  // Where it is, in the space of its entity without scale.
};
class Shapes {
public:
    // The shape of the collider in this row; fills in what `placed` was made of.
    Made of(struct Physics&, const HaniyaSystemCtx*, std::size_t row, const Pose& world, Placed& placed);
    std::uint64_t versionOf(const HaniyaSystemCtx*, const std::string& name) const;  // Of baked data or a shape that was put.
    bool dropped(const std::string& name, std::uint64_t version) const { return version >> 63 && !named_.contains(name); }
    void put(const std::string& name, RefConst<JPH::Shape> shape);
    bool drop(const std::string& name);
    void tidy();  // Forgets those that nothing uses any more.
    std::size_t count() const { return cache_.size(); }

private:
    struct Named {
        RefConst<JPH::Shape> shape;
        std::uint64_t version;
    };
    RefConst<JPH::Shape> baked(const HaniyaSystemCtx*, const std::string& key, float density, Vec3 scale, Placed& placed);
    template<class Make> RefConst<JPH::Shape> cached(std::string key, Make&& make);
    std::unordered_map<std::string, RefConst<JPH::Shape>> cache_;
    std::map<std::string, Named, std::less<>> named_;
    std::uint64_t versions_ = 1;
};
RefConst<JPH::Shape> made(const JPH::ShapeSettings&);  // Throws Failure.
RefConst<JPH::Shape> meshShape(std::span<const JPH::Float3> points, std::span<const std::uint32_t> indices, bool mirrored);
RefConst<JPH::Shape> hullShape(std::span<const Vec3> points, float density);
std::string packShape(const JPH::Shape&);
Ref<JPH::Shape> unpackShape(const void* bytes, std::size_t size, const std::string& what, float density);

// Contacts.cpp
struct Note {
    JPH::SubShapeIDPair pair;
    Entity a, b, aPart, bPart;
    bool added, sensor;
    Vec3 point, normal;
    float speed;
};
class Contacts final : public JPH::ContactListener, public JPH::CharacterContactListener {
public:
    explicit Contacts(struct Physics& p) : p_(p) {}
    JPH::ValidateResult OnContactValidate(const JPH::Body&, const JPH::Body&, JPH::RVec3Arg, const JPH::CollideShapeResult&) override;
    void OnContactAdded(const JPH::Body&, const JPH::Body&, const JPH::ContactManifold&, JPH::ContactSettings&) override;
    void OnContactPersisted(const JPH::Body&, const JPH::Body&, const JPH::ContactManifold&, JPH::ContactSettings&) override;
    void OnContactRemoved(const JPH::SubShapeIDPair&) override;
    // Of characters, whose bodies the calls above leave out.
    bool OnContactValidate(const JPH::CharacterVirtual*, const JPH::CharacterContact&) override;
    void OnContactAdded(const JPH::CharacterVirtual*, const JPH::CharacterContact&, JPH::CharacterContactSettings&) override;
    void OnContactPersisted(const JPH::CharacterVirtual*, const JPH::CharacterContact&, JPH::CharacterContactSettings&) override;
    void OnContactRemoved(const JPH::CharacterVirtual*, const JPH::BodyID&, const JPH::SubShapeID&) override;
    bool OnCharacterContactValidate(const JPH::CharacterVirtual*, const JPH::CharacterContact&) override;
    void OnCharacterContactAdded(const JPH::CharacterVirtual*, const JPH::CharacterContact&, JPH::CharacterContactSettings&) override;
    void OnCharacterContactRemoved(const JPH::CharacterVirtual*, const JPH::CharacterID&, const JPH::SubShapeID&) override;
    void OnAdjustBodyVelocity(const JPH::CharacterVirtual*, const JPH::Body&, Vec3& linear, Vec3& angular) override;

    void emit(const HaniyaSystemCtx*);  // What began and ended since the last time.
    void clear() { notes_.clear(), touching_.clear(), pairs_.clear(); }
    struct Touch {
        JPH::SubShapeIDPair pair;
        Entity a, b, aPart, bPart;
        bool sensor;
    };
    std::vector<Touch> touching() const;  // Sorted.
    void restore(const Touch&);

private:
    using Pair = std::tuple<Entity, Entity, bool>;
    void note(Note);
    void settle(const JPH::Body&, const JPH::Body&, const JPH::ContactManifold&, JPH::ContactSettings&) const;
    struct Physics& p_;
    std::mutex lock_;
    std::vector<Note> notes_;
    struct Hash { std::size_t operator()(const JPH::SubShapeIDPair& pair) const { return std::size_t(pair.GetHash()); } };
    std::unordered_map<JPH::SubShapeIDPair, Touch, Hash> touching_;
    std::map<Pair, int> pairs_;  // Of parts -> how many points of their shapes touch.
};

// Joints.cpp
struct Frame {  // Where a joint holds both bodies, in their own spaces without scale, since it was made.
    Vec3 a, xa, ya, b, xb, yb;
    float length;
};
struct Hinged {
    Entity entity = 0, a = 0, b = 0;  // b is 0 for the world.
    Frame frame{};
    Ref<JPH::Constraint> joint;
    JPH::BodyID idA, idB;
    std::uint64_t apart = 0;
    bool framed = false, broken = false;
};

struct Walker {  // Characters.cpp
    Entity entity = 0;
    Ref<JPH::CharacterVirtual> character;
    float height = 0, radius = 0;    // Of its shape now,
    float wantedHeight = 0, wantedRadius = 0;
    std::uint32_t layer = 0;
    bool plain = true;               // or that of its collider.
    Pose pose;
};

struct Driven {  // Vehicles.cpp
    Entity entity = 0;
    JPH::BodyID body;
    struct Rest {                    // Where a wheel is before anything moves it, in the space of the vehicle.
        Entity entity;
        Vec3 position;
        Quat rotation;
    };
    std::vector<Rest> wheels;
    Ref<JPH::VehicleConstraint> constraint;
};

struct Sheet {  // Softs.cpp
    Entity entity = 0;
    std::uint64_t mesh = 0;             // What it was made of.
    std::vector<std::uint32_t> points;  // Vertex of the mesh -> of the body.
    std::vector<std::uint32_t> pinned;
    std::vector<Vec3> rest;             // Of the body, in the space of the entity with its scale.
    std::vector<std::uint32_t> triangles;
    Vec3 scale = Vec3::sReplicate(1);
};

// What was handed to the script last; it reads it before it asks again. Not thread_local: such lists keep a library loaded on Linux.
struct Answers {
    std::vector<float> rows, normals;
    std::vector<double> numbers;
    std::vector<Entity> entities, asked, saved;
    std::string text;
    void clear() { rows.clear(), entities.clear(); }
};

struct Push {
    enum Kind : std::uint32_t { Impulse, Force, Twist, Torque } kind;
    Entity entity;
    Vec3 value, at;
    bool hasPoint;
};

struct Settings {
    std::uint32_t steps = 1, threads = 0, bodies = 65536, pairs = 131072, contacts = 65536;
    float sleepSpeed = 0.03f, sleepSeconds = 0.5f;
};

// What a restored world makes its things with, so that they get the numbers they had.
struct Plan;

struct Physics {
    explicit Physics(const HaniyaHostApi*);
    ~Physics();

    // System.cpp
    void start();
    void sync(const HaniyaSystemCtx*);
    void step(const HaniyaSystemCtx*);
    void clear();
    void setLayers(std::vector<std::string> names, std::span<const std::uint32_t> ignored);
    // Bodies.cpp
    void syncBodies(const HaniyaSystemCtx*);
    void build(const HaniyaSystemCtx*, Thing&, std::vector<JPH::BodyID>& still, std::vector<JPH::BodyID>& moving);
    RefConst<JPH::Shape> assemble(const HaniyaSystemCtx*, Thing&);
    // Motion.cpp
    void moveKinematic(float dt);
    void writeBodies(const HaniyaSystemCtx*);
    void push(const HaniyaSystemCtx*);
    // Bodies.cpp
    void destroy(Entity);
    Thing* thingOf(JPH::BodyID) const;
    Thing* holderOf(const HaniyaSystemCtx*, Entity) const;  // The body that an entity belongs to.
    Entity ownerOf(const HaniyaSystemCtx*, Entity collider, bool& hangs) const;
    JPH::BodyID newId();
    void freeId(JPH::BodyID);
    // Joints.cpp
    void syncJoints(const HaniyaSystemCtx*);
    void readJoints(const HaniyaSystemCtx*);
    void dropJoint(Hinged&);
    // Characters.cpp
    void syncCharacters(const HaniyaSystemCtx*);
    void walk(const HaniyaSystemCtx*);
    // Vehicles.cpp
    void syncVehicles(const HaniyaSystemCtx*);
    void readVehicles(const HaniyaSystemCtx*);
    void makeVehicle(Driven&, std::size_t row, const Thing&);
    void dropVehicle(Driven&);
    // Softs.cpp
    void syncSofts(const HaniyaSystemCtx*);
    void movePins(float dt);
    bool readSoft(Entity, std::vector<float>& positions, std::vector<float>& normals);
    // State.cpp
    std::string save(std::vector<Entity>& entities);
    void restore(std::string_view blob, std::vector<Entity> entities);
    void beginRestore();
    void finishRestore();

    std::vector<Pose> poses(const HaniyaSystemCtx*, std::span<const Entity>) const;

    struct Jolt { Jolt(); } jolt;    // Before everything else, as the rest is made of it.
    haniya::ext::Host host;
    Settings settings;
    Vec3 gravity{0, -9.81f, 0};
    Layers layers;
    Shapes shapes;
    Contacts contacts{*this};
    Ref<Apart> apart = new Apart;
    std::unique_ptr<JPH::TempAllocator> scratch;
    std::unique_ptr<JPH::JobSystem> jobs;
    std::unique_ptr<JPH::PhysicsSystem> system;
    JPH::CharacterVsCharacterCollisionSimple crowd;

    Tables tables;
    ByEntity<Thing> things;
    ByEntity<Placed> placed;
    ByEntity<Hinged> joints;
    ByEntity<Walker> walkers;
    ByEntity<Driven> cars;
    ByEntity<Sheet> sheets;
    std::unordered_map<Entity, std::uint64_t> softMeshes;  // What shows them since: made by src/index.ts, which also releases them.
    std::vector<Entity> awake;       // Before the last step.
    std::vector<Push> pushes;
    std::vector<std::uint8_t> sequences;
    std::vector<std::uint32_t> freeIds;
    std::uint64_t seen = 0;          // ctx->moves when the game last ran,
    std::uint64_t structure = ~0ull; // and its ctx->structure.
    std::uint32_t nextCharacter = 1;
    std::uint64_t tick = 0;
    bool resumed = false;  // The next look at the world compares it with what was saved.
    std::unique_ptr<Plan> plan;
    double milliseconds = 0;
    Answers answers;
    bool relayer = false;
};

// Whether the part that a contact touches is a sensor, and so on.
const Part& partOf(const Thing&, const JPH::Shape*, JPH::SubShapeID);

// Queries.cpp and Draw.cpp: functions for scripts.
int32_t registerQueries(const haniya::ext::Host&, Physics*, HaniyaExtError*);
int32_t registerFunctions(const haniya::ext::Host&, Physics*, HaniyaExtError*);
// Bake.cpp
int32_t registerBaking(const haniya::ext::Host&, HaniyaExtError*);
}  // namespace physics
