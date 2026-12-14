#include "Checks.hpp"
#include "Engine/Checks.hpp"
#include "Engine/Document.hpp"
#include "Observation.hpp"
#include "Studio/Session.hpp"
#include "Tools/AssetManifest.hpp"
#include "Window.hpp"

namespace haniya {
using Json = nlohmann::json;

Json checkHelp() {
    return {
        {"usage","check scene suite.json [--proposal actions.json [--save]]"},
        {"writePolicy","No writes unless --save, every check passes, and the source revision still matches."},
        {"conditions","equals (optional numeric tolerance), or inclusive min and/or max"},
        {"scene",{"state","collected","metric (key)"}},
        {"entity",{"exists","position","rotation","velocity","color","clip","flipped","frame","eventTick","pixels"}},
        {"pair",{"distance","contact (id=mover, other=obstacle)"}},
        {"graphics","Only pixels uses a hidden OpenGL context. Counts exclude HUD."},
        {"example",Json::parse(R"({"version":1,"cases":[{"name":"walk","replay":[{"ticks":60,"right":1,"forward":0}],"checks":[{"tick":60,"id":"player","property":"position","equals":[360,80,0],"tolerance":0.001}]}]})")}
    };
}

Json checkScene(const std::filesystem::path& sceneFile, const std::filesystem::path& suiteFile,
                const char* proposal, bool save) {
    if (save && !proposal) throw std::invalid_argument("--save requires --proposal");
    studio::Session session(sceneFile);
    Json review;
    if (proposal) review = session.rehearse(readDocument(proposal));
    if (!session.dirty()) inspectAssets(session.scene(),sceneFile);
    std::optional<Window> window;
    std::optional<RenderAssets> masks;
    auto report = evaluate(session.scene(),suiteFile,[&](const Simulation& simulation) {
        if (!window) {
            window.emplace("HaniyaEngine",true);
            masks.emplace(simulation.world(),sceneFile,RenderAssets::Usage::IdMask);
        }
        return visiblePixels(simulation,*masks);
    });
    const bool publish = save && session.dirty() && report.at("passed").get<bool>();
    report["revision"] = session.scene().revision;
    report["saved"] = publish;
    if (proposal) report["proposal"] = std::move(review);
    if (publish) session.save();
    return report;
}
}
