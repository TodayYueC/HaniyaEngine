// haniya edit: changes to the scene of a project without a window, and what was changed by hand so far.
#include "V2Arguments.hpp"
#include "V2Command.hpp"
#include "BakePainter.hpp"
#include "V2Host.hpp"
#include "V2Text.hpp"
#include <haniya/operations/SceneEditor.hpp>
#include <iostream>

namespace haniya {
using Json = nlohmann::json;
namespace fs = std::filesystem;

Json editCommand(int argc, char** argv) {
    const auto usage = usageOf("edit");
    const auto args = parse(argc, argv, usage, {"--scene"}, {"--dry-run"});
    if (args.positional.size() != 2) throw std::invalid_argument(usage);
    const auto& given = args.positional[1];
    const auto start = given.find_first_not_of(" \t\r\n");
    std::string text;
    if (given == "-") text.assign(std::istreambuf_iterator<char>(std::cin), {});
    else if (start != given.npos && (given[start] == '{' || given[start] == '[')) text = given;
    else text = v2host::readText(given);
    auto requests = Json::parse(text);
    if (!requests.is_array()) requests = Json::array({requests});

    (void)freshScripts(args.positional[0], false);  // Objects and their members come from the code.
    const auto scene = option(args, "--scene");
    const auto editor = v2host::require(operations::SceneEditor::open(args.positional[0], scene));
    const auto manifest = v2host::require(runtime::loadProject(args.positional[0]));
    const auto fonts = v2host::executableDirectory() / "fonts";
    V2TextBridge bridge(fonts / "NotoSans-Regular.ttf", fonts / "NotoSansSC-Regular.otf");
    Json warnings = Json::array(), results = Json::array();
    auto callbacks = editor->withFiles(bridge.callbacks(manifest));
    callbacks.scene = scene;
    callbacks.warn = [&](const std::string& what) {
        if (std::find(warnings.begin(), warnings.end(), what) == warnings.end()) warnings.push_back(what);
    };
    BakePainter painter;  // Exports hold the images that shaders draw.
    callbacks.painter = painter.painter(manifest.shadersDir);
    runtime::seeNothing(callbacks);  // Nothing is shown, and shaders may be defined all the same.
    const auto session = v2host::require(runtime::Session::open(args.positional[0], 1, std::move(callbacks)));
    // All or nothing: the first request that fails ends the command, and the files stay as they were.
    for (const auto& request : requests) results.push_back(Json::parse(v2host::require(editor->run(*session, request.dump()))));
    const bool save = editor->dirty() && !args.options.contains("--dry-run");
    if (save) if (auto error = editor->save()) v2host::fail(*error);
    Json out{{"results", std::move(results)}, {"changed", editor->dirty() || save}, {"saved", save}};
    if (!warnings.empty()) out["warnings"] = std::move(warnings);
    return out;
}
}
