#pragma once
// Builds a v2 project: its scripts, static content, imported files and shaders become nodes of one
// build graph, and only what changed is made again.
#include <haniya/cook/Builder.hpp>
#include <haniya/runtime/Project.hpp>
#include <haniya/script/Build.hpp>

namespace haniya::cook {
// What a shader file becomes. The host of the build has the compiler; without one shaders are listed
// as not built.
struct ShaderTool {
    std::string version;
    // Reads the file, what describes it and what it includes through the context.
    std::function<Result<Made>(Context&, const std::string& file)> compile;
};
// Adds nodes that work on the products of others, such as "content:tower".
using Bake = std::function<Status(const runtime::ProjectManifest&, const script::Program&, std::vector<Node>&)>;

// What the application adds to a build. The engine's builder has neither fonts nor a device.
struct Hosting {
    std::function<script::Result<script::TextMetrics>(std::string_view, const script::TextStyle&)> measureText;
    std::function<script::Result<script::TextOutline>(std::string_view, const script::TextStyle&)> textOutline;
    std::string fonts;  // Tells apart what the two answer with.
    std::optional<ShaderTool> shaders;
    std::vector<Bake> bakes;
};

struct BuildOptions {
    std::filesystem::path cache{};            // Before build.cache of the project and the user's shared folder.
    std::optional<std::uint64_t> cacheMiB{};  // Before build.cacheMiB and defaultCacheMiB.
    std::string quality = "release";          // Part of every key, for hosts that build several.
    unsigned jobs = 0;                        // 0 is one per processor.
    const std::atomic<bool>* cancel = nullptr;
};

struct NodeReport {
    std::string id, kind, tool, version, place;
    Outcome outcome;
};
struct Report {
    std::string project;                  // Its name.
    std::filesystem::path root, cache;
    std::string platform, quality;
    std::uint64_t cacheMiB = 0;
    std::vector<NodeReport> nodes{};        // In order of ids.
    std::vector<std::string> unbuilt{};     // What this program cannot build, and why.
    double milliseconds = 0;              // The whole build.
    std::optional<Error> error{};           // The first one. Everything that does not depend on it is built.
    bool cancelled = false;
    Store::Reclaimed reclaimed{};
    std::size_t count(State state) const;
};
// For programs: a summary, then `which` nodes: "all", "changed" (all that were not reused), a kind or an id.
std::string reportJson(const Report&, const std::string& which = "changed");

[[nodiscard]] Result<Report> build(const std::filesystem::path& project, const Hosting&, const BuildOptions& = {});
// What the last build of the project found out, without building.
[[nodiscard]] Result<Report> lastReport(const std::filesystem::path& project, const BuildOptions& = {});
}
