#include "../Engine/Scene.hpp"

#include <atomic>
#include <chrono>
#include <fstream>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <thread>

namespace {
using Json = nlohmann::json;
namespace fs = std::filesystem;
using haniya::Scene;

// Keep checks and their side effects active with NDEBUG.
#define CHECK(condition) do { if (!(condition)) throw std::runtime_error( \
    std::string("check failed at line ") + std::to_string(__LINE__) + ": " #condition); } while (false)

template<class F>
void rejects(F operation, const std::string& message) {
    try {
        operation();
    } catch (const std::exception& e) {
        if (std::string(e.what()).find(message) != std::string::npos) return;
        throw std::runtime_error("expected '" + message + "', got: " + e.what());
    }
    throw std::runtime_error("expected failure containing: " + message);
}

Json sample() {
    return Json::parse(R"({
        "version":1,"revision":0,"entities":[
            {"id":"a","kind":"box","position":[1,-2,0.5],"size":[2,3,4],"color":"#aaBB09"}
        ]
    })");
}

void validation() {
    auto doc = sample();
    auto& item = doc["entities"][0];
    for (const auto* kind : {"box", "sphere", "rect", "disc"}) {
        item["kind"] = kind;
        auto scene = haniya::parseScene(doc);
        CHECK(scene.entities.size() == 1);
        CHECK(scene.entities.front().velocity == haniya::Vec3{});
        CHECK(scene.entities.front().size[0] == 2);
        auto encoded = haniya::serialize(scene);
        CHECK(encoded["entities"][0]["kind"] == kind);
        CHECK(haniya::serialize(haniya::parseScene(encoded)) == encoded);
    }
    for (const auto* key : {"id", "kind", "position", "size", "color"}) {
        auto invalid = doc;
        invalid["entities"][0].erase(key);
        rejects([&] { haniya::parseScene(invalid); }, key);
    }
    auto bad = [&](Json changes, const char* reason) {
        auto invalid = doc;
        invalid["entities"][0].update(changes);
        rejects([&] { haniya::parseScene(invalid); }, reason);
    };
    bad({{"id", "  "}}, "id");
    bad({{"kind", "cube"}}, "kind");
    bad({{"position", {1, 2}}}, "position");
    bad({{"velocity", {0, false, 1}}}, "velocity");
    bad({{"velocity", {0, 0, 1e100}}}, "velocity");
    bad({{"position", {0, std::numeric_limits<double>::quiet_NaN(), 0}}}, "position");
    bad({{"size", {1, 0, 1}}}, "size");
    bad({{"size", {1, 1, -1}}}, "size");
    bad({{"color", "#12345Z"}}, "color");
    bad({{"color", "abcdef"}}, "color");
    bad({{"extra", 1}}, "extra");
    for (const Json& value : Json::array({-1, 1.0, true, "1", nullptr})) {
        auto invalid = doc;
        invalid["revision"] = value;
        rejects([&] { haniya::parseScene(invalid); }, "revision");
    }
    doc["version"] = 2;
    rejects([&] { haniya::parseScene(doc); }, "version");
    doc = sample();
    doc["entities"].push_back(sample()["entities"][0]);
    rejects([&] { haniya::parseScene(doc); }, "duplicate");
    auto invalid = haniya::parseScene(sample());
    invalid.entities[0].velocity[0] = std::numeric_limits<float>::infinity();
    rejects([&] { haniya::serialize(invalid); }, "velocity");
}

