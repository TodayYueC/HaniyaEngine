// Loads the scripts of a running project with static generators answered from the build cache, by the same
// rules as the build. The build then finds what the preview made, and the other way round.
#include "Observer.hpp"
#include <haniya/base/Paths.hpp>
#include <haniya/cook/Reuse.hpp>
#include <cstdio>

namespace haniya::cook {
namespace fs = std::filesystem;
namespace {
struct Memory {
    runtime::ProjectManifest manifest;
    std::string fonts;
    std::unique_ptr<Store> store;
    assets::Importers importers = importers::standard();
    content::ByteLimit limit{std::size_t(runtime::resourceLimits(manifest.limits, {}).bytes)};
    SlowContent slow{};
    KnownNodes before{};  // Which files a node read the last time.
};

struct Parts {  // Of one load; the observer refers to them.
    std::shared_ptr<Memory> memory;
    std::map<std::string, Bytes> modules;  // As they are loaded, whatever happens to the files meanwhile.
    Sources sources;
    ModuleGraph graph;
    Values common;
    Context context;
    Context* reading;

    Parts(std::shared_ptr<Memory> from, const std::vector<script::Source>& loaded)
        : memory(std::move(from)), modules([&] {
              std::map<std::string, Bytes> out;
              for (const auto& s : loaded) {
                  out[s.path] = Bytes(s.text.begin(), s.text.end());
                  if (!s.map.empty()) out[s.path + ".map"] = Bytes(s.map.begin(), s.map.end());
              }
              return out;
          }()),
          sources([this](std::string_view path) -> Result<Bytes> {
              if (const auto it = modules.find(std::string(path)); it != modules.end()) return it->second;
              return runtime::readProjectFile(memory->manifest.root, path, memory->limit);
          }),
          context(sources, {}, nullptr), reading(&context) {
        const auto& manifest = memory->manifest;
        for (const auto& [root, path, package] : manifest.extensions) {
            Sources files([&root, this](std::string_view name) { return runtime::readProjectFile(root, name, memory->limit); });
            for (const char* ending : {"", ".dll", ".so", ".dylib"})
                if (const auto& digest = files.read(base::pathText(fs::path(base::pathOf(path)).replace_extension(ending))).digest; digest != "absent")
                    common.emplace_back("extension " + package + ":" + path + ending, digest);
        }
        const auto rest = commonValues(manifest, memory->fonts, sources);
        common.insert(common.end(), rest.begin(), rest.end());
    }
};

class Reusing final : private Parts, public Observer {
public:
    Reusing(std::shared_ptr<Memory> from, const std::vector<script::Source>& loaded)
        : Parts(std::move(from), loaded), Observer(Parts::graph, *memory->store, Parts::sources, options(), memory->before, Parts::common, Parts::reading) {}

    // False when a module cannot be read; loading it then says what is wrong with it.
    bool read(const std::vector<script::Source>& loaded) {
        std::vector<Node> nodes;
        for (const auto& s : loaded) nodes.push_back(moduleNode(s.path));
        Builder builder(*memory->store, Parts::sources, options());
        if (builder.run(std::move(nodes), memory->before) || builder.firstError()) return false;
        std::map<std::string, std::pair<std::string, std::string>> facts;
        for (const auto& s : loaded) {
            const auto product = builder.product("module:" + s.path);
            const auto* bytes = std::get_if<std::shared_ptr<const Bytes>>(&product);
            if (!bytes) return false;
            facts[s.path] = {s.text, std::string((*bytes)->begin(), (*bytes)->end())};
        }
        auto linked = ModuleGraph::link(facts);
        if (auto* whole = std::get_if<ModuleGraph>(&linked)) return Parts::graph = std::move(*whole), true;
        return false;
    }
    script::BuildPlan plan() const { return planOf(Parts::graph); }

    void finished(script::Modules&) override {
        for (const auto& note : notes) memory->before[note.id] = {note.outcome.key, note.outcome.inputs};
        if (memory->slow) memory->slow(whatIsSlow());
    }

private:
    std::vector<std::string> whatIsSlow() const {
        struct Group { double ms = 0; std::vector<std::string> keys; };
        std::map<std::string, Group> groups;  // By the reason.
        for (const auto& note : notes) {
            if (!note.outcome.always) continue;
            auto& group = groups[note.outcome.reason];
            group.ms += note.outcome.milliseconds;
            group.keys.push_back(note.id.substr(note.id.find(':') + 1));
        }
        std::vector<std::string> lines;
        for (const auto& [reason, group] : groups) {
            if (group.ms < 200) continue;
            char seconds[32];
            std::snprintf(seconds, sizeof seconds, "%.1f s", group.ms / 1000);
            const auto more = group.keys.size() - 1;
            lines.push_back(group.keys[0] + (more ? " and " + std::to_string(more) + " more static assets take " : " takes ") + seconds + " at every start instead of coming from the cache: " + reason);
        }
        return lines;
    }
    static Options options() { return {runtime::platformName(), BuildOptions{}.quality, 0, nullptr}; }
    // The game reads through its own files, so what it looks for under a short name is looked up here again.
    std::string readFiles(Context& into, const std::vector<std::string>& files) override {
        for (const auto& file : files) {
            const auto found = importers::findFile(memory->importers, [&](std::string_view path) { return into.read(std::string(path)); }, file);
            if (std::holds_alternative<Error>(found)) return "it reads " + file + ", which was not found";
        }
        return {};
    }
};
}  // namespace

Result<std::shared_ptr<script::LoadWatch>> reuseGenerators(const runtime::ProjectManifest& manifest, std::string fonts, SlowContent slow) {
    auto store = Store::open(cacheOf(manifest, {}));
    if (auto* error = std::get_if<Error>(&store)) return *error;
    const auto memory = std::shared_ptr<Memory>(new Memory{manifest, std::move(fonts), std::get<0>(std::move(store)), importers::standard(), {std::size_t(runtime::resourceLimits(manifest.limits, {}).bytes)}, std::move(slow)});
    return script::watchLoads([memory](const std::vector<script::Source>& loaded) -> std::optional<script::Loading> {
        auto observer = std::make_unique<Reusing>(memory, loaded);
        if (!observer->read(loaded)) return {};
        auto plan = observer->plan();
        return script::Loading{std::move(plan), std::move(observer)};
    });
}
}
