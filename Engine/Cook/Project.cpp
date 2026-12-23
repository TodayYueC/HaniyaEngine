#include "Files.hpp"
#include "Release.hpp"
#include <haniya/base/Paths.hpp>
#include <haniya/runtime/Scene.hpp>
#include "EngineDigest.inc"
#include <haniya/base/Sha256.hpp>
#include <haniya/render/Components.hpp>
#include <algorithm>
#include <chrono>

namespace haniya::cook {
namespace fs = std::filesystem;
namespace {
// The report belongs to one folder: a copy of a project has its own history.
std::string reportName(const runtime::ProjectManifest& manifest) {
    const auto root = manifest.root.generic_u8string();
    return base::Sha256{}.text(manifest.id.text()).text(std::string_view(reinterpret_cast<const char*>(root.data()), root.size())).hex();
}

// Files below the shader folder are found as Slang includes; only those at its top are materials.
std::vector<Node> shaderNodes(const Opened& project, const std::optional<ShaderTool>& tool, std::vector<std::string>& unbuilt) {
    std::error_code ec;
    std::set<std::string> names;
    for (const auto& entry : fs::directory_iterator(project.manifest.root / base::pathOf(project.manifest.shadersDir), ec))
        if (entry.is_regular_file(ec) && entry.path().extension() == ".slang") names.insert(base::pathText(entry.path().filename()));
    std::vector<Node> out;
    for (const auto& name : names) {
        const auto file = project.manifest.shadersDir + "/" + name;
        if (!tool) {
            unbuilt.push_back(file + ": this program has no shader compiler; the haniya command of the Vulkan tools has one");
            continue;
        }
        auto& node = out.emplace_back(Node{"shader:" + name.substr(0, name.size() - 6), "shader", "slang", tool->version});
        node.place = file;
        node.params = {{"file", file}};
        node.run = [&tool, file](Context& context) { return tool->compile(context, file); };
    }
    return out;
}

// Content of the start scene joins that of the modules.
Status addScene(const Opened& project, script::Program& program) {
    auto scene = runtime::startScene(project.manifest);
    if (auto* error = std::get_if<Error>(&scene)) return *error;
    if (!std::get<0>(scene)) return {};
    auto nodes = runtime::sceneContent(project.manifest, *std::get<0>(scene), *project.importers);
    if (auto* error = std::get_if<Error>(&nodes)) return *error;
    for (auto& node : std::get<0>(nodes)) program.nodes.push_back(std::move(node));
    return {};
}

void add(Report& report, const Builder& builder) {
    for (const auto& [id, node] : builder.nodes()) {
        const auto it = builder.outcomes().find(id);
        report.nodes.push_back({id, node.kind, node.tool, node.version, node.place, it == builder.outcomes().end() ? Outcome{} : it->second});
    }
}
Result<Released> release(Opened& project, const Hosting& hosting, Store& store, Sources& sources, const Options& options, Builder& builder,
                         const KnownNodes& before, const script::Program& scripts, const script::Program& program, const BuildOptions& settings) {
    Result<Stripped> stripped = Stripped{};
    if (!project.manifest.entry.empty()) stripped = stripScripts(project, hosting, store, sources, options, builder, before, scripts);
    if (auto* error = std::get_if<Error>(&stripped)) return *error;
    auto folder = fs::absolute(settings.out).lexically_normal();
    if (!folder.has_filename()) folder = folder.parent_path();  // "game/" is "game".
    auto map = fs::absolute(settings.map.empty() ? fs::path(folder).concat(".map.json") : settings.map).lexically_normal();
    const auto& scripted = std::get<Stripped>(stripped);
    std::optional<NativeScripts> native;
    std::string note;
    if (!scripted.modules.empty() && settings.scripts != BuildOptions::Scripts::Interpreted) {
        const std::string missing = "no C compiler was found (Visual Studio with C++, clang or gcc; HANIYA_CC names another)";
        if (const auto compiler = findCompiler()) {
            auto made = compileScripts(*compiler, scripted.modules, builder, before);
            if (auto* error = std::get_if<Error>(&made)) return *error;
            native = std::get<NativeScripts>(std::move(made));
        } else if (settings.scripts == BuildOptions::Scripts::Compiled) {
            return Error{ErrorCode::Unsupported, "scripts", missing};
        } else {
            note = missing + ": the scripts of this release run interpreted, several times slower than compiled";
        }
    }
    auto out = writeRelease(project, hosting, program, scripted, native, builder, sources, folder, map);
    if (auto* made = std::get_if<Released>(&out); made && !note.empty()) made->notes.push_back(note);
    return out;
}
}  // namespace

fs::path cacheOf(const runtime::ProjectManifest& manifest, const BuildOptions& options) {
    if (!options.cache.empty()) return options.cache;
    if (manifest.build.cache.empty()) return defaultCacheFolder();
    const auto& text = manifest.build.cache;
    const fs::path path(std::u8string(text.begin(), text.end()));
    return path.is_absolute() ? path : manifest.root / path;
}

std::string engineVersion() { return std::string("engine ") + engineDigest; }

std::size_t Report::count(State state) const {
    return std::size_t(std::count_if(nodes.begin(), nodes.end(), [&](const NodeReport& n) { return n.outcome.state == state; }));
}

Result<std::unique_ptr<Opened>> openProject(const fs::path& path) {
    auto manifest = runtime::loadProject(path);
    if (auto* error = std::get_if<Error>(&manifest)) return *error;
    auto out = std::make_unique<Opened>(std::get<0>(std::move(manifest)));
    out->simulation.emplace(out->world, 1.0f / float(out->manifest.tickHz));
    if (auto error = render::install(out->world)) return *error;
    if (auto error = world::installOrigins(out->world)) return *error;
    if (auto error = systems::installAudio(*out->simulation)) return *error;
    out->limit = {std::size_t(runtime::resourceLimits(out->manifest.limits, {}).bytes)};
    out->registry = content::Registry::standard();
    auto table = importers::standard();
    for (const auto& extension : out->manifest.extensions)
        if (auto error = out->extensions.load(out->manifest.root, extension, *out->simulation, out->registry, table, out->services)) return *error;
    for (const auto& extension : out->extensions.loaded()) {
        auto bytes = runtime::readProjectFile(out->manifest.root, extension.file, {});
        if (auto* error = std::get_if<Error>(&bytes)) return *error;
        out->libraries.emplace_back("extension " + extension.name, base::sha256(std::span<const std::uint8_t>(std::get<0>(bytes))));
    }
    out->importers = std::make_shared<const assets::Importers>(std::move(table));
    if (auto error = importers::addOperators(out->registry, out->importers)) return *error;
    if (auto error = runtime::addSceneOperators(out->registry)) return *error;
    out->services.registerOperators = [registry = &out->registry](content::Registry& into) -> Status {
        into = *registry;
        return {};
    };
    return out;
}

Sources::Reader readerOf(const Opened& project) {
    return [&project](std::string_view path) { return runtime::readProjectFile(project.manifest.root, path, project.limit); };
}
content::FileReader readerOf(const Opened& project, Context& context) {
    return [&](std::string_view path) {
        return importers::findFile(*project.importers, [&](std::string_view exact) { return context.read(std::string(exact)); }, path);
    };
}

Result<Report> build(const fs::path& path, const Hosting& hosting, const BuildOptions& settings) {
    const auto started = std::chrono::steady_clock::now();
    auto opened = openProject(path);
    if (auto* error = std::get_if<Error>(&opened)) return *error;
    auto& project = *std::get<0>(opened);
    const auto& manifest = project.manifest;
    auto storage = Store::open(cacheOf(manifest, settings));
    if (auto* error = std::get_if<Error>(&storage)) return *error;
    auto& store = *std::get<0>(storage);

    Report report{manifest.name, manifest.root, store.folder(), runtime::platformName(), settings.quality, settings.cacheMiB.value_or(manifest.build.cacheMiB.value_or(defaultCacheMiB))};
    KnownNodes before;
    if (const auto text = store.last(reportName(manifest)))
        if (const auto last = readReport(*text))
            for (const auto& node : last->nodes)
                if (!node.outcome.inputs.empty()) before[node.id] = {node.outcome.key, node.outcome.inputs};

    const Options options{report.platform, settings.quality, settings.jobs, settings.cancel};
    Sources sources(readerOf(project));
    Builder builder(store, sources, options);
    auto evaluated = evaluateScripts(project, hosting, store, sources, options, builder, before);
    if (auto* error = std::get_if<Error>(&evaluated)) return *error;
    const auto& [scripts, generators] = std::get<Evaluation>(evaluated);
    auto program = scripts;
    if (auto error = addScene(project, program)) return *error;
    std::vector<Node> nodes;
    if (auto error = contentNodes(project, program, nodes)) return *error;
    if (auto error = soundNodes(project, nodes)) return *error;
    for (auto& node : shaderNodes(project, hosting.shaders, report.unbuilt)) nodes.push_back(std::move(node));
    for (const auto& bake : hosting.bakes)
        if (auto error = bake(manifest, program, nodes)) return *error;
    if (auto error = builder.run(std::move(nodes), before)) return *error;
    std::optional<Error> unreleased;
    if (!settings.out.empty() && !builder.firstError() && !(settings.cancel && settings.cancel->load())) {
        auto released = release(project, hosting, store, sources, options, builder, before, scripts, program, settings);
        if (auto* error = std::get_if<Error>(&released)) unreleased = *error;
        else report.released = std::get<Released>(std::move(released));
    }

    add(report, builder);
    for (const auto& g : generators) {
        auto outcome = g.outcome;
        // A script that was not run again says nothing about what its generators read, but the last report did.
        if (const auto it = before.find(g.id); outcome.inputs.empty() && it != before.end() && it->second.key == outcome.key) outcome.inputs = it->second.inputs;
        report.nodes.push_back({g.id, "generator", "quickjs", engineVersion(), g.place, std::move(outcome)});
    }
    std::sort(report.nodes.begin(), report.nodes.end(), [](const NodeReport& a, const NodeReport& b) { return a.id < b.id; });
    report.cancelled = settings.cancel && settings.cancel->load();
    report.error = builder.firstError();
    if (!report.error) report.error = unreleased;
    report.milliseconds = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
    if (auto error = store.setLast(reportName(manifest), writeReport(report)); error && !report.error) report.error = error;
    report.reclaimed = store.reclaim(report.cacheMiB << 20);
    return report;
}

Result<Report> lastReport(const fs::path& path, const BuildOptions& settings) {
    auto manifest = runtime::loadProject(path);
    if (auto* error = std::get_if<Error>(&manifest)) return *error;
    const auto& m = std::get<0>(manifest);
    auto store = Store::open(cacheOf(m, settings));
    if (auto* error = std::get_if<Error>(&store)) return *error;
    if (const auto text = std::get<0>(store)->last(reportName(m)))
        if (auto report = readReport(*text)) return std::move(*report);
    return Error{ErrorCode::MissingInput, shown(m.root), "this cache has no build of the project"};
}
}
