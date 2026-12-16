#include "Projects.hpp"
#include "Engine/AssetPath.hpp"
#include "Engine/Document.hpp"
#include "Tools/AssetManifest.hpp"
#include <algorithm>
#include <cstdlib>
#include <random>
#include <set>
#include <stdexcept>

namespace haniya::projects {
namespace {
namespace fs = std::filesystem;
using Path = fs::path;
using Json = nlohmann::json;
constexpr auto manifest = "project.haniya";

void check(bool valid, const char* message) {
    if (!valid) throw std::invalid_argument(message);
}

std::string utf8(const Path& path) {
    auto bytes = path.generic_u8string();
    return {bytes.begin(), bytes.end()};
}

void checkName(const std::string& name) {
    check(!name.empty() && name.back() != '.' && name.back() != ' ' &&
          name.find_first_of("/\\:*?\"<>|") == std::string::npos &&
          std::none_of(name.begin(), name.end(), [](unsigned char c){ return c < 32; }),
          "Invalid project or scene name");
    auto base = name.substr(0, name.find('.'));
    for (char& c : base) if (c >= 'a' && c <= 'z') c -= 'a' - 'A';
    check(base != "CON" && base != "PRN" && base != "AUX" && base != "NUL" &&
          !(base.size() == 4 && (base.starts_with("COM") || base.starts_with("LPT")) &&
            base.back() >= '0' && base.back() <= '9'), "Reserved filename");
}

Path localFile(const Path& root, const std::string& name) {
    auto relative = assetPath(name);
    check(!relative.has_root_path() && !relative.empty(), "Expected a relative path");
    Path file = root;
    for (const auto& part : relative) {
        checkName(utf8(part));
        file /= part;
        check(!fs::is_symlink(file), "Unexpected link in project");
    }
    check(fs::is_regular_file(file) && fs::canonical(file) == file, "Invalid project file");
    return file;
}

Json blank(const std::string& type) {
    check(type == "2d" || type == "3d", "Unknown scene type");
    const bool flat = type == "2d";
    Scene scene;
    Entity ground;
    ground.id = "ground";
    ground.kind = flat ? "rect" : "box";
    ground.position = flat ? Vec3{480,270,0} : Vec3{0,-0.1f,0};
    ground.size = flat ? Vec3{960,540,1} : Vec3{10,0.2f,10};
    ground.color = "#254563";
    Entity player;
    player.id = "player";
    player.kind = flat ? "disc" : "box";
    player.position = flat ? Vec3{480,270,0} : Vec3{0,0.5f,0};
    player.size = flat ? Vec3{40,40,1} : Vec3{1,1,1};
    player.color = "#62FFDA";
    player.body = Body::Kinematic;
    scene.entities = {ground, player};
    return serialize(scene);
}

Json document(const Project& project) {
    auto scenes = Json::array();
    for (const auto& file : project.scenes) scenes.push_back(utf8(file.filename()));
    return {{"version",1}, {"name",project.name}, {"scenes",scenes},
            {"entry",utf8(project.entry.filename())}};
}

void replace(const Path& file, const Json& data) {
    auto temp = file;
    temp += "." + std::to_string(std::random_device{}()) + ".tmp";
    createDocument(temp, data);
    try {
        fs::rename(temp, file);
    } catch (...) {
        std::error_code ignored;
        fs::remove(temp, ignored);
        throw;
    }
}

Path environment(const char* key) {
#ifdef _WIN32
    auto value = _wgetenv(Path(key).c_str());
    return value ? Path(value) : Path{};
#else
    auto value = std::getenv(key);
    return value ? Path(value) : Path{};
#endif
}

Path home() {
    auto dir = environment("USERPROFILE");
    if (dir.empty()) dir = environment("HOME");
    check(dir.is_absolute(), "Missing home directory");
    return dir;
}

Path recentFile() {
    auto dir = environment("HANIYA_CONFIG_HOME");
    if (dir.empty()) dir = home() / ".haniya";
    return fs::absolute(dir) / "recent.json";
}
}

Project open(const Path& rootOrManifest) {
    check(!rootOrManifest.empty(), "Missing project path");
    const bool directory = fs::is_directory(rootOrManifest);
    check(directory || rootOrManifest.filename() == manifest, "Expected project.haniya");
    auto root = fs::canonical(directory ? rootOrManifest : fs::absolute(rootOrManifest).parent_path());
    const auto data = readDocument(localFile(root, manifest));
    check(data.at("version") == 1 && data.at("scenes").is_array(), "Invalid project manifest");
    Project project{data.at("name").get<std::string>(), root, {}, {}};
    checkName(project.name);
    const auto entry = data.at("entry").get<std::string>();
    std::set<Path> seen;
    for (const auto& item : data.at("scenes")) {
        const auto name = item.get<std::string>();
        checkName(name);
        auto file = localFile(root, name);
        check(file.extension() == ".json" && seen.insert(file).second, "Invalid or duplicate scene");
        parseScene(readDocument(file));
        project.scenes.push_back(file);
        if (name == entry) project.entry = file;
    }
    check(!project.entry.empty(), "Entry must be a listed scene");
    return project;
}

Project create(const Path& directory, const std::string& name,
               const std::string& type, const Path& examples) {
    checkName(name);
    const bool empty = type == "2d" || type == "3d";
    check(empty || type == "Orchard" || type == "Valley" || type == "Glide" ||
          type == "Switchback", "Unknown template");
    check(!directory.empty() && !fs::is_symlink(directory), "Invalid project directory");
    const auto target = fs::absolute(directory).lexically_normal();
    check(!fs::exists(target) || (fs::is_directory(target) && fs::is_empty(target)),
          "Project directory must be empty");
    const Path scene = empty ? "Main.json" : type + ".json";
    std::set<Path> files;
    Path source;
    if (!empty) {
        source = fs::canonical(examples);
        auto file = localFile(source, utf8(scene));
        // Same dependency result as asset checks and packages, plus source metadata sidecars.
        const auto dependencies = inspectAssets(load(file), file).at("dependencies");
        files.insert(scene);
        for (const auto& asset : dependencies.at("files")) {
            auto path = localFile(source, asset.at("path").get<std::string>());
            files.insert(path.lexically_relative(source));
        }
        for (const auto& sidecar : dependencies.at("metadata"))
            files.insert(localFile(source, sidecar.get<std::string>()).lexically_relative(source));
        auto replay = type + ".replay.json";
        if (fs::exists(source / replay)) {
            localFile(source, replay);
            files.insert(replay);
        }
    }

    // Roll back only paths created by this operation, including missing parents.
    std::vector<Path> created;
    auto mkdirs = [&](Path dir) {
        std::vector<Path> missing;
        while (!fs::exists(dir)) {
            check(dir != dir.parent_path(), "Missing filesystem root");
            missing.push_back(dir);
            dir = dir.parent_path();
        }
        for (auto it = missing.rbegin(); it != missing.rend(); ++it)
            if (fs::create_directory(*it)) created.push_back(*it);
    };
    try {
        mkdirs(target);
        const auto root = fs::canonical(target);
        check(fs::is_empty(root), "Project directory must be empty");
        Project project{name,root,root / scene,{root / scene}};
        if (empty) {
            createDocument(project.entry, blank(type));
            created.push_back(project.entry);
        }
        for (const auto& relative : files) {
            auto to = root / relative;
            auto parent = root;
            for (const auto& part : relative.parent_path()) {
                parent /= part;
                check(!fs::is_symlink(parent), "Unexpected destination link");
                mkdirs(parent);
                check(fs::canonical(parent) == parent, "Unexpected destination link");
            }
            check(fs::canonical(to.parent_path()) == to.parent_path() && !fs::is_symlink(to),
                  "Unexpected destination link");
            auto staging = root / (".copy-" + std::to_string(std::random_device{}()));
            check(fs::create_directory(staging), "Cannot stage asset");
            created.push_back(staging);
            created.push_back(staging / "asset");
            fs::copy_file(source / relative, created.back());
            fs::create_hard_link(created.back(), to);
            created.push_back(to);
            fs::remove(staging / "asset");
            fs::remove(staging);
        }
        createDocument(root / manifest, document(project));
        created.push_back(root / manifest);
        return open(root);
    } catch (...) {
        std::error_code ignored;
        for (auto it = created.rbegin(); it != created.rend(); ++it) fs::remove(*it, ignored);
        throw;
    }
}

Project addScene(const Project& current, const std::string& name, const std::string& type) {
    checkName(name);
    auto project = open(current.root);
    auto file = project.root / assetPath(name + ".json");
    check(!fs::is_symlink(file) && !fs::exists(file), "Scene already exists");
    project.scenes.push_back(file);
    createDocument(file, blank(type));
    try {
        replace(project.root / manifest, document(project));
    } catch (...) {
        std::error_code ignored;
        fs::remove(file, ignored);
        throw;
    }
    return project;
}

Project setEntry(const Project& current, const Path& scene) {
    auto project = open(current.root);
    auto file = project.root / scene;
    check(std::find(project.scenes.begin(), project.scenes.end(), file) != project.scenes.end(),
          "Scene does not belong to project");
    project.entry = file;
    replace(project.root / manifest, document(project));
    return project;
}

std::vector<Path> recent() {
    std::vector<Path> result;
    auto file = recentFile();
    if (!fs::exists(file)) return result;
    auto data = readDocument(file);
    check(data.is_array(), "Invalid recent projects list");
    for (const auto& item : data) {
        auto root = assetPath(item.get<std::string>());
        std::error_code ec;
        if (root.is_absolute() && fs::is_regular_file(root / manifest, ec)) result.push_back(root);
    }
    return result;
}

void remember(const Project& project) {
    auto root = open(project.root).root;
    auto list = Json::array({utf8(root)});
    for (const auto& path : recent())
        if (path != root) list.push_back(utf8(path));
    auto file = recentFile();
    fs::create_directories(file.parent_path());
    replace(file, list);
}

Path defaultRoot() { return home() / "HaniyaProjects"; }
}
