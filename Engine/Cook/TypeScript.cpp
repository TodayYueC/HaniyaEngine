#include <haniya/cook/TypeScript.hpp>
#include "Compilers.hpp"
#include "Files.hpp"
#include "Packages.hpp"
#include <haniya/base/Paths.hpp>
#include <haniya/base/Sha256.hpp>
#include <haniya/runtime/Session.hpp>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <fstream>
#include <future>

namespace haniya::cook {
namespace fs = std::filesystem;
namespace {
using Json = nlohmann::json;
using packages::Files;
#ifdef _WIN32
constexpr const char *compilerName = "tsc.exe", *esbuildName = "esbuild.exe";
#else
constexpr const char *compilerName = "tsc", *esbuildName = "esbuild";
#endif
constexpr const char* madeFrom = "x_haniya_source";  // In a source map: the digest of what the module was made of.

std::string textOf(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    std::string text{std::istreambuf_iterator<char>(in), {}};
    std::erase(text, '\r');  // Git may write other ends of lines.
    return text;
}
Status put(const fs::path& file, const std::string& text) {
    std::error_code ec;
    fs::create_directories(file.parent_path(), ec);
    std::ofstream out(file, std::ios::binary);
    out << text;
    return out.flush() ? Status{} : Error{ErrorCode::MissingInput, shown(file), "cannot be written"};
}
Error wrong(std::string text) { return {ErrorCode::InvalidValue, {}, std::move(text)}; }

struct Places {
    fs::path root, source, modules;
    std::string prefix;  // The folder of the modules in the project, as "dist".
};
Result<Places> placesOf(const fs::path& project) {
    auto loaded = runtime::loadProject(project);
    if (auto* error = std::get_if<Error>(&loaded)) return *error;
    const auto& manifest = std::get<0>(loaded);
    std::error_code ec;
    const auto root = fs::absolute(manifest.root, ec);
    return Places{root, root / "src", root / base::pathOf(manifest.modulesDir), manifest.modulesDir};
}
// Relative to the folder, in order.
std::vector<std::string> below(const fs::path& folder, std::string_view ending) {
    std::vector<std::string> out;
    std::error_code ec;
    for (fs::recursive_directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec))
        if (auto name = base::pathText(it->path().lexically_relative(folder)); name.ends_with(ending) && it->is_regular_file(ec)) out.push_back(std::move(name));
    std::sort(out.begin(), out.end());
    return out;
}
std::vector<std::string> sourcesOf(const Places& places) {
    auto all = below(places.source, ".ts");
    std::erase_if(all, [](const auto& name) { return name.ends_with(".d.ts"); });
    return all;
}
std::string bare(const std::string& name, std::size_t ending) { return name.substr(0, name.size() - ending); }
std::string digestOf(const fs::path& source, const std::string& installed) { return base::sha256(textOf(source) + '\0' + installed); }
std::string installedIn(const fs::path& root) { return textOf(root / "node_modules" / ".package-lock.json"); }

// "src/main.ts(12,5): error TS1: ..." of the compiler, with the place as everywhere else in the engine.
std::string typeErrors(const std::string& said, const fs::path& root) {
    std::string out;
    for (std::size_t at = 0; at < said.size();) {
        const auto end = std::min(said.find('\n', at), said.size());
        auto line = said.substr(at, end - at);
        at = end + 1;
        const auto close = line.find("): error ");
        const auto open = close == line.npos ? close : line.rfind('(', close);
        if (open != line.npos) {
            auto place = line.substr(open + 1, close - open - 1);
            std::replace(place.begin(), place.end(), ',', ':');
            auto file = base::pathOf(line.substr(0, open));
            if (file.is_absolute()) file = file.lexically_relative(root);
            line = base::pathText(file) + ":" + place + ": " + line.substr(close + 9);
        }
        if (!line.empty()) out += (out.empty() ? "" : "\n") + line;
    }
    return out;
}
// "X [ERROR] what\n\n    main.ts:12:5:\n" of esbuild, which runs in src/ and counts columns from 0.
std::string syntaxErrors(const std::string& said) {
    std::string out;
    const std::string_view mark = "[ERROR] ";
    for (auto at = said.find(mark); at != said.npos; at = said.find(mark, at + 1)) {
        const auto end = std::min(said.find('\n', at), said.size());
        const auto what = said.substr(at + mark.size(), end - at - mark.size());
        const auto from = said.find_first_not_of(" \n", end), to = said.find(":\n", end);
        if (from == said.npos || to == said.npos || to < from) continue;
        auto place = said.substr(from, to - from);
        const auto colon = place.rfind(':');
        if (colon == place.npos || place.find('\n') != place.npos) continue;
        place = place.substr(0, colon + 1) + std::to_string(std::atoi(place.c_str() + colon + 1) + 1);
        out += (out.empty() ? "src/" : "\nsrc/") + place + ": " + what;
    }
    return out.empty() ? said : out;
}

class Making {
public:
    Making(Places places, const ScriptJob& job) : places_(std::move(places)), job_(job) {}

