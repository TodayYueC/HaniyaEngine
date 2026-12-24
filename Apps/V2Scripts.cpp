// haniya scripts, and what other commands do so that nobody looks at a game of yesterday.
#include "V2Arguments.hpp"
#include "V2Command.hpp"
#include "V2Host.hpp"
#include <haniya/base/Paths.hpp>
#include <haniya/cook/TypeScript.hpp>

namespace haniya {
using Json = nlohmann::json;
namespace {
cook::ScriptsMade make(const std::string& project, cook::ScriptJob job) {
    job.tools = v2host::executableDirectory() / "typescript";
    auto made = cook::makeScripts(base::pathOf(project), job);
    if (const auto* error = std::get_if<base::Error>(&made); error && error->path.empty()) throw std::runtime_error(error->message);  // It names the places itself.
    auto out = v2host::require(std::move(made));
    if (out.stopped) throw std::runtime_error("stopped");
    return out;
}
}  // namespace

Json scriptsCommand(int argc, char** argv) {
    const auto usage = usageOf("scripts");
    const auto args = parse(argc, argv, usage, {}, {"--check"});
    if (args.positional.size() != 1) throw std::invalid_argument(usage);
    cook::ScriptJob job;
    job.check = args.options.contains("--check");
    const auto made = make(args.positional[0], job);
    return {{"modules", made.modules}, {"changed", made.changed}, {"notes", made.notes}};
}

Json freshScripts(const std::string& project, bool types, const std::atomic<bool>* stop) {
    using State = cook::ScriptState;
    const auto state = cook::scriptState(base::pathOf(project));
    if (state == State::None) return {};
    if (state == State::Foreign) {
        // A repository without the source maps, or another tool that writes dist/: nothing is overwritten here.
        cook::ScriptJob job{v2host::executableDirectory() / "typescript"};
        job.check = true, job.types = false, job.stop = stop;
        const auto same = cook::makeScripts(base::pathOf(project), job);
        const auto* error = std::get_if<base::Error>(&same);
        if (error) return {{"outOfDate", (error->path.empty() ? "" : error->path + ": ") + error->message}, {"used", "dist/ as it is"}};
        if (!types) return {};  // Otherwise the source maps are all that is new.
    }
    // Code that is current may still have types that are wrong: a preview runs it before it checks them.
    if (state == State::Current && !types) return {};
    cook::ScriptJob job;
    job.types = types;
    job.stop = stop;
    const auto made = make(project, job);
    if (!made.changed && made.notes.empty()) return {};
    Json out{{"changed", made.changed}, {"notes", made.notes}};
    if (!types) out["types"] = "not checked; haniya scripts does that";
    return out;
}
}
