#include "Engine/Simulation.hpp"
#include <cmath>
#include <iostream>

using namespace haniya;
#define CHECK(expr) do { if (!(expr)) throw std::runtime_error(#expr); } while (false)
bool close(Vec3 a, Vec3 b) {
    for (int i=0; i<3; ++i) if (std::abs(a[i]-b[i]) > 1e-4) return false;
    return true;
}

int main() try {
    for (int x : {-130,0,83}) for (int y : {-90,-45,0,30,90,125}) for (int z : {-20,0,180}) {
        auto r = rotation({float(x),float(y),float(z)});
        const Vec3 v{4,-1,2};
        CHECK(close(r.inverse(r.apply(v)),v));
        CHECK(close(rotation(r.degrees()).apply(v),r.apply(v)));
    }
    Scene scene{0,{
        {"arm","box",{1,0,0},{1,1,1},{1,0,0},"#888888",Body::None,"parent"},
        {"parent","box",{3,1,2},{1,1,1},{60,0,0},"#FFFFFF"},
        {"end","box",{0,1,0},{1,1,1},{},"#FFFFFF",Body::None,"arm"}
    }};
    scene.entities[1].rotation = {0,0,90};
    scene.entities[0].rotation = {90,0,0};
    Simulation sim(parseScene(serialize(scene)));
    CHECK(close(sim.world().entities[2].position,{3,2,3}));
    CHECK(close(sim.world().entities[0].velocity,{0,1,0}));
    sim.step();
    CHECK(close(sim.world().entities[2].position,{4,2+1.f/60,3}));

    for (bool flat : {true,false}) {
        const char* kind = flat ? "rect" : "box";
        Entity player{"player",kind,{0,0,0},{1,1,1},{600,0,0},"#FFFFFF",Body::Kinematic};
        Entity wall{"wall",kind,{4,0,0},{.2f,20,20},{},"#EEEEEE",Body::Static};
        wall.rotation = flat ? Vec3{0,0,45} : Vec3{0,45,0};
        Scene level{0,{player,wall}};
        // Inside the broad-phase AABB but outside the actual tilted slab.
        CHECK(CollisionWorld(level).overlaps(player).empty());
        Simulation slide(level);
        slide.step();
        CHECK(!slide.contacts().empty());
        const auto normal = slide.contacts().front().normal;
        CHECK(std::abs(normal[0]+.70710678f) < .0001f);
        const auto& result = slide.world().entities.front();
        CHECK(result.position[0] > 5 && result.position[0] < 7);
        CHECK(flat ? result.position[1] < -3 : result.position[2] > 3);
        CHECK(CollisionWorld(level).overlaps(result).empty());
        level.entities[0].position = wall.position;
        CHECK(CollisionWorld(level).overlaps(level.entities[0]).size() == 1);
        level.entities[0].position = {};
        level.entities[1].body = Body::None;
        level.entities[1].trigger = Trigger::Finish;
        Simulation trigger(level);
        trigger.step();
        CHECK(trigger.objectives().outcome() == Outcome::Won);
    }
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
