#include "Command.hpp"
#include "Window.hpp"
#include "Observation.hpp"
#include "Studio/Feedback.hpp"
#include "Studio/Inbox.hpp"
#include "Engine/AssetPath.hpp"
#include "Engine/Document.hpp"

namespace haniya {
std::filesystem::path edit(const std::filesystem::path& file, const char* screenshot, const char* selection,
          std::string_view tool = "move", const char* proposal = nullptr, std::string_view mode = {}, int demoTick = -1);
}

namespace {
using namespace haniya;
using Json = nlohmann::json;

Json editor(int argc, char** argv) {
    const std::string_view cmd = argv[1];
    if ((cmd=="projects" && argc==2) || (cmd=="projects-shot" && argc==3)) {
        edit({},argc==3 ? argv[2] : nullptr,nullptr);
        return {{"ok",true}};
    }
    if (argc < 3) throw std::invalid_argument("missing scene path");
    const std::filesystem::path path(argv[2]);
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
    if (cmd=="edit" && argc==5 && std::string_view(argv[3])=="--before")
        return serialize(load(edit(path,nullptr,nullptr,"move",argv[4],"before")));
    if (cmd == "edit" && argc == 5 && std::string_view(argv[3]) == "--review")
        return serialize(load(edit(path,nullptr,nullptr,"move",argv[4])));
    if (cmd == "edit" && argc == 4 && (std::string_view(argv[3])=="--simple" || std::string_view(argv[3])=="--pro"))
        return serialize(load(edit(path,nullptr,nullptr,"move",nullptr,argv[3]+2)));
    if (cmd == "edit" && argc == 3) return serialize(load(edit(path,nullptr,nullptr)));
    if ((cmd == "editor-shot" || cmd == "studio") && argc >= 4 && argc <= 6) {
        if (argc == 6 && std::string_view(argv[4]) == "--demo")
            edit(path,argv[3],nullptr,"move",nullptr,"simple",commandInteger(argv[5],int(InputTape::limit)+1));
        else if (argc >= 5 && (std::string_view(argv[4])=="--simple" || std::string_view(argv[4])=="--pro"))
            edit(path,argv[3],argc == 6 ? argv[5] : nullptr,"move",nullptr,argv[4]+2);
        else if (argc == 6 && std::string_view(argv[4]) == "--review") edit(path,argv[3],nullptr,"move",argv[5]);
        else if (argc == 6 && std::string_view(argv[4]) == "--before") edit(path,argv[3],nullptr,"move",argv[5],"before");
        else if (argc == 6 && std::string_view(argv[4]) == "--note") edit(path,argv[3],nullptr,"move",argv[5],"note");
        else edit(path,argv[3],argc >= 5 ? argv[4] : nullptr,argc == 6 ? argv[5] : "move");
        return {{"image",argv[3]}};
    }
    throw std::invalid_argument("unknown command or wrong argument count");
}

Json render(int argc, char** argv, const Simulation& sim) {
    const std::string_view cmd = argv[1];
    const std::filesystem::path path(argv[2]);
    if (cmd == "profile" && (argc == 4 || argc == 5)) {
        const int frames = commandInteger(argv[3], 1001);
        if (!frames) throw std::invalid_argument("profile expects 1..1000 frames");
        Window window("Profile", true);
        return profile(sim,path,frames);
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
        const int x = commandInteger(argv[3], width), y = commandInteger(argv[4], height);
        Window window("Pick", true);
        RenderAssets assets(sim.world(),path,RenderAssets::Usage::IdMask);
        auto id = pixelId(sim, assets, x, y);
        return {{"id", id.empty() ? Json(nullptr) : Json(id)}, {"ticks", sim.ticks()},
                {"revision", sim.world().revision}};
    }
    throw std::invalid_argument("unknown command or wrong argument count");
}
}

int main(int argc, char** argv) {
    SetTraceLogLevel(LOG_NONE);
    std::optional<Window> window;
    std::optional<RenderAssets> masks;
    const DesktopCommands desktop{editor, render, [&](const Simulation& sim) {
        if (!window) {
            window.emplace("HaniyaEngine",true);
            masks.emplace(sim.world(),argv[2],RenderAssets::Usage::IdMask);
        }
        return visiblePixels(sim,*masks);
    }};
    return commandMain(argc,argv,&desktop);
}
