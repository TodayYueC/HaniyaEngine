#include "Apps/Studio/Session.hpp"
#include "Apps/Studio/Gizmo.hpp"
#include <chrono>
#include <cmath>
#include <iostream>
#include <stdexcept>

using namespace haniya;
namespace fs = std::filesystem;
#define CHECK(expr) do { if (!(expr)) throw std::runtime_error(#expr); } while (false)

struct Folder {
    fs::path path = fs::temp_directory_path() /
        ("haniya-studio-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    Folder() { CHECK(fs::create_directory(path)); }
    ~Folder() { std::error_code ec; fs::remove_all(path,ec); }
};

void dragTests(const fs::path& file) {
    Scene scene{0,{
        {"child","box",{0,1,0},{1,1,1},{},"#FFFFFF",Body::None,"root"},
        {"root","box",{},{1,1,1},{},"#FFFFFF"},
        {"icon","rect",{120,90,0},{32,16,1},{},"#FFFFFF"}
    }};
    scene.camera.position = {0,0,5};
    scene.camera.orthographic = true;
    scene.camera.span = 5.4f;
    save(file,scene);
    studio::Session s(file);
    studio::Gizmo handles;
    s.select("root");
    CHECK(!handles.begin(s,{-5,40}));
    CHECK(handles.begin(s,{540,270}));
    for (int i = 1; i <= 50; ++i) handles.update(s,{540.f+i,314},true);
    CHECK(handles.view(s).entities[0].position == (Vec3{.5f,1,0}));
    CHECK(s.view().entities[0].position == (Vec3{0,1,0}));
    CHECK(!s.dirty());
    handles.finish(s);
    CHECK(s.dirty() && s.view().entities[1].position[0] == .5f);
    s.undo();
    CHECK(!s.canUndo() && !s.dirty());
    handles.tool = studio::Tool::Rotate;
    CHECK(handles.begin(s,{544,270}));
    handles.update(s,{540,292},true);
    CHECK(std::abs(handles.view(s).entities[1].rotation[2]-15) < .001f);
    handles.update(s,{480,334},true);
    CHECK(handles.view(s).entities[0].position == (Vec3{-1,0,0}));
    CHECK(!s.dirty());
    handles.finish(s);
    CHECK(s.selection()->rotation[2] == 90 && s.view().entities[0].position[0] == -1);
    s.select("child");
    handles.tool = studio::Tool::Move;
    CHECK(handles.begin(s,{440,270}));
    handles.update(s,{465,270},true);
    handles.finish(s);
    CHECK(s.selection()->position == (Vec3{0,.75f,0}));
    CHECK(s.view().entities[0].position == (Vec3{-.75f,0,0}));
    s.reparent("");
    CHECK(s.selection()->rotation[2] == 90 && s.selection()->position[0] == -.75f);
    s.reparent("root");
    CHECK(s.selection()->rotation == Vec3{} && s.selection()->position[1] == .75f);
    for (int i = 0; i < 4; ++i) s.undo();
    CHECK(!s.dirty() && !s.canUndo() && s.selected() == "root");
    auto rig = scene.camera;
    rig.position = {3,0,4};
    rig.fov = 90;
    rig.orthographic = false;
    s.camera(rig);
    CHECK(handles.begin(s,{540,270}));
    handles.update(s,{540.f + 270.f*.8f/4.4f,270},false);
    CHECK(std::abs(handles.view(s).entities[1].position[0]-1) < .0001f);
    handles.cancel();
    CHECK(!handles.active() && s.view().entities[1].position[0] == 0);
    s.select("icon");
    handles.tool = studio::Tool::Rotate;
    handles.rotationAxis = 0;
    CHECK(handles.begin(s,{184,90}));
    handles.update(s,{120,154},true);
    handles.finish(s);
    CHECK(s.selection()->rotation == (Vec3{0,0,90}));
    s.undo();
    handles.tool = studio::Tool::Move;
    CHECK(handles.begin(s,{120,90}));
    handles.update(s,{133,73},true);
    handles.finish(s);
    CHECK(s.selection()->position == (Vec3{136,74,0}));
    handles.tool = studio::Tool::Resize;
    CHECK(handles.begin(s,{196,74}));
    handles.update(s,{160,74},false);
    handles.finish(s);
    CHECK(s.selection()->size == (Vec3{1,16,1}));
    s.undo();
    CHECK(handles.begin(s,{136,74}));
    handles.update(s,{236,74},false);
    handles.finish(s);
    CHECK(s.selection()->size == (Vec3{64,32,1}));
    // No tool selection or axis target is necessary for direct manipulation.
    CHECK(handles.begin(s,{113,66},true));
    handles.update(s,{153,80},false);
    handles.finish(s);
    CHECK(s.selection()->position == (Vec3{176,88,0}));
    CHECK(s.selection()->size == (Vec3{64,32,1}));
    s.undo();
    CHECK(s.selection()->position == (Vec3{136,74,0}));
    CHECK(load(file).entities[2].size == (Vec3{32,16,1}));
}

void groundDragTests(const fs::path& file) {
    Scene scene{0,{
        {"root","box",{0,2,0},{1,1,1},{0,90,0},"#FFFFFF"},
        {"subject","box",{},{1,1,1},{},"#FFFFFF",Body::None,"root"},
        {"floor","box",{},{30,.1f,30},{},"#FFFFFF"},
        {"back","rect",{480,270,0},{960,540,1},{},"#FFFFFF"}
    }};
    scene.camera.position = {0,3,4};
    scene.camera.fov = 90;
    scene.camera.follow = "subject";
    save(file,scene);
    studio::Session s(file);
    studio::Gizmo g;
    for (auto id : {"floor","back"}) {
        s.select(id);
        CHECK(!g.begin(s,{480,270},true));
    }
    const auto initial = s.view().camera.position;
    for (auto id : {"subject","root"}) {
        s.select(id);
        CHECK(g.begin(s,{490,270},true));
        g.update(s,{517,270},false);
        CHECK(std::abs(g.view(s).entities[1].position[0]-.5f)<.0001f);
        g.update(s,{490,297},false);
        const auto p = g.view(s).entities[1].position;
        // At 27px down the ray has Y=-.68, Z=-.74 before normalization.
        CHECK(p[1]==2 && std::abs(p[2]-(4-3*.74f/.68f))<.0001f);
        g.finish(s);
        CHECK(std::abs(s.view().entities[1].position[2]-p[2])<.0001f);
        CHECK(s.editorView().camera.position==initial && s.view().camera.position!=initial);
        CHECK(cameraJson(s.scene().camera)==cameraJson(scene.camera));
        s.undo();
        CHECK(!s.dirty() && s.view().camera.position==initial);
        s.redo();
        CHECK(s.editorView().camera.position==initial);
        s.resetEditorView();
        CHECK(s.editorView().camera.position==s.view().camera.position);
        s.undo();
        s.resetEditorView();
    }
    auto rig = scene.camera;
    rig.position = {0,0,5};
    s.camera(rig);
    s.select("subject");
    CHECK(g.begin(s,{480,270},true));
    g.update(s,{507,243},true);
    CHECK(g.view(s).entities[1].position==(Vec3{.5f,2,-.5f}));
    g.cancel();
    CHECK(s.view().camera.position==s.editorView().camera.position);
    CHECK(s.view().entities[1].position==(Vec3{0,2,0}));
}

int main() try {
    Folder folder;
    groundDragTests(folder.path / "ground.json");
    dragTests(folder.path / "handles.json");
    const auto file = folder.path / "test.json";
    save(file,{});
    studio::Session s(file);
    CHECK(!s.dirty() && !s.selection());
    s.add("box");
    const auto root = s.selected();
    s.change({{"position",{2,0,0}}});
    s.add("sphere");
    const auto child = s.selected();
    s.reparent(root);
    CHECK(s.rows().size() == 2 && s.rows()[1].depth == 1);
    CHECK(s.selection()->position[0] == -2 && s.view().entities[1].position[0] == 0);
    s.select(root);
    bool rejected = false;
    try { s.remove(); } catch (const std::invalid_argument&) { rejected = true; }
    CHECK(rejected && s.rows().size() == 2);
    s.select(child);
    s.save();
    CHECK(!s.dirty() && load(file).revision == 1);
    studio::Session proposed(file);
    const auto proposal = nlohmann::json::parse(R"({"revision":1,"actions":[
        {"op":"select","id":"box_1"}, {"op":"set","changes":{"position":[7,8,9]}},
        {"op":"select","id":"sphere_1"}, {"op":"duplicate"}, {"op":"inspect"}]})");
    const auto report = proposed.rehearse(proposal);
    CHECK(report["changes"].size() == 2 && proposed.dirty() && proposed.rows().size() == 3);
    CHECK(load(file).entities.size() == 2);
    proposed.undo();
    CHECK(!proposed.dirty() && !proposed.canUndo() && proposed.rows().size() == 2);
    proposed.redo();
    CHECK(proposed.rows().size() == 3 && proposed.dirty());
    proposed.undo();
    proposed.prepareAssets = [](const Scene&){ throw std::runtime_error("failed upload"); };
    proposed.select("box_1");
    bool uploadRejected = false;
    try { proposed.change({{"model","asset.glb"}}); }
    catch (const std::runtime_error&) { uploadRejected = true; }
    CHECK(uploadRejected && !proposed.dirty() && proposed.canRedo() && proposed.selection()->model.empty());
    s.duplicate();
    CHECK(s.dirty() && s.selected() != child && s.selection()->parent == root);
    s.undo();
    CHECK(!s.dirty() && s.selected() == child);
    s.redo();
    CHECK(s.dirty() && s.rows().size() == 3);
    s.remove();
    CHECK(s.selected() == root && s.rows().size() == 2);
    s.undo();
    s.change({{"color","#00FF00"}});
    CHECK(!s.canRedo());
    s.save();
    CHECK(load(file).revision == 2 && !s.dirty());
    studio::Session concurrent(file);
    concurrent.add("disc");
    concurrent.save();
    s.undo();
    CHECK(s.dirty());
    bool conflict = false;
    try { s.save(); } catch (const std::runtime_error&) { conflict = true; }
    CHECK(conflict && s.dirty() && load(file).entities.size() == 4);
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
