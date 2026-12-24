#pragma once
// The steps of building a project, shared by the files of this module.
#include "Modules.hpp"
#include <haniya/cook/Project.hpp>
#include <haniya/extensions/Loader.hpp>
#include <haniya/import/Import.hpp>
#include <haniya/runtime/Session.hpp>

namespace haniya::cook {
std::filesystem::path cacheOf(const runtime::ProjectManifest&, const BuildOptions&);
using KnownNodes = std::map<std::string, Known>;

std::string cookScript(std::string_view name);
std::string engineVersion();  // Changes with every change of the engine that could change a product.

// A project as the build needs it: nothing runs, no window, no device.
struct Opened {
    explicit Opened(runtime::ProjectManifest m) : manifest(std::move(m)) {}
    runtime::ProjectManifest manifest;
    extensions::ExtensionManager extensions;  // Outlives everything that holds its callbacks.
    world::World world;
    std::optional<world::Simulation> simulation;
    content::Registry registry;
    std::shared_ptr<const assets::Importers> importers;
    script::Services services;
    Values libraries;                         // Digests of the native extensions.
    content::ByteLimit limit;
};
Result<std::unique_ptr<Opened>> openProject(const std::filesystem::path&, const Hosting& = {});
Sources::Reader readerOf(const Opened&);
content::FileReader readerOf(const Opened&, Context&);  // Finds "Art/wall" as the runtime does.

// What running the modules gives.
struct GeneratorNote {
    std::string id, place;
    Outcome outcome;
};
struct Evaluation {
    script::Program program;
    std::vector<GeneratorNote> generators;
};
// Adds the nodes "module:<path>" and "script" and gives what they found. Static generators are nodes
// "generator:<key>", which run inside "script".
Result<Evaluation> evaluateScripts(Opened&, const Hosting&, Store&, Sources&, const Options&, Builder&, const KnownNodes&);

// Nodes "content:<key>" and "import:<key>" for all static content.
// Models that are drawn have a node "levels:<key>" as well: with levels of detail, or empty where they need none.
bool drawsLevels(const Opened&, const content::Node&);
Status contentNodes(const Opened&, const script::Program&, std::vector<Node>&);
Status soundNodes(Opened&, std::vector<Node>&);
// Nodes "shader:<name>" for the files at the top of the shader folder.
std::vector<Node> shaderNodes(const Opened&, const std::optional<ShaderTool>&, std::vector<std::string>& unbuilt);
// These and the shaders that scripts asked for, compiled in every way they are drawn together; nothing when there are none.
Result<std::optional<Bytes>> shaderLibrary(const Opened&, const Hosting&, const std::vector<script::ShaderCompileRequest>& asked, Builder&, Sources&, const KnownNodes&, std::size_t& programs);

std::string writeReport(const Report&);  // As kept in the cache.
std::optional<Report> readReport(const std::string&);
}
