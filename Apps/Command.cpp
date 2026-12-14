#include "Window.hpp"
#include "Checks.hpp"
#include "Audio/Mixer.hpp"
#include "Tools/AssetManifest.hpp"
#include "Studio/Session.hpp"
#include "Studio/Feedback.hpp"
#include "Studio/Inbox.hpp"
#include "Observation.hpp"
#include "Engine/Replay.hpp"
#include "Engine/Document.hpp"
#include "Engine/AssetPath.hpp"
#include "Engine/Formats.hpp"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <charconv>
#include <chrono>
#include <iostream>

namespace haniya {
std::filesystem::path edit(const std::filesystem::path& file, const char* screenshot, const char* selection,
          std::string_view tool = "move", const char* proposal = nullptr, std::string_view mode = {}, int demoTick = -1);
}

namespace {
using namespace haniya;
using Json = nlohmann::json;

Json describe() {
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
        {"display",{{"desktop",{"edit"}},{"hiddenGraphics",{"capture","profile","pick","observe","editor-shot","feedback"}},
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

int integer(std::string_view text, int limit) {
    int value = 0;
    auto end = text.data() + text.size();
    auto result = std::from_chars(text.data(), end, value);
    if (result.ec != std::errc{} || result.ptr != end || value < 0 || value >= limit)
        throw std::invalid_argument("expected integer in [0," + std::to_string(limit) + ")");
    return value;
}

Json benchmark(Simulation& sim, int ticks) {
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

Json run(int argc, char** argv) {
    SetTraceLogLevel(LOG_NONE);
    const std::string_view cmd = argc > 1 ? argv[1] : "describe";
    if (cmd == "describe" && argc <= 2) return describe();
    if ((cmd=="projects" && argc==2) || (cmd=="projects-shot" && argc==3)) {
        edit({},argc==3 ? argv[2] : nullptr,nullptr);
        return {{"ok",true}};
    }
    if (argc < 3) throw std::invalid_argument("missing scene path");
    const std::filesystem::path path(argv[2]);
    if (cmd=="inbox" && argc==3) return {{"tasks",studio::Inbox(path).list()}};
    if (cmd == "check") {
        if (argc == 4) return checkScene(path,argv[3],nullptr,false);
        if ((argc == 6 || (argc == 7 && std::string_view(argv[6]) == "--save")) &&
            std::string_view(argv[4]) == "--proposal")
            return checkScene(path,argv[3],argv[5],argc == 7);
        throw std::invalid_argument("check scene suite.json [--proposal actions.json [--save]]");
    }
    if (cmd == "init" && argc == 3) {
        const auto scene = parseScene(describe().at("scene"));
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
    if (cmd == "feedback" && (argc==4 || argc==5)) {
        studio::Session session(path);
        auto request = readDocument(argv[3]);
        request["unsaved"] = false;
        request.erase("context");
        std::optional<Simulation> sim;
        if (request.contains("replay")) {
            const auto replay = request.at("replay").get<std::string>();
            const auto tape = InputTape::load(session.scene(),
                resolveAsset(std::filesystem::canonical(std::filesystem::absolute(path).parent_path()),replay));
            const auto tick = request.value("tick",Json(tape.size()));
            if (!tick.is_number_integer() || tick<0 || tick>tape.size())
                throw std::invalid_argument("feedback tick outside replay");
            sim.emplace(session.scene());
            tape.play(*sim,tick.get<std::size_t>());
            request["context"] = {{"mode","demo"},{"tick",tick},{"replay",replay},
                                  {"metrics",sim->metrics()},{"poses",spritePoses(sim->world())}};
        } else if (request.contains("tick")) throw std::invalid_argument("feedback tick requires replay");
        const auto destination = argc==5 ? std::filesystem::absolute(argv[4]) : studio::Inbox(path).newTask();
        Window window("HaniyaEngine",true);
        RenderAssets assets(session.view(),path,RenderAssets::Usage::Game);
        auto result = studio::exportFeedback(session.scene(),sim ? sim->world() : session.view(),assets,path,destination,request);
        const auto file = (destination/"request.json").generic_u8string();
        result["requestFile"] = std::string(file.begin(),file.end());
        return result;
    }
    if (cmd=="diff" && argc==4) {
        studio::Session session(path);
        auto report = session.compareSnapshot(parseScene(readDocument(argv[3])));
        if (report.empty()) return {{"changes",Json::array()}};
        return report;
    }
    if (cmd=="edit" && argc==5 && std::string_view(argv[3])=="--before")
        return serialize(load(edit(path,nullptr,nullptr,"move",argv[4],"before")));
    if (cmd == "edit" && argc == 5 && std::string_view(argv[3]) == "--review")
        return serialize(load(edit(path,nullptr,nullptr,"move",argv[4])));
    if (cmd == "edit" && argc == 4 && (std::string_view(argv[3])=="--simple" || std::string_view(argv[3])=="--pro"))
        return serialize(load(edit(path,nullptr,nullptr,"move",nullptr,argv[3]+2)));
    if (cmd == "edit" && argc == 3) return serialize(load(edit(path,nullptr,nullptr)));
    if ((cmd == "editor-shot" || cmd == "studio") && argc >= 4 && argc <= 6) {
        if (argc == 6 && std::string_view(argv[4]) == "--demo")
            edit(path,argv[3],nullptr,"move",nullptr,"simple",integer(argv[5],int(InputTape::limit)+1));
        else if (argc >= 5 && (std::string_view(argv[4])=="--simple" || std::string_view(argv[4])=="--pro"))
            edit(path,argv[3],argc == 6 ? argv[5] : nullptr,"move",nullptr,argv[4]+2);
        else if (argc == 6 && std::string_view(argv[4]) == "--review") edit(path,argv[3],nullptr,"move",argv[5]);
        else if (argc == 6 && std::string_view(argv[4]) == "--before") edit(path,argv[3],nullptr,"move",argv[5],"before");
        else if (argc == 6 && std::string_view(argv[4]) == "--note") edit(path,argv[3],nullptr,"move",argv[5],"note");
        else edit(path,argv[3],argc >= 5 ? argv[4] : nullptr,argc == 6 ? argv[5] : "move");
        return {{"image",argv[3]}};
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
        requested = integer(argv[argc-1], int(InputTape::limit)+1);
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
    if (cmd == "bench" && argc == 4) return benchmark(sim, integer(argv[3], 36001));
    if (cmd == "profile" && (argc == 4 || argc == 5)) {
        const int frames = integer(argv[3], 1001);
        if (!frames) throw std::invalid_argument("profile expects 1..1000 frames");
        Window window("Profile", true);
        return profile(sim,path,frames);
    }
    if (cmd == "simulate" && argc == 4) {
        Json contacts = Json::array();
        const auto& entities = sim.world().entities;
        for (const auto& hit : sim.contacts())
            contacts.push_back({{"mover", entities[hit.mover].id},
                                {"obstacle", entities[hit.obstacle].id}, {"normal", hit.normal}});
        return {{"ticks", sim.ticks()}, {"scene", serialize(sim.world())}, {"contacts", contacts},
                {"game",gameState(sim)}, {"poses",spritePoses(sim.world())}, {"metrics",sim.metrics()}};
    }
    if (cmd == "observe" && argc <= 5) {
        Window window("Observe", true);
        RenderAssets assets(sim.world(),path,RenderAssets::Usage::IdMask);
        return observe(sim, assets, argc >= 4 && std::string_view(argv[3]) != "-" ? argv[3] : nullptr);
    }
    if (cmd == "capture" && (argc == 4 || argc == 5)) {
        Window window("Capture", true);
        RenderAssets assets(sim.world(),path,RenderAssets::Usage::Game);
        capture(sim, assets, argv[3]);
        return {{"image", argv[3]}, {"ticks", sim.ticks()}, {"revision", sim.world().revision},
                {"game",gameState(sim)}, {"poses",spritePoses(sim.world())}, {"metrics",sim.metrics()}};
    }
    if (cmd == "pick" && (argc == 5 || argc == 6)) {
        const int x = integer(argv[3], width), y = integer(argv[4], height);
        Window window("Pick", true);
        RenderAssets assets(sim.world(),path,RenderAssets::Usage::IdMask);
        auto id = pixelId(sim, assets, x, y);
        return {{"id", id.empty() ? Json(nullptr) : Json(id)}, {"ticks", sim.ticks()},
                {"revision", sim.world().revision}};
    }
    throw std::invalid_argument("unknown command or wrong argument count");
}
}

int main(int argc, char** argv) try {
    auto result = run(argc,argv);
    const bool failed = argc > 1 && std::string_view(argv[1])=="check" && !result.at("passed").get<bool>();
    Json response = {{"ok",!failed},{"result",std::move(result)}};
    if (failed) response["error"] = "scene checks failed";
    std::cout << response.dump() << '\n';
    return failed ? 2 : 0;
} catch (const std::exception& error) {
    std::cout << Json{{"ok", false}, {"error", error.what()}, {"help", "haniya describe"}}
        .dump(-1, ' ', false, Json::error_handler_t::replace) << '\n';
    return 1;
}