    Result<ScriptsMade> run() {
        sources_ = sourcesOf(places_);
        if (sources_.empty()) return Error{ErrorCode::MissingInput, shown(places_.source), "has no .ts files"};
        for (const char* name : {compilerName, esbuildName})
            if (std::error_code ec; !fs::is_regular_file(job_.tools / name, ec)) return Error{ErrorCode::MissingInput, shown(job_.tools / name), "is missing; it belongs beside the haniya program"};
        std::atomic<bool> enough = false;
        std::future<Result<std::string>> types;
        if (job_.types) {
            auto declared = job_.declarations.empty() ? runtime::Session::dumpDts(places_.root) : Result<std::string>(job_.declarations);
            if (auto* error = std::get_if<Error>(&declared)) return *error;
            if (auto error = declare(std::get<0>(declared))) return *error;
            types = std::async(std::launch::async, [&] { return check(enough); });
        }
        struct Ending {  // Before the thread's future waits for it.
            std::atomic<bool>& enough;
            ~Ending() { enough = true; }
        } ending{enough};
        if (auto error = transpile()) return stopped() ? Result<ScriptsMade>(quiet()) : *error;
        if (auto error = link()) return stopped() ? Result<ScriptsMade>(quiet()) : *error;
        if (stopped()) return quiet();
        if (job_.written && !job_.check) {
            if (auto error = write()) return *error;
            job_.written();
        }
        if (types.valid()) {
            auto found = types.get();
            made_.notes.insert(made_.notes.end(), typeNotes_.begin(), typeNotes_.end());
            if (stopped()) return quiet();
            if (auto* error = std::get_if<Error>(&found)) return *error;
            if (auto& mistakes = std::get<0>(found); !mistakes.empty()) {
                for (const auto& note : typeNotes_) mistakes += "\n" + note;
                return wrong(std::move(mistakes));
            }
        }
        if (job_.check) {
            if (auto error = compare()) return *error;
        } else if (!job_.written) {
            if (auto error = write()) return *error;
        }
        made_.modules = std::size_t(std::ranges::count_if(files_, [](const auto& f) { return f.first.ends_with(".js"); }));
        return std::move(made_);
    }

private:
    bool stopped() const { return job_.stop && job_.stop->load(); }
    ScriptsMade quiet() const {
        ScriptsMade out;
        out.stopped = true;
        return out;
    }

