#pragma once
// v2 project manifest (project.haniya, format 2). Zero third-party types appear here.
#include <haniya/base/Id.hpp>
#include <haniya/base/Result.hpp>
#include <haniya/script/Input.hpp>
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace haniya::runtime {
using base::Error;
using base::ErrorCode;
using base::ProjectId;
template<class T> using Result = base::Result<T>;

struct WindowConfig {
    std::string title = "HaniyaEngine";
    std::uint32_t width = 1280;
    std::uint32_t height = 720;
    bool resizable = true;
    bool fullscreen = false;
    bool vsync = true;
    float maxFps = 0;  // 0 is unlimited.
};

// The "limits" object. They only stop runaway programs, so the defaults are far above normal use;
// an unset value lets the engine choose from the machine it runs on.
struct ProjectLimits {
    std::optional<std::uint64_t> scriptMemoryMiB, scriptStackKiB, scriptLoadMegaOps, scriptStepMegaOps;
    std::optional<std::uint64_t> resourceMemoryMiB;
    std::uint32_t voices = 256;
};

// The "build" object: where `haniya build` keeps its results and how much of them.
struct BuildSettings {
    std::string cache;  // A folder, absolute or relative to the project. Empty is the user's shared cache.
    std::optional<std::uint64_t> cacheMiB;
};

struct ProjectManifest {
    std::uint32_t format = 2;
    ProjectId id;
    std::string name{};
    std::string version = "0.1.0";
    std::string entry{};
    std::string source{};
    std::uint32_t tickHz = 60;
    WindowConfig window{};
    ProjectLimits limits{};
    BuildSettings build{};
    std::string modulesDir = "dist";
    std::string shadersDir = "Shaders";
    std::string assetsDir = "Assets";
    std::map<std::string, std::string> fonts{};
    std::map<std::string, std::string> sounds{};
    std::vector<std::string> extensions{};
    std::map<std::string, std::vector<script::ActionBinding>> actions{};
    std::filesystem::path root{};
    std::filesystem::path manifestPath{};
};

bool isV2Project(const std::filesystem::path& path);
Result<ProjectManifest> loadProject(const std::filesystem::path& path);
bool isCleanRelativePath(std::string_view rel);
}
