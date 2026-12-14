#include <haniya/schema/Registry.hpp>
#include <limits>
#include <stdexcept>
using namespace haniya::schema;
#define CHECK(expr) do { if (!(expr)) throw std::runtime_error(#expr); } while(false)
template<class F> void rejects(F f,std::string_view key) {
    try { f(); } catch (const std::invalid_argument& e) {
        if (std::string_view(e.what()).find(key)!=std::string_view::npos) return;
        throw;
    }
    throw std::runtime_error("invalid schema accepted");
}

int main() {
    auto registry=builtins();
    Component signal{"game.Signal",1,{{"period",12.0,"s",1.0,60.0},{"phase",0.0,"",{}, {},false}}};
    registry.add(signal);
    signal.fields[0].initial=15.0;
    CHECK(registry.find("game.Signal")->fields.front().unit=="s");
    CHECK(std::get<double>(registry.resolve("game.Signal",1,{}).at("period"))==12.0);
    auto next=builtins();
    next.add(signal);
    CHECK(std::get<double>(next.resolve("game.Signal",1,{}).at("period"))==15.0);
    CHECK(next.resolve("game.Signal",1,{{"period",60.0}},true).size()==1);
    rejects([&]{registry.add(signal);},"game.Signal");
    rejects([&]{registry.resolve("game.Signal",1,{{"period",0.0}});},"period");
    rejects([&]{registry.resolve("game.Signal",1,{{"period",true}});},"period");
    rejects([&]{registry.resolve("game.Signal",1,{{"phase",1.0}},true);},"phase");
    rejects([&]{registry.resolve("game.Signal",1,{{"unknown",1.0}});},"unknown");
    rejects([&]{registry.resolve("engine.Transform3D",1,{{"rotation",Vec4{}}});},"rotation");
    rejects([&]{registry.resolve("engine.Transform2D",1,{{"rotation",std::numeric_limits<double>::infinity()}});},"rotation");
    CHECK(registry.resolve("engine.Visual",1,{}).size()==2);
    CHECK(registry.resolve("engine.Transform3D",1,{}).size()==3);
    const std::string raw=R"({ "foreign": 17 })";
    CHECK(registry.preserve("other.Custom",2,raw).original==raw);
    CHECK(registry.preserve("game.Signal",2,raw).original==raw);
    rejects([&]{registry.resolve("other.Custom",2,{});},"other.Custom");
    rejects([&]{registry.preserve("game.Signal",1,raw);},"game.Signal");
}