    // For the compiler, and for editors through the tsconfig.json of the project.
    Status declare(const std::string& text) {
        const auto file = kept_ / "engine.d.ts";
        return textOf(file) == text ? Status{} : put(file, text);
    }
    // What is wrong, or nothing.
    Result<std::string> check(const std::atomic<bool>& enough) {
        Json options{{"target", "ES2022"}, {"module", "ESNext"}, {"moduleResolution", "bundler"}, {"strict", true}, {"skipLibCheck", false}, {"noEmit", true}, {"types", Json::array()},
                     {"paths", {{"@haniya/engine", {shown(kept_ / "engine.d.ts")}}}}};
        if (!job_.check) options["incremental"] = true, options["tsBuildInfoFile"] = shown(kept_ / "types.json");
        const auto config = kept_ / "tsconfig.json";
        if (auto error = put(config, Json{{"compilerOptions", options}, {"include", {shown(places_.source) + "/**/*.ts"}}}.dump())) return *error;
        Command command{job_.tools / compilerName, {"-p", shown(config), "--pretty", "false"}, places_.root};
        command.stop = [&] { return enough || stopped(); };
        // What it kept for the next time may be half written.
        const auto forget = [&] { std::error_code ec; fs::remove(kept_ / "types.json", ec); };
        auto ran = cook::run({"the TypeScript compiler", "error TS", logs_ / "tsc.log", forget}, command, typeNotes_);
        if (auto* error = std::get_if<Error>(&ran)) return *error;
        const auto& [code, said, ended] = std::get<0>(ran);
        return !code || ended ? std::string{} : typeErrors(said, places_.root);
    }
    Result<Ran> esbuild(const Command& command) { return cook::run({"esbuild", "[ERROR] ", logs_ / "esbuild.log"}, command, made_.notes); }

    Status transpile() {
        const auto out = work_.path() / "dist";
        for (std::size_t at = 0; at < sources_.size();) {  // A command line holds 32767 characters on Windows.
            Command command{job_.tools / esbuildName, {"--format=esm", "--target=es2022", "--sourcemap=external", "--sources-content=false", "--outbase=.", "--outdir=" + shown(out),
                                                       "--log-limit=0", "--color=false"}, places_.source};
            for (std::size_t length = 0; at < sources_.size() && length < 20000; ++at) {
                length += sources_[at].size() + 5;
                command.arguments.push_back("./" + sources_[at]);
            }
            command.stop = [&] { return stopped(); };
            auto ran = esbuild(command);
            if (auto* error = std::get_if<Error>(&ran)) return *error;
            if (std::get<0>(ran).code) return wrong(syntaxErrors(std::get<0>(ran).output));
        }
        for (const auto& name : below(out, ".js")) files_[name] = textOf(out / base::pathOf(name));
        return {};
    }

    // Packages of npm, and source maps with paths from dist/.
    Status link() {
        const auto out = work_.path() / "dist";
        const auto uses = packages::used(files_);
        if (!uses.empty()) {
            const std::string folder = packages::folder;
            for (const auto& [name, text] : files_)
                if (name.starts_with(folder + "/")) return Error{ErrorCode::Conflict, "src/" + folder, "is where packages go; use another name"};
            for (auto& [name, text] : files_) text = packages::rewritten(name, text);
            auto bundled = packages::bundle(uses, places_.root, work_.path(), [&](const std::vector<std::string>& arguments, bool& good) -> Result<std::string> {
                Command command{job_.tools / esbuildName, arguments, places_.root};
                command.stop = [&] { return stopped(); };
                auto ran = esbuild(command);
                if (auto* error = std::get_if<Error>(&ran)) return *error;
                good = std::get<0>(ran).code == 0;
                return std::get<0>(std::move(ran)).output;
            });
            if (auto* error = std::get_if<Error>(&bundled)) return *error;
            const auto& more = std::get<0>(bundled).notes;
            made_.notes.insert(made_.notes.end(), more.begin(), more.end());
            files_.merge(std::get<0>(bundled).files);
        }
        const auto installed = installedIn(places_.root);
        for (const auto& source : sources_) {
            const auto module = bare(source, 3) + ".js";
            const auto map = out / base::pathOf(module + ".map"), written = places_.modules / base::pathOf(module);
            auto text = Json::parse(textOf(map), nullptr, false);
            if (!text.is_object()) return Error{ErrorCode::Corrupt, shown(map), "is no source map"};
            text["sources"] = {base::pathText((places_.source / base::pathOf(source)).lexically_relative(written.parent_path()))};
            text[madeFrom] = digestOf(places_.source / base::pathOf(source), installed);
            files_[module + ".map"] = text.dump();
        }
        return {};
    }

