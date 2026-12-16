#include "Checks.hpp"
#include "AssetPath.hpp"
#include "Document.hpp"
#include <algorithm>
#include <cmath>
#include <map>
#include <set>

namespace haniya {
namespace {
using Json = nlohmann::json;
namespace fs = std::filesystem;
constexpr std::size_t missing = SIZE_MAX;

void require(bool valid, const std::string& reason) {
    if (!valid) throw std::invalid_argument(reason);
}

void fields(const Json& data, std::initializer_list<std::string_view> allowed) {
    require(data.is_object(),"expected object");
    for (const auto& entry : data.items())
        require(std::find(allowed.begin(),allowed.end(),entry.key()) != allowed.end(),
                "unknown field: "+entry.key());
}

std::string name(const Json& data, const char* key) {
    const auto& v = data.at(key);
    require(v.is_string() && !v.get_ref<const std::string&>().empty(),std::string("expected nonempty ")+key);
    return v.get<std::string>();
}

bool number(const Json& value) {
    return value.is_number() && std::isfinite(value.get<double>());
}

struct Check {
    std::size_t index, tick;
    std::string property;
    std::size_t id = missing, other = missing;
    Json spec;
};
struct Case {
    std::string title;
    InputTape tape;
    std::vector<Check> checks;
};
using Index = std::map<std::string,std::size_t>;

Check parseCheck(const Json& item, const Index& entities, std::size_t index, std::size_t ticks) {
    fields(item,{"tick","property","id","other","key","equals","min","max","tolerance"});
    const auto& tick = item.at("tick");
    require(tick.is_number_integer() && tick >= 0 && tick <= ticks,"tick outside replay");
    Check check{index,tick.get<std::size_t>(),name(item,"property"),missing,missing,item};
    const auto& prop = check.property;
    const bool vector = prop=="position" || prop=="velocity" || prop=="rotation";
    const bool pair = prop=="distance" || prop=="contact";
    const bool boolean = prop=="exists" || prop=="contact" || prop=="flipped";
    const bool text = prop=="state" || prop=="clip" || prop=="color";
    const bool scalar = prop=="collected" || prop=="metric" || prop=="distance" ||
                        prop=="pixels" || prop=="eventTick" || prop=="frame";
    require(vector || boolean || text || scalar,"unknown property: "+prop);
    const bool needsId = prop!="state" && prop!="collected" && prop!="metric";
    require(needsId==item.contains("id"),prop+": invalid or missing id");
    require(pair==item.contains("other"),prop+": invalid or missing other");
    require((prop=="metric")==item.contains("key"),prop+": invalid or missing key");
    if (prop=="metric") name(item,"key");
    auto lookup = [&](const char* key) {
        const auto it = entities.find(name(item,key));
        return it==entities.end() ? missing : it->second;
    };
    if (needsId) check.id = lookup("id");
    if (pair) check.other = lookup("other");
    const bool equals = item.contains("equals");
    const bool interval = item.contains("min") || item.contains("max");
    require(equals != interval,"provide equals or min/max");
    if (item.contains("tolerance"))
        require(equals && (scalar || vector) && !item.at("equals").is_null() &&
                number(item["tolerance"]) && item["tolerance"]>=0,
                "tolerance requires a numeric equality and a nonnegative number");
    if (interval) {
        require(scalar,"ranges require a scalar property");
        for (auto key : {"min","max"}) if (item.contains(key)) require(number(item[key]),"expected numeric limit");
        require(!item.contains("min") || !item.contains("max") || item["min"]<=item["max"],"min exceeds max");
    } else {
        const auto& expected = item.at("equals");
        if (boolean) require(expected.is_boolean(),prop+" expects boolean");
        if (text) require(expected.is_string(),prop+" expects string");
        if (vector) require(expected.is_array() && expected.size()==3 &&
            std::all_of(expected.begin(),expected.end(),number),prop+" expects three numbers");
        if (scalar) require(number(expected) || (prop=="eventTick" && expected.is_null()),prop+" expects number");
    }
    return check;
}

std::vector<Case> parseCases(const Scene& scene, const fs::path& file, bool& graphics) {
    const auto doc = readDocument(file);
    fields(doc,{"version","cases"});
    require(doc.at("version").is_number_integer() && doc["version"]==1,"expected suite version 1");
    const auto& cases = doc.at("cases");
    require(cases.is_array() && !cases.empty() && cases.size()<=64,"expected 1..64 cases");
    Index entities;
    for (std::size_t i=0; i<scene.entities.size(); ++i) entities.emplace(scene.entities[i].id,i);
    std::set<std::string> titles;
    std::vector<Case> result;
    std::size_t count=0;
    for (const auto& data : cases) {
        fields(data,{"name","replay","checks"});
        auto& test = result.emplace_back();
        test.title = name(data,"name");
        require(titles.insert(test.title).second,"duplicate case name: "+test.title);
        if (data.contains("replay")) {
            const auto& replay = data.at("replay");
            if (replay.is_string()) {
                const auto path = name(data,"replay");
                require(path.ends_with(".json") && path.find('\0')==std::string::npos &&
                        !assetPath(path).has_root_path(),"expected relative JSON replay");
                test.tape = InputTape::load(scene,resolveAsset(fs::canonical(fs::absolute(file).parent_path()),path));
            } else test.tape = InputTape::parse(scene,replay);
        }
        const auto& checks = data.at("checks");
        require(checks.is_array() && !checks.empty(),"case needs checks: "+test.title);
        count += checks.size();
        require(count<=4096,"suite exceeds 4096 checks");
        for (std::size_t i=0;i<checks.size();++i) {
            try {
                auto check = parseCheck(checks[i],entities,i,test.tape.size());
                graphics |= check.property=="pixels";
                test.checks.push_back(std::move(check));
            } catch (const std::exception& error) {
                throw std::invalid_argument(test.title+".checks["+std::to_string(i)+"]: "+error.what());
            }
        }
        std::stable_sort(test.checks.begin(),test.checks.end(),[](const auto& a,const auto& b){ return a.tick<b.tick; });
    }
    return result;
}

Json readValue(const Check& c, const Simulation& sim, const std::vector<std::size_t>& coverage) {
    const auto& p = c.property;
    const auto& game = sim.objectives();
    if (p=="state") return game.outcome()==Outcome::Won ? "won" : game.outcome()==Outcome::Lost ? "lost" : "playing";
    if (p=="collected") return game.collected();
    if (p=="metric") {
        const auto metrics = sim.metrics();
        const auto key = name(c.spec,"key");
        if (!metrics.contains(key)) throw std::invalid_argument("metric not reported: "+key);
        return metrics.at(key);
    }
    if (p=="exists") return c.id!=missing;
    if (c.id==missing) throw std::invalid_argument("entity missing: "+name(c.spec,"id"));
    const auto& e = sim.world().entities.at(c.id);
    if (p=="position") return e.position;
    if (p=="velocity") return e.velocity;
    if (p=="rotation") return e.rotation;
    if (p=="color") return e.color;
    if (p=="pixels") return coverage.at(c.id);
    if (p=="eventTick") {
        for (const auto& event : game.events()) if (event.entity==c.id) return event.tick;
        return nullptr;
    }
    if (p=="distance" || p=="contact") {
        if (c.other==missing) throw std::invalid_argument("entity missing: "+name(c.spec,"other"));
        const auto& other = sim.world().entities.at(c.other);
        require(e.flat()==other.flat(),"cannot compare 2D pixels with 3D units");
        if (p=="contact") {
            for (const auto& event : sim.contacts())
                if (event.mover==c.id && event.obstacle==c.other) return true;
            return false;
        }
        double squared=0;
        for (int i=0;i<(e.flat()?2:3);++i) {
            const double d = double(e.position[i])-other.position[i];
            squared += d*d;
        }
        return std::sqrt(squared);
    }
    require(bool(e.animation),"entity has no animation: "+e.id);
    if (p=="clip") return e.pose.moving ? "move" : "idle";
    if (p=="flipped") return e.pose.flipped;
    return e.pose.frame;
}

bool matches(const Json& actual, const Json& spec) {
    if (!spec.contains("equals")) return number(actual) && (!spec.contains("min") || actual>=spec["min"]) &&
                                                              (!spec.contains("max") || actual<=spec["max"]);
    const auto& expected = spec.at("equals");
    if (!spec.contains("tolerance")) return actual==expected;
    auto near = [&](const Json& a,const Json& b) {
        return number(a) && number(b) && std::abs(a.get<double>()-b.get<double>()) <= spec["tolerance"].get<double>();
    };
    if (actual.is_array()) return std::equal(actual.begin(),actual.end(),expected.begin(),expected.end(),near);
    return near(actual,expected);
}
}

Json evaluate(const Scene& scene, const fs::path& suiteFile, const CoverageReader& readCoverage) {
    bool graphics=false;
    const auto cases = parseCases(scene,suiteFile,graphics);
    require(!graphics || bool(readCoverage),"pixels: graphics readback service unavailable");
    auto failures = Json::array();
    std::size_t checks=0, readbacks=0;
    for (const auto& test : cases) {
        Simulation sim(scene);
        std::vector<std::size_t> pixels;
        bool measured=false;
        for (const auto& c : test.checks) {
            if (c.tick!=sim.ticks()) {
                test.tape.play(sim,c.tick-std::size_t(sim.ticks()));
                measured=false;
            }
            if (c.property=="pixels" && !measured) {
                pixels = readCoverage(sim);
                require(pixels.size()==sim.world().entities.size(),"invalid graphics readback: expected one count per entity");
                measured=true;
                ++readbacks;
            }
            ++checks;
            Json actual;
            std::string reason;
            try {
                actual = readValue(c,sim,pixels);
                if (matches(actual,c.spec)) continue;
                reason = "expectation mismatch";
            } catch (const std::invalid_argument& error) {
                reason = error.what();
            }
            failures.push_back({{"case",test.title},{"index",c.index},{"check",c.spec},
                                {"actual",actual},{"reason",reason}});
        }
    }
    return {{"passed",failures.empty()},{"cases",cases.size()},{"checks",checks},
            {"readbacks",readbacks},{"failures",std::move(failures)}};
}
}
