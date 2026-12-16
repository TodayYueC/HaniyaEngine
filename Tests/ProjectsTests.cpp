#include "Apps/Projects.hpp"
#include "Engine/Document.hpp"
#include "Engine/Scene.hpp"
#include "Tools/AssetManifest.hpp"
#include <fstream>
#include <set>
#include <cstdlib>
#include <iostream>
#include <random>
#include <stdexcept>

namespace fs = std::filesystem;
namespace projects = haniya::projects;

static void expect(bool ok) {
    if (!ok) throw std::runtime_error("Project test failed");
}

static void rejects(auto action) {
    try { action(); }
    catch (const std::exception&) { return; }
    throw std::runtime_error("Expected project operation to fail");
}

int main(int argc, char** argv) try {
    const auto samples = argc > 1 ? fs::path(argv[1])
        : fs::path(__FILE__).parent_path().parent_path() / "Samples";
    const auto temp = fs::temp_directory_path() / ("haniya-projects-" + std::to_string(std::random_device{}()));
    expect(fs::create_directory(temp));
    struct Cleanup {
        fs::path root;
        ~Cleanup() { std::error_code ec; fs::remove_all(root, ec); }
    } cleanup{temp};
    auto config = temp / u8"配置";
#ifdef _WIN32
    expect(_wputenv_s(L"HANIYA_CONFIG_HOME", config.c_str()) == 0);
#else
    expect(setenv("HANIYA_CONFIG_HOME", config.c_str(), 1) == 0);
#endif
    expect(projects::recent().empty() && projects::defaultRoot().is_absolute());
    auto dir = temp / u8"项目";
    fs::create_directory(dir);
    auto p = projects::create(dir, "测试", "2d", samples);
    expect(p.root == fs::canonical(dir) && p.scenes.size() == 1 && p.entry == p.scenes.front());
    auto player = haniya::load(p.entry).entities.back();
    expect(player.id == "player" && player.flat() && player.body == haniya::Body::Kinematic);
    rejects([&]{ projects::create(dir, "overwrite", "3d", samples); });
    rejects([&]{ projects::addScene(p, "../escape", "2d"); });
    rejects([&]{ projects::addScene(p, "bad", "Glide"); });
    expect(!fs::exists(temp / "escape.json") && !fs::exists(dir / "bad.json"));
    p = projects::addScene(p, "关卡", "3d");
    auto next = p.root / u8"关卡.json";
    expect(p.scenes.size() == 2 && !haniya::load(next).entities.back().flat());
    rejects([&]{ projects::addScene(p, "关卡", "2d"); });
    rejects([&]{ projects::setEntry(p, "../escape.json"); });
    projects::setEntry(p, next.filename());
    expect(projects::open(dir / "project.haniya").entry == next);
    projects::setEntry(p, p.entry);
    expect(projects::open(dir).entry == p.entry);
    auto other = projects::create(temp / "other", "Other", "3d", samples);
    projects::remember(p);
    projects::remember(other);
    projects::remember(p);
    expect(projects::recent() == std::vector<fs::path>{p.root, other.root});
    for (std::string type : {"Orchard","Valley","Glide","Switchback"}) {
        auto project = projects::create(temp / type, type, type, samples);
        expect(!haniya::load(project.entry).entities.empty());
        expect(fs::exists(project.root / (type + ".replay.json")));
        expect(!fs::exists(project.root / "Harbor.json"));
        expect(!fs::exists(project.root / "Switchback.loss.json"));
    }
    // C01: a template copies exactly the shared dependency result plus source metadata.
    const auto examples = temp / "examples";
    fs::create_directories(examples / "Models");
    for (auto name : {"Valley.json", "Valley.replay.json"}) fs::copy_file(samples / name, examples / name);
    for (const auto& model : fs::directory_iterator(samples / "Models"))
        fs::copy_file(model.path(), examples / "Models" / model.path().filename());
    fs::copy_file(samples / "Models/spruce.glb", examples / "Models/unused.glb");
    auto writeMeta = [&](const char* importer) {
        std::ofstream(examples / "Models/spruce.glb.meta", std::ios::binary)
            << "haniya-meta 1\nid 0123456789abcdef0123456789abcdef\nimporter " << importer << " 1\nset units 1\n";
    };
    writeMeta("glb");
    const auto listed = haniya::inspectAssets(haniya::load(examples / "Valley.json"), examples / "Valley.json").at("dependencies");
    std::set<fs::path> expected{"Valley.json", "Valley.replay.json", "project.haniya", "Models/spruce.glb.meta"};
    for (const auto& file : listed.at("files")) expected.insert(file.at("path").get<std::string>());
    expect(listed.at("metadata") == nlohmann::json::array({"Models/spruce.glb.meta"}));
    auto valley = projects::create(temp / "metadata", "Valley", "Valley", examples);
    std::set<fs::path> copied;
    for (const auto& entry : fs::recursive_directory_iterator(valley.root))
        if (entry.is_regular_file()) copied.insert(entry.path().lexically_relative(valley.root).generic_string());
    expect(copied == expected && !fs::exists(valley.root / "Models/unused.glb"));
    writeMeta("gltf");
    rejects([&]{ projects::create(temp / "mismatch", "Valley", "Valley", examples); });
    expect(!fs::exists(temp / "mismatch"));
    rejects([&]{ projects::create(temp / "failed", "Bad", "Glide", dir); });
    expect(!fs::exists(temp / "failed"));
    auto bad = haniya::readDocument(dir / "project.haniya");
    bad["scenes"] = {"../other/Main.json"};
    bad["entry"] = "../other/Main.json";
    fs::remove(dir / "project.haniya");
    haniya::createDocument(dir / "project.haniya", bad);
    rejects([&]{ projects::open(dir); });
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
