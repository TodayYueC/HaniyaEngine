// The components of src/components.ts as the library reads them, in the order of the enums in Physics.hpp.
#include "Physics.hpp"

namespace physics {
using haniya::ext::Column;
using haniya::ext::textColumn;

namespace {
constexpr auto F = HANIYA_DTYPE_F32;
constexpr Column vec3(const char* name, bool write = false) { return {name, F, 3, write}; }
constexpr Column number(const char* name, bool write = false) { return {name, F, 1, write}; }
constexpr Column flag(const char* name, bool write = false) { return {name, HANIYA_DTYPE_U8, 1, write}; }
constexpr Column entity(const char* name, bool write = false) { return {name, HANIYA_DTYPE_U64, 1, write}; }
}

Tables::Tables()
    : colliders("physics.Collider", {textColumn("shape"), textColumn("baked"), textColumn("layer"), vec3("size"), vec3("center"), {"turn", F, 4},
                                     number("friction"), number("bounce"), number("density"), flag("sensor"), vec3("surface")}),
      bodies("physics.Body", {textColumn("kind"), number("mass"), vec3("velocity", true), vec3("spin", true), number("gravity"), number("damping"),
                              number("spinDamping"), flag("bullet"), flag("sleeps"), flag("asleep", true), vec3("moves"), vec3("turns")}),
      joints("physics.Joint", {textColumn("kind"), textColumn("motor"), entity("to"), vec3("anchor"), vec3("toAnchor"), vec3("axis"), vec3("toAxis"), vec3("side"),
                               vec3("over"), vec3("toOver"), number("min"), number("max"), {"swing", F, 2}, vec3("moveMin"), vec3("moveMax"), vec3("turnMin"),
                               vec3("turnMax"), number("spring"), number("springDamping"), number("target"), {"targetTurn", F, 4}, number("strength"),
                               number("motorHz"), number("motorDamping"), number("friction"), number("ratio"), flag("collide"), number("breaks"),
                               flag("broken", true), number("force", true), number("at", true)}),
      characters("physics.Character", {textColumn("layer"), number("height"), number("radius"), vec3("velocity", true), vec3("up"), number("gravity"),
                                       number("slope"), number("step"), number("stick"), number("mass"), number("push"), flag("grounded", true),
                                       flag("steep", true), vec3("normal", true), entity("ground", true), vec3("groundVelocity", true), number("tall", true)}),
      vehicles("physics.Vehicle", {textColumn("kind"), vec3("forward"), number("throttle"), number("steer"), number("brake"), number("handBrake"),
                                   number("torque"), number("minRpm"), number("maxRpm"), textColumn("gears"), number("reverse"), number("shiftUp"),
                                   number("shiftDown"), number("antiRoll"), number("rpm", true), number("gear", true), number("speed", true)}),
      wheels("physics.Wheel", {number("radius"), number("width"), number("up"), number("down"), number("spring"), number("damping"), number("steers"),
                               number("drive"), number("brake"), number("handBrake"), number("grip"), number("sideGrip"), flag("grounded", true),
                               number("slip", true), number("turning", true)}),
      softs("physics.Soft", {textColumn("layer"), number("pressure"), number("stretch"), number("bend"), number("iterations"), number("damping"),
                             number("friction"), number("bounce"), number("mass"), number("gravity"), number("thickness"), vec3("pinMin"), vec3("pinMax")}) {}

Quat quat(const float* v, const char* what) {
    const Quat q(v[0], v[1], v[2], v[3]);
    const float n = q.Length();
    if (!(n > 1e-6f)) wrong(std::string(what) + " is no rotation: all four numbers are 0; [0, 0, 0, 1] turns nothing");
    return q / n;
}
}
