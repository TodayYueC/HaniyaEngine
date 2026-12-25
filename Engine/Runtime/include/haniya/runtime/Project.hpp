#pragma once
// v2 project manifest (project.haniya, format 2). Zero third-party types appear here.
#include <haniya/base/Id.hpp>
#include <haniya/base/Result.hpp>
#include <haniya/extensions/Loader.hpp>
#include <haniya/runtime/Packages.hpp>
#include <haniya/script/Input.hpp>
#include <array>
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace haniya::runtime {
using base::Error;
using base::ErrorCode;
using base::AssetId;
using base::ProjectId;
using base::SceneId;
template<class T> using Result = base::Result<T>;

// The "window.loading" object: what a window shows until the first picture of the game is there.
struct LoadingPicture {
    bool operator==(const LoadingPicture&) const = default;
    std::string image;                    // Of the project; empty for none.
    bool cover = true;                    // Fills the window, cut at the edges; or else all of it is seen.
    std::array<float, 3> background{.08f, .09f, .11f};    // As on the screen, not linear.
    std::optional<std::array<float, 3>> bar{{.75f, .78f, .82f}};  // How far it has come.
};

struct WindowConfig {
    std::string title = "HaniyaEngine";
    std::uint32_t width = 1280;
    std::uint32_t height = 720;
    bool resizable = true;
    bool fullscreen = false;
    bool vsync = true;
    float maxFps = 0;  // 0 is unlimited.
    LoadingPicture loading;
};

// The "limits" object. They only stop runaway programs, so the defaults are far above normal use;
// an unset value lets the engine choose from the machine it runs on.
struct ProjectLimits {
    std::optional<std::uint64_t> scriptMemoryMiB, scriptStackKiB, scriptLoadMegaOps, scriptStepMegaOps;
    std::optional<std::uint64_t> resourceMemoryMiB, taskThreads;
    std::uint32_t voices = 256;
};

// The "build" object: where `haniya build` keeps its results and how much of them.
struct BuildSettings {
    std::string cache;  // A folder, absolute or relative to the project. Empty is the user's shared cache.
    bool shaderCompiler = false;  // Players come with it, for shaders that are written while the game runs.
    std::optional<std::uint64_t> cacheMiB;
    std::vector<std::string> formats;  // Libraries that read files while the game runs, besides those the build sees in use.
    std::vector<std::string> include;  // Files and folders a release needs besides those the build finds.
};

// What makes drawing cheaper without a visible difference. On unless a comparison or a special case needs it off.
struct OptimizeSettings {
    bool levels = true;      // Coarser stand-ins for static models that are far away.
    bool shareEqual = true;  // One copy of meshes and textures with the same content, and one draw for them.
    bool mergeDraws = true;  // One indirect call for small meshes in a row that are drawn alike.
};

struct SceneEntry {
    SceneId id;
    std::string path;
    std::string name;  // What scripts and other scenes call it: that of the file, unless project.haniya says otherwise.
};
// What scene files call by an id: a file, content that modules declare, or another scene file by its name. With
// `member` only that part of a model.
struct AssetEntry {
    AssetId id;
    std::string path, content, member;
};

// The "built" object, which `haniya build --out` writes: static content is made already.
struct BuiltContent {
    std::string content;  // The file with the products.
    std::string sha256;
    struct Module { std::string path, original, text; };  // Digests; an empty text means the module is gone.
    std::vector<Module> modules;
    // The scripts as machine code for one platform; elsewhere, and without it, they run interpreted.
    struct Scripts { std::string file, sha256, platform; };
    std::optional<Scripts> scripts{};
    struct File { std::string path, sha256; };
    std::optional<File> shaders{};  // The compiled ones; whoever draws loads them.
    std::vector<std::string> packages{};  // Names of the optional packages that came along.
    bool shaderCompiler = false;    // The game may write further ones while it runs.
};
std::string platformName();  // "windows-x64", "linux-arm64"...

// One manifest for authoring tools and the game. The game starts with the modules of `entry`, with a
// scene, or with both.
struct ProjectManifest {
    std::uint32_t format = 2;
    ProjectId id;
    std::string name{};
    std::string version = "0.1.0";
    std::string entry{};  // Empty when scenes are all there is.
    std::string source{};
    std::uint32_t tickHz = 60;
    WindowConfig window{};
    ProjectLimits limits{};
    BuildSettings build{};
    OptimizeSettings optimize{};
    std::optional<BuiltContent> built{};
    std::string modulesDir = "dist";
    std::string shadersDir = "Shaders";
    std::string assetsDir = "Assets";
    std::vector<SceneEntry> scenes{};
    std::optional<SceneId> startScene{};  // Set whenever there are scenes.
    std::vector<AssetEntry> assets{};
    std::map<std::string, std::string> fonts{};
    std::map<std::string, std::string> sounds{};
    std::vector<Package> packages{};  // "packages" and all that those need, each after what it needs. A release has none: they are part of it.
    std::vector<extensions::ExtensionFile> extensions{};  // Of the packages that the scripts use, and of the project.
    std::map<std::string, std::vector<script::ActionBinding>> actions{};
    std::filesystem::path root{};
    std::filesystem::path manifestPath{};

    bool uses(const Package& package) const;
};

bool isV2Project(const std::filesystem::path& path);
Result<ProjectManifest> loadProject(const std::filesystem::path& path);
bool isCleanRelativePath(std::string_view rel);
}
