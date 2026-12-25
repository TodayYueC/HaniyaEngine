#pragma once
// Builds a v2 project: its scripts, static content, imported files and shaders become nodes of one
// build graph, and only what changed is made again.
#include <haniya/cook/Builder.hpp>
#include <haniya/cook/Package.hpp>
#include <haniya/runtime/Session.hpp>
#include <haniya/script/Build.hpp>

namespace haniya::cook {
// What a shader file becomes. The host of the build has the compiler; without one shaders are listed
// as not built.
struct ShaderTool {
    std::string version;
    // Reads the file, what describes it and what it includes through the context.
    std::function<Result<Made>(Context&, const std::string& file)> compile;
    // For a release: nodes for everything drawing can ask for beyond the nodes of these files, and how one file
    // comes from the products of `parts`, which are ids of nodes. `asked` are shaders that scripts make.
    struct Library {
        std::vector<Node> nodes;
        std::vector<std::string> parts;
        std::function<Result<Bytes>(const std::vector<std::shared_ptr<const Bytes>>&)> join;
    };
    std::function<Result<Library>(const std::vector<std::string>& files, const std::vector<script::ShaderCompileRequest>& asked, const content::FileReader&)> library;
};
// Adds nodes that work on the products of others, such as "content:tower".
using Bake = std::function<Status(const runtime::ProjectManifest&, const script::Program&, std::vector<Node>&)>;

// What the application adds to a build. The engine's builder has neither fonts nor a device.
struct Hosting {
    std::function<script::Result<script::TextMetrics>(const script::TextContent&)> measureText;
    std::function<script::Result<script::TextOutline>(const script::TextContent&)> textOutline;
    std::function<script::Result<script::TextLayout>(const script::TextContent&)> layoutText;
    std::string fonts;  // Tells apart what the two answer with.
    std::optional<ShaderTool> shaders;
    std::function<content::Painter(const runtime::ProjectManifest&)> painter;  // Of images that shaders draw.
    std::vector<Bake> bakes;
    // What a game of the project runs with, for loading a release once before it is done.
    std::function<runtime::HostCallbacks(const runtime::ProjectManifest&)> session;
};

struct BuildOptions {
    std::filesystem::path cache{};            // Before build.cache of the project and the user's shared folder.
    std::optional<std::uint64_t> cacheMiB{};  // Before build.cacheMiB and defaultCacheMiB.
    std::string quality = "release";          // Part of every key, for hosts that build several.
    unsigned jobs = 0;                        // 0 is one per processor.
    const std::atomic<bool>* cancel = nullptr;
    // Writes the game as it ships into this folder: results of static content, no code that made them.
    std::filesystem::path out{};
    // Machine code of the scripts for this computer's platform, which takes a C compiler. Without code they run
    // interpreted: the same results, several times slower.
    enum class Scripts { CompiledIfPossible, Compiled, Interpreted } scripts = Scripts::CompiledIfPossible;
    std::optional<Packaging> package{};       // Adds the player, and makes a ZIP file of `out`.
    std::filesystem::path map{};              // For developers, from the release back to its sources. Beside `out` unless given.
};

// Meshes and lights that scripts create in the first step and leave alone after it.
struct Standing {
    std::string location;  // The line that creates them.
    std::size_t count{};
};
struct Released {
    std::filesystem::path folder, map;
    std::size_t files{}, packed{};            // Static assets with their results.
    std::uint64_t bytes{}, contentBytes{};
    std::vector<std::string> removedModules{}, notes{};
    std::string compiler{};                   // Of the machine code of its scripts; empty when they run interpreted.
    std::size_t compiledFunctions{};
    std::vector<std::string> interpreted{};   // Functions that cannot be compiled, and why.
    std::uint64_t scriptBytes{};
    script::Host::ContentWork work{};         // What loading it cost: no static generators.
    std::vector<std::string> decoders{};      // Libraries of "formats" that came along, for files read while the game runs.
    std::vector<std::pair<std::string, std::string>> packages{};  // Optional packages it comes with: names and versions.
    std::vector<std::string> scenes{};        // Scene files, by name.
    std::size_t shaders{};                    // Programs in its shader library.
    std::vector<runtime::EditState> edits{};  // Changes by hand, and what the code has there.
    std::vector<Standing> standing{};
    std::optional<Packed> package{};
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
    std::optional<Released> released{};
    std::size_t count(State state) const;
};
// For programs: a summary, then `which` nodes: "all", "changed" (all that were not reused), a kind or an id.
std::string reportJson(const Report&, const std::string& which = "changed");

std::string checkedJson(const Checked&);

[[nodiscard]] Result<Report> build(const std::filesystem::path& project, const Hosting&, const BuildOptions& = {});
// What the last build of the project found out, without building.
[[nodiscard]] Result<Report> lastReport(const std::filesystem::path& project, const BuildOptions& = {});
// Where something in a release comes from, as JSON: a place in its modules ("dist/main.js:3:9"), an asset
// or a part of one ("tower/roof"), or an object of its scene ("<id>/window/3"). `map` is the text of Released::map.
[[nodiscard]] Result<std::string> trace(std::string_view map, const std::string& what);
}