void patches() {
    auto scene = haniya::parseScene(sample());
    const auto original = haniya::serialize(scene);
    auto extra = sample()["entities"][0];
    extra["id"] = "b";
    Json add = {{"op", "add"}, {"entity", extra}};
    Json set = {{"op", "set"}, {"id", "b"}, {"changes", {{"velocity", {1, 2, 3}}, {"kind", "disc"}}}};
    Json remove = {{"op", "remove"}, {"id", "a"}};
    auto run = [&](Json ops) {
        return haniya::apply(scene, Json{{"revision", 0}, {"ops", ops}});
    };
    auto next = run({add, set, remove});
    CHECK(next.revision == 1 && next.entities.size() == 1);
    CHECK(next.entities[0].id == "b" && next.entities[0].kind == "disc");
    CHECK(next.entities[0].velocity[2] == 3);
    CHECK(next.entities[0].color == scene.entities[0].color);
    CHECK(run({add, remove, Json{{"op", "add"}, {"entity", sample()["entities"][0]}}})
              .entities.back().id == "a");
    rejects([&] { run({add, add}); }, "duplicate");
    rejects([&] { run({remove, remove}); }, "unknown entity");
    rejects([&] { run(Json::array({set})); }, "unknown entity");
    rejects([&] { run(Json::array()); }, "nonempty");
    rejects([&] { run(Json::array({Json{{"op", "clear"}}})); }, "unknown operation");
    set["changes"] = {{"id", "c"}};
    rejects([&] { run({add, set}); }, "unknown field");
    set["changes"] = {{"size", {1, 0, 1}}};
    rejects([&] { run({add, remove, set}); }, "size");
    CHECK(haniya::serialize(scene) == original);
    rejects([&] { haniya::apply(next, Json{{"revision", 0}, {"ops", {remove}}}); }, "conflict");
    scene.revision = std::numeric_limits<std::uint64_t>::max();
    CHECK(haniya::parseScene(haniya::serialize(scene)).revision == scene.revision);
    rejects([&] {
        haniya::apply(scene, Json{{"revision", scene.revision}, {"ops", {remove}}});
    }, "exhausted");
}

struct TempDirectory {
    fs::path path = fs::temp_directory_path() /
        ("haniya-scene-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    TempDirectory() { CHECK(fs::create_directory(path)); }
    ~TempDirectory() {
        std::error_code ignored;
        fs::remove_all(path, ignored);
    }
};

void persistence() {
    TempDirectory dir;
    const auto file = dir.path / "scene.json";
    const auto scene = haniya::parseScene(sample());
    auto next = scene;
    next.revision = 1;
    rejects([&] { haniya::save(file, next, 0); }, "cannot open");
    haniya::save(file, scene);
    rejects([&] { haniya::save(file, next); }, "already exists");
    rejects([&] { haniya::save(file, scene, 0); }, "advance");
    CHECK(haniya::serialize(haniya::load(file)) == haniya::serialize(scene));

    std::atomic<int> successes{}, conflicts{};
    auto writer = [&](const char* id) {
        auto candidate = next;
        candidate.entities[0].id = id;
        try {
            haniya::save(file, candidate, 0);
            ++successes;
        } catch (const std::exception& e) {
            if (std::string(e.what()).find("conflict") != std::string::npos) ++conflicts;
            else std::cerr << e.what() << '\n';
        }
    };
    {
        std::jthread first(writer, "first");
        std::jthread second(writer, "second");
    }
    CHECK(successes == 1 && conflicts == 1);
    const auto saved = haniya::load(file);
    CHECK(saved.revision == 1 && saved.entities.size() == 1);
    CHECK(saved.entities[0].id == "first" || saved.entities[0].id == "second");
    rejects([&] { haniya::save(file, next, 0); }, "conflict");
    CHECK(haniya::serialize(haniya::load(file)) == haniya::serialize(saved));
    std::ofstream(file) << R"({"revision":0,"revision":1,"entities":[],"version":1})";
    rejects([&] { haniya::load(file); }, "duplicate JSON key");
    std::ofstream(file) << sample().dump() << " trailing";
    rejects([&] { haniya::load(file); }, "parse error");
}
} // namespace

int main() {
    try {
        validation();
        patches();
        persistence();
        std::cout << "Scene tests passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "Scene tests failed: " << e.what() << '\n';
        return 1;
    }
}
