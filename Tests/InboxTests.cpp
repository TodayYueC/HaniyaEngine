#include "Apps/Studio/Inbox.hpp"
#include "Engine/Document.hpp"
#include <chrono>
#include <fstream>
#include <iostream>
#include <stdexcept>

using namespace haniya;
using namespace haniya::studio;
namespace fs = std::filesystem;
using Json = nlohmann::json;
#define CHECK(expr) do { if (!(expr)) throw std::runtime_error(#expr); } while (false)

struct Project {
    fs::path root = fs::temp_directory_path() /
        ("haniya-feedback-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::path file = root / "level.json";
    Project() {
        CHECK(fs::create_directory(root));
        save(file,Scene{0,{{"lamp","box",{},{1,1,1},{},"#FF0000"}}});
    }
    ~Project() { std::error_code ignored; fs::remove_all(root,ignored); }
};

fs::path reply(Inbox& inbox, const Scene& base) {
    const auto task = inbox.newTask();
    fs::create_directories(task);
    createDocument(task/"request.json",{{"revision",base.revision},{"text","Change lamp to blue"}});
    createDocument(task/"before.scene.json",serialize(base));
    auto proposal = Json::parse(R"({"actions":[{"op":"select","id":"lamp"},
                               {"op":"set","changes":{"color":"#0000FF"}}]})");
    proposal["revision"] = base.revision;
    createDocument(task/"proposal.json",proposal);
    return task;
}

int main() try {
    Project p;
    Session editor(p.file);
    Inbox inbox(p.file);
    CHECK(inbox.poll(editor).empty() && inbox.poll(editor).empty());
    const auto first = reply(inbox,editor.scene());
    CHECK(inbox.poll(editor).empty());
    auto proposal = inbox.poll(editor);
    CHECK(proposal.at("changes").size()==1 && inbox.pending()==first);
    CHECK(editor.selection()->color=="#0000FF" && load(p.file).entities[0].color=="#FF0000");
    editor.undo();
    inbox.decide(false);
    CHECK(readDocument(first/"decision.json").at("status")=="rejected");
    CHECK(!editor.dirty() && inbox.poll(editor).empty());

    // External tools often rewrite JSON without incrementing the revision.
    editor.change({{"size",{2,2,2}}});
    auto direct = serialize(load(p.file));
    direct["entities"][0]["color"] = "#ABCDEF";
    std::ofstream(p.file) << direct.dump();
    bool protectedLocal=false;
    try { editor.save(); } catch (const std::runtime_error&) { protectedLocal=true; }
    CHECK(protectedLocal && editor.dirty());
    CHECK(inbox.poll(editor).empty());
    const auto disk = inbox.poll(editor);
    CHECK(disk.at("external")==true && disk.at("hadLocal")==true);
    CHECK(editor.scene().entities[0].color=="#ABCDEF" && !editor.dirty());
    CHECK(editor.previousView().entities[0].size[0]==2);
    editor.undo();
    CHECK(editor.dirty() && editor.selection()->size[0]==2);
    CHECK(load(p.file).entities[0].color=="#ABCDEF");

    // Feedback may have been captured before the author saved the local work.
    const auto second = reply(inbox,editor.scene());
    inbox.poll(editor);
    CHECK(!inbox.poll(editor).empty() && inbox.pending()==second);
    CHECK(editor.selection()->size[0]==2 && editor.selection()->color=="#0000FF");
    inbox.decide(true);
    CHECK(load(p.file).entities[0].color=="#ABCDEF");
    editor.save();
    CHECK(load(p.file).revision==1 && load(p.file).entities[0].color=="#0000FF");
    CHECK(inbox.poll(editor).empty() && inbox.poll(editor).empty());

    auto stale = editor.scene();
    stale.entities[0].color = "#FACE00";
    reply(inbox,stale);
    inbox.poll(editor);
    bool conflict=false;
    try { inbox.poll(editor); } catch (const std::invalid_argument&) { conflict=true; }
    CHECK(conflict && !editor.dirty());
    CHECK(editor.selection()->color=="#0000FF");
    const auto texture = p.root/"material.png";
    std::ofstream(texture) << "initial";
    auto visual = editor.scene();
    visual.entities.front().texture="material.png";
    inbox.trackAssets(visual);
    int reloads=0;
    editor.prepareAssets = [&](const Scene&){ ++reloads; };
    CHECK(inbox.poll(editor).empty());
    std::ofstream(texture) << "updated asset";
    CHECK(inbox.poll(editor).empty());
    CHECK(inbox.poll(editor).at("assetsOnly")==true && reloads==1);
    CHECK(inbox.poll(editor).empty() && !editor.dirty());
    Session reopened(p.file);
    CHECK(reopened.compareSnapshot(stale).at("external")==true);
    CHECK(!reopened.dirty());
    reopened.undo();
    CHECK(reopened.dirty() && reopened.scene().entities.front().color=="#FACE00");
    CHECK(load(p.file).entities.front().color=="#0000FF");
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