    // Every file in dist/ that comes from here: also those that nothing makes any more.
    std::vector<std::string> existing() const {
        auto all = below(places_.modules, ".js");
        for (auto& map : below(places_.modules, ".js.map")) all.push_back(std::move(map));
        const auto licenses = std::string(packages::folder) + "/" + packages::licenses;
        if (std::error_code ec; fs::is_regular_file(places_.modules / licenses, ec)) all.push_back(licenses);
        return all;
    }
    Status write() {
        std::error_code ec;
        for (const auto& name : existing())
            if (!files_.contains(name)) {
                if (!fs::remove(places_.modules / base::pathOf(name), ec)) return Error{ErrorCode::MissingInput, places_.prefix + "/" + name, "is out of date and cannot be removed: " + reason(ec)};
                ++made_.changed;
            }
        for (const auto& [name, text] : files_) {
            const auto file = places_.modules / base::pathOf(name);
            if (fs::is_regular_file(file, ec) && textOf(file) == text) continue;
            if (auto error = put(file, text)) return error;
            ++made_.changed;
        }
        return {};
    }
    Status compare() const {
        std::string different;
        const auto differs = [&](const std::string& name, const char* how) { different += (different.empty() ? "" : "\n") + places_.prefix + "/" + name + " " + how; };
        for (const auto& name : existing()) if (!name.ends_with(".map") && !files_.contains(name)) differs(name, "comes from no source");
        for (const auto& [name, text] : files_) {  // Maps are not kept in repositories.
            if (name.ends_with(".map")) continue;
            const auto file = places_.modules / base::pathOf(name);
            std::error_code ec;
            if (!fs::is_regular_file(file, ec)) differs(name, "is missing");
            else if (textOf(file) != text) differs(name, "is not what its source gives");
        }
        if (different.empty()) return {};
        return wrong(different + "\nrun: haniya scripts " + shown(places_.root));
    }

    const Places places_;
    const ScriptJob& job_;
    const WorkFolder work_{"typescript"};
    const fs::path kept_ = job_.check ? work_.path() : places_.root / ".haniya";  // From one time to the next.
    const fs::path logs_ = places_.root / ".haniya";
    std::vector<std::string> sources_, typeNotes_;  // The latter while the types are checked beside the rest.
    Files files_;
    ScriptsMade made_;
};
}  // namespace

Result<ScriptsMade> makeScripts(const fs::path& project, const ScriptJob& job) {
    auto places = placesOf(project);
    if (auto* error = std::get_if<Error>(&places)) return *error;
    return Making(std::get<0>(std::move(places)), job).run();
}

ScriptState scriptState(const fs::path& project) {
    const auto found = placesOf(project);
    const auto* places = std::get_if<Places>(&found);
    if (!places) return ScriptState::None;  // Whoever opens the project says why it cannot be read.
    const auto sources = sourcesOf(*places);
    if (sources.empty()) return ScriptState::None;
    if (below(places->modules, ".js").empty()) return ScriptState::Missing;
    Files made;  // The digests by the names of the sources.
    for (const auto& map : below(places->modules, ".js.map")) {
        const auto text = Json::parse(textOf(places->modules / base::pathOf(map)), nullptr, false);
        if (text.is_object() && text.contains(madeFrom)) made[bare(map, 7) + ".ts"] = text.value(madeFrom, "");
    }
    if (made.empty()) return ScriptState::Foreign;
    const auto installed = installedIn(places->root);
    for (const auto& source : sources) {
        const auto it = made.find(source);
        if (it == made.end() || it->second != digestOf(places->source / base::pathOf(source), installed)) return ScriptState::Stale;
        made.erase(it);
        if (std::error_code ec; !fs::is_regular_file(places->modules / base::pathOf(bare(source, 3) + ".js"), ec)) return ScriptState::Stale;
    }
    return made.empty() ? ScriptState::Current : ScriptState::Stale;
}
}
