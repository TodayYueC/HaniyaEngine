#include "Command.hpp"
#include "ViewportSize.hpp"
#include "Checks.hpp"
#include "Audio/Mixer.hpp"
#include "Tools/AssetManifest.hpp"
#include "Studio/Session.hpp"
#include "Studio/Inbox.hpp"
#include "Engine/Document.hpp"
#include "Engine/Formats.hpp"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <charconv>
#include <chrono>
#include <iostream>

namespace haniya {
using Json = nlohmann::json;

static Json describe(const DesktopCommands* desktop) {
    return {
        {"version", 1}, {"viewport", {width, height}}, {"tickHz", 60},
        {"commands", {"init scene", "inspect scene", "assets scene", "world scene", "preview scene patch", "apply scene patch",
                      "simulate scene replay", "overlaps scene", "capture scene image.png [replay]",
                      "observe scene [mask.png|-] [replay]", "profile scene frames [replay]", "mix scene output.wav replay",
                      "pick scene x y [replay]", "bind scene replay output.json", "bench scene ticks", "edit scene [--simple|--pro]",
                      "editor-shot scene screenshot.png [--simple|--pro] [selectedId]",
                      "editor-shot scene screenshot.png --demo tick",
                      "editor-shot scene screenshot.png selectedId [move|size|rotate]",
                      "session scene actions.json [--save]", "edit scene --review actions.json",
                      "feedback scene note.json [new-directory]", "inbox scene",
                      "editor-shot scene screenshot.png --note note.json",
                      "diff scene before.scene.json", "edit scene --before before.scene.json",
                      "editor-shot scene screenshot.png --before before.scene.json",
                      "check scene suite.json [--proposal actions.json [--save]]",
                      "editor-shot scene screenshot.png --review actions.json"}},
        {"checks",checkHelp()},
        {"session",{{"window",false},{"writes","only with --save; one revision"},
                    {"actions",{"select: id","create: kind","duplicate","delete","set: changes","camera: changes",
                                "reparent: parent or null","inspect","undo","redo"}},
                    {"example",Json::parse(R"({"revision":0,"actions":[{"op":"select","id":"player"},{"op":"duplicate"},{"op":"inspect"}]})")}}},
        {"feedback",{{"note",Json::parse(R"({"text":"Adjust the roof","polygon":[[389,90],[482,90],[482,142],[389,142]]})")},
                     {"reply","Write proposal.json beside request.json. Never edit the source scene without explicit permission."}}},
        {"display",{{"graphicsAvailable",bool(desktop && desktop->render)},{"editorAvailable",bool(desktop && desktop->editor)},
                    {"desktop",{"edit","projects"}},
                    {"hiddenGraphics",{"capture","profile","pick","observe","editor-shot","studio","feedback","projects-shot"}},
                    {"check","no window unless a pixels assertion is requested"},
                    {"noWindow",{"session","inbox","diff","preview","apply","inspect","simulate","world","assets","mix","overlaps","bench","bind","init"}}}},
        {"export", {{"build","python Tools/Export.py build scene.json game.zip [--replay route.json]"},
                    {"verify","python Tools/Export.py verify game.zip"}}},
        {"playback","Append --tick N to simulate, observe, capture, profile or pick with a replay to stop at tick N. Tick 0 is the initial scene."},
        {"observation", "GPU scene IDs before HUD. Bounds [left,top,width,height], sample [x,y]. Black is background. '-' skips mask export."},
        {"kinds", {"box", "sphere", "rect", "disc"}},
        {"texture", "rect only: scene-relative path like Art/hero.png; null removes. Color multiplies texture. Alpha zero is click-through."},
        {"formats", {{"images",imageFormats},{"models",modelFormats},{"audio",audioFormats}}},
        {"animation", "Optional image grid: columns, rows, idle, optional move and faceMotion. Clips use zero-based first, count and ticks per frame. GIF uses its first frame. simulate returns poses."},
        {"model", "box only: relative static mesh, e.g. Models/tree.glb. Fitted to size. Null restores the primitive."},
        {"trigger", "none, collect, finish or hazard. Stationary non-blocking zones test the player center. Collect all before finish; hazard loses. simulate returns game.events."},
        {"parent", "Optional same-dimension entity ID; null detaches. inspect returns local positions, world and simulate return flattened positions."},
        {"body", "Optional none (default), static or kinematic. Separate 2D/3D swept boxes; static blocks kinematic. simulate returns contacts for the last tick."},
        {"rotation", "Optional local degrees [X,Y,Z] applied in that order. 2D only accepts [0,0,Z], positive clockwise."},
        {"coordinates", "3D: Y up; 2D: pixel center from top left; size: full extents; velocity: units/s"},
        {"scene", Json::parse(R"({"version":1,"revision":0,"entities":[{"id":"player","kind":"disc","position":[120,80,0],"size":[24,24,1],"color":"#67D9CE"}]})")},
        {"patch", Json::parse(R"({"revision":0,"ops":[{"op":"set","id":"player","changes":{"velocity":[50,0,0]}}]})")},
        {"operations", {"add: entity", "remove: id", "set: id, changes", "camera: changes", "script: path or null","audio: changes"}},
        {"audio","collect, finish and hazard cues: WAV/MP3/Vorbis/FLAC, mono or stereo, gain [0,1], pan [-1,1]. null removes a cue."},
        {"script", "Scene-relative .lua returning function(tick,dt,right,forward,collected). API: position(id), velocity(id,x,y,z), tint(id,r,g,b), metric(name,value), math. Optional return right,forward."},
        {"camera",cameraJson(CameraRig{})},
        {"cameraHelp","perspective fov 1..175 degrees, orthographic span 0.001..1000000 vertical units. With follow set, position and target are offsets from a 3D entity."},
        {"replay", Json::parse(R"([{"ticks":60,"right":1,"forward":0}])")},
        {"input", "axes [-1,1] control entity 'player'; maximum 36000 ticks"}
    };
}

int commandInteger(std::string_view text, int limit) {
    int value = 0;
    auto end = text.data() + text.size();
    auto result = std::from_chars(text.data(), end, value);
    if (result.ec != std::errc{} || result.ptr != end || value < 0 || value >= limit)
        throw std::invalid_argument("expected integer in [0," + std::to_string(limit) + ")");
    return value;
}

static Json benchmark(Simulation& sim, int ticks) {
    using Clock = std::chrono::steady_clock;
    if (!ticks) throw std::invalid_argument("ticks must be positive");
    std::vector<double> samples;
    samples.reserve(ticks);
    for (int i = 0; i < ticks; ++i) {
        const auto start = Clock::now();
        sim.step();
        samples.push_back(std::chrono::duration<double, std::micro>(Clock::now() - start).count());
    }
    std::sort(samples.begin(), samples.end());
    return {{"ticks", ticks}, {"entities", sim.world().entities.size()},
            {"simulation_us_p50", samples[ticks / 2]}, {"simulation_us_p95", samples[ticks * 95 / 100]}};
}

Json gameState(const Simulation& sim) {
    const auto& goals = sim.objectives();
    Json events = Json::array();
    for (const auto& event : goals.events()) {
        auto type = event.trigger == Trigger::Collect ? "collect" :
                    event.trigger == Trigger::Finish ? "finish" : "hazard";
        events.push_back({{"tick",event.tick}, {"type",type}, {"id",sim.world().entities[event.entity].id}});
    }
    auto state = goals.outcome() == Outcome::Won ? "won" :
                 goals.outcome() == Outcome::Lost ? "lost" : "playing";
    return {{"active",goals.active()}, {"state",state}, {"collected",goals.collected()},
            {"required",goals.required()}, {"events",std::move(events)}};
}

static Json run(int argc, char** argv, const DesktopCommands* desktop) {
    const std::string_view cmd = argc > 1 ? argv[1] : "describe";
    if (cmd == "describe" && argc <= 2) {
        auto capabilities = describe(desktop);
        capabilities["display"]["moduleObservation"] = bool(desktop && desktop->module);
        capabilities["display"]["v2Observation"] = bool(desktop && desktop->v2);
        if (desktop && desktop->module) capabilities["commands"].push_back("module project request.json");
        if (desktop && desktop->v2) for (const char* line : {"v2 project request.json", "test project [name]", "profile project"}) capabilities["commands"].push_back(line);
        return capabilities;
    }
    if (cmd == "module") {
        if (!desktop || !desktop->module) throw std::invalid_argument("module: project observation unavailable in this build");
        return desktop->module(argc,argv);
    }
    if (desktop && desktop->v2 && desktop->isV2(argc,argv)) return desktop->v2(argc,argv);
    if (cmd == "v2" || cmd == "test") throw std::invalid_argument(std::string(cmd)+": project observation unavailable in this build");
    const bool editor = cmd=="edit" || cmd=="editor-shot" || cmd=="studio" || cmd=="feedback" ||
                        cmd=="projects" || cmd=="projects-shot";
    const bool render = cmd=="profile" || cmd=="capture" || cmd=="observe" || cmd=="pick";
    if ((editor && (!desktop || !desktop->editor)) || (render && (!desktop || !desktop->render)))
        throw std::invalid_argument(std::string(cmd)+": graphics service unavailable in this build");
    if (editor) return desktop->editor(argc,argv);
    if (argc < 3) throw std::invalid_argument("missing scene path");
    const std::filesystem::path path(argv[2]);
    if (cmd=="inbox" && argc==3) return {{"tasks",studio::Inbox(path).list()}};
    if (cmd == "check") {
        const auto coverage = desktop ? desktop->coverage : CoverageReader{};
        if (argc == 4) return checkScene(path,argv[3],nullptr,false,coverage);
        if ((argc == 6 || (argc == 7 && std::string_view(argv[6]) == "--save")) &&
            std::string_view(argv[4]) == "--proposal")
            return checkScene(path,argv[3],argv[5],argc == 7,coverage);
        throw std::invalid_argument("check scene suite.json [--proposal actions.json [--save]]");
    }
    if (cmd == "init" && argc == 3) {
        const auto scene = parseScene(describe(desktop).at("scene"));
        save(path, scene);
        return serialize(scene);
    }
    if (cmd == "session" && (argc == 4 || (argc == 5 && std::string_view(argv[4]) == "--save"))) {
        studio::Session session(path);
        auto report = session.rehearse(readDocument(argv[3]));
        const bool saveChanges = argc == 5 && session.dirty();
        if (saveChanges) session.save();
        report["saved"] = saveChanges;
        return report;
    }
    if (cmd=="diff" && argc==4) {
        studio::Session session(path);
        auto report = session.compareSnapshot(parseScene(readDocument(argv[3])));
        if (report.empty()) return {{"changes",Json::array()}};
        return report;
    }
    const bool editing = cmd == "apply" || cmd == "preview" || cmd == "inspect";
    auto scene = editing ? parseScene(readDocument(path)) : load(path);
    if (cmd == "assets" && argc == 3)
        return inspectAssets(scene,path);
    if (cmd == "inspect" && argc == 3) return serialize(scene);
    if ((cmd == "apply" || cmd == "preview") && argc == 4) {
        auto next = haniya::apply(scene, readDocument(argv[3]));
        loadScript(next,path);
        inspectAssets(next, path);
        if (cmd == "apply") save(path, next, scene.revision,serialize(scene).dump());
        return serialize(next);
    }
    if (cmd == "world" && argc == 3) return serialize(worldSpace(std::move(scene)));
    if (cmd == "overlaps" && argc == 3) {
        scene = worldSpace(std::move(scene));
        CollisionWorld collision(scene);
        Json pairs = Json::array();
        for (const auto& e : scene.entities) {
            if (e.body != Body::Kinematic) continue;
            for (auto other : collision.overlaps(e))
                pairs.push_back({{"mover", e.id}, {"obstacle", scene.entities[other].id}});
        }
        return {{"revision", scene.revision}, {"overlaps", pairs}};
    }
    if (cmd == "bind" && argc == 5) {
        auto tape = InputTape::load(scene,argv[3]);
        tape.save(scene,argv[4]);
        return {{"recording",argv[4]}, {"ticks",tape.size()}, {"revision",scene.revision}};
    }
    std::optional<std::size_t> requested;
    if (argc >= 5 && std::string_view(argv[argc-2]) == "--tick") {
        requested = commandInteger(argv[argc-1], int(InputTape::limit)+1);
        argc -= 2;
    }
    const bool hasReplay = (cmd == "simulate" && argc == 4) ||
        ((cmd == "profile" || cmd == "observe" || cmd == "capture" || cmd == "mix") && argc == 5) ||
        (cmd == "pick" && argc == 6);
    if (requested && !hasReplay) throw std::invalid_argument("--tick requires a replay");
    InputTape tape;
    if (hasReplay) tape = InputTape::load(scene, argv[argc-1]);
    if (requested && *requested > tape.size()) throw std::invalid_argument("tick past replay end");
    Simulation sim(std::move(scene));
    if (hasReplay) tape.play(sim, requested.value_or(tape.size()));
    if (cmd == "mix" && argc == 5) {
        SoundBank bank(sim.world(),path);
        auto report = mixToWave(bank,sim.objectives().events(),sim.ticks(),argv[3]);
        report["ticks"] = sim.ticks();
        report["game"] = gameState(sim);
        return report;
    }
    if (cmd == "bench" && argc == 4) return benchmark(sim, commandInteger(argv[3], 36001));
    if (render) return desktop->render(argc,argv,sim);
    if (cmd == "simulate" && argc == 4) {
        Json contacts = Json::array();
        const auto& entities = sim.world().entities;
        for (const auto& hit : sim.contacts())
            contacts.push_back({{"mover", entities[hit.mover].id},
                                {"obstacle", entities[hit.obstacle].id}, {"normal", hit.normal}});
        return {{"ticks", sim.ticks()}, {"scene", serialize(sim.world())}, {"contacts", contacts},
                {"game",gameState(sim)}, {"poses",spritePoses(sim.world())}, {"metrics",sim.metrics()}};
    }
    throw std::invalid_argument("unknown command or wrong argument count");
}

int commandMain(int argc, char** argv, const DesktopCommands* desktop) try {
    auto result = run(argc,argv,desktop);
    const std::string_view command = argc > 1 ? argv[1] : "";
    const bool tests = command == "test";
    const bool built = command == "build";
    const bool failed = (built && !result.value("ok", true)) || (command == "check" && !result.at("passed").get<bool>()) || (tests && result.at("failed").get<int>());
    Json response = {{"ok",!failed},{"result",std::move(result)}};
    if (failed) response["error"] = built ? "the build failed" : tests ? "tests failed" : "scene checks failed";
    std::cout << response.dump() << '\n';
    return failed ? 2 : 0;
} catch (const std::exception& error) {
    std::cout << Json{{"ok", false}, {"error", error.what()}, {"help", "haniya describe"}}
        .dump(-1, ' ', false, Json::error_handler_t::replace) << '\n';
    return 1;
}
}
