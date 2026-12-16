#include "Checks.hpp"
#include "Engine/Document.hpp"
#include "Studio/Session.hpp"
#include "Tools/AssetManifest.hpp"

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
        {"graphics","Only pixels requires graphics readback. Counts exclude HUD."},
        {"example",Json::parse(R"({"version":1,"cases":[{"name":"walk","replay":[{"ticks":60,"right":1,"forward":0}],"checks":[{"tick":60,"id":"player","property":"position","equals":[360,80,0],"tolerance":0.001}]}]})")}
    };
}

Json checkScene(const std::filesystem::path& sceneFile, const std::filesystem::path& suiteFile,
                const char* proposal, bool save, const CoverageReader& coverage) {
    if (save && !proposal) throw std::invalid_argument("--save requires --proposal");
    studio::Session session(sceneFile);
    Json review;
    if (proposal) review = session.rehearse(readDocument(proposal));
    if (!session.dirty()) inspectAssets(session.scene(),sceneFile);
    auto report = evaluate(session.scene(),suiteFile,coverage);
    const bool publish = save && session.dirty() && report.at("passed").get<bool>();
    report["revision"] = session.scene().revision;
    report["saved"] = publish;
    if (proposal) report["proposal"] = std::move(review);
    if (publish) session.save();
    return report;
}
}
