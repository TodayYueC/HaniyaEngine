#include "Session.hpp"
#include "Engine/Hierarchy.hpp"
#include "Engine/Rotation.hpp"
#include <algorithm>
#include <unordered_map>
#include <unordered_set>

namespace haniya::studio {
namespace {
using Json = nlohmann::json;
const Entity* find(const Scene& scene, const std::string& id) {
    if (!id.empty())
        for (const auto& e : scene.entities) if (e.id == id) return &e;
    return nullptr;
}
}

Session::Session(std::filesystem::path file) : file_(std::move(file)) {
    current_.scene = load(file_);
    diskContent_ = std::make_shared<const std::string>(serialize(scene()).dump());
    diskRevision_ = scene().revision;
    if (find(scene(),"player")) current_.selected = "player";
    else if (!scene().entities.empty()) current_.selected = scene().entities.front().id;
    rebuild();
}

const Scene& Session::editorView() const {
    if (!fixedView_) return view_;
    // Saving can advance the revision without rebuilding world transforms.
    fixedView_->revision = view_.revision;
    return *fixedView_;
}

void Session::rebuild() {
    const auto previous = editorView().camera;
    view_ = worldSpace(scene());
    // Compare authored rigs, not resolved cameras: moving any ancestor can
    // translate the follow anchor. Explicit rig edits reframe the viewport.
    const auto& rig = scene().camera;
    if (!rig.follow.empty() && cameraJson(lastRig_) == cameraJson(rig) &&
        (previous.position != view_.camera.position || previous.target != view_.camera.target)) {
        fixedView_ = view_;
        fixedView_->camera = previous;
    } else resetEditorView();
    lastRig_ = rig;
    const auto& items = scene().entities;
    std::unordered_map<std::string_view,std::vector<std::size_t>> children;
    selectedIndex_.reset();
    for (std::size_t i = 0; i < items.size(); ++i) {
        children[items[i].parent].push_back(i);
        if (items[i].id == selected()) selectedIndex_ = i;
    }
    std::vector<Row> pending;
    auto push = [&](const std::string& parent, std::size_t depth) {
        const auto it = children.find(parent);
        if (it == children.end()) return;
        for (auto i = it->second.rbegin(); i != it->second.rend(); ++i) pending.push_back({*i,depth});
    };
    rows_.clear();
    push("",0);
    while (!pending.empty()) {
        const auto row = pending.back();
        pending.pop_back();
        rows_.push_back(row);
        push(items[row.index].id,row.depth+1);
    }
}

const Entity* Session::selection() const {
    return selectedIndex_ ? &scene().entities[*selectedIndex_] : nullptr;
}

void Session::select(std::string id) {
    const auto* item = find(scene(),id);
    if (!id.empty() && !item) throw std::invalid_argument("Unknown selection: "+id);
    selectedIndex_.reset();
    if (item) selectedIndex_ = std::size_t(item-scene().entities.data());
    current_.selected = std::move(id);
}

void Session::prepare(const Scene& next) const {
    if (!prepareAssets) return;
    const auto& current = scene().entities;
    for (std::size_t i = 0; i < next.entities.size(); ++i) {
        const auto& e = next.entities[i];
        if (e.texture.empty() && e.model.empty()) continue;
        if (i >= current.size() || e.texture != current[i].texture || e.model != current[i].model) {
            prepareAssets(next);
            break;
        }
    }
}

void Session::commit(const Json& op, std::string selection) {
    auto next = haniya::apply(scene(),{{"revision",scene().revision},{"ops",Json::array({op})}});
    prepare(next);
    undo_.push_back(std::move(current_));
    if (undo_.size() > 64) undo_.pop_front();
    redo_.clear();
    current_ = {std::move(next),std::move(selection),++serial_};
    rebuild();
}

void Session::change(const Json& changes) {
    if (selection()) commit({{"op","set"},{"id",selected()},{"changes",changes}},selected());
}

void Session::camera(const CameraRig& rig) {
    commit({{"op","camera"},{"changes",cameraJson(rig)}},selected());
}

std::string Session::uniqueId(const std::string& base) const {
    std::unordered_set<std::string_view> ids;
    for (const auto& e : scene().entities) ids.insert(e.id);
    for (std::size_t i = 1;; ++i) {
        auto id = base + "_" + std::to_string(i);
        if (!ids.contains(id)) return id;
    }
}

void Session::add(std::string kind) {
    auto id = uniqueId(kind);
    const bool flat = kind == "rect" || kind == "disc";
    Json object = {{"id",id},{"kind",kind},{"color","#5EDBC2"},
        {"position",flat ? Vec3{480,270,0} : view_.camera.target},
        {"size",flat ? Vec3{64,64,1} : Vec3{1,1,1}}};
    commit({{"op","add"},{"entity",object}},id);
}

void Session::duplicate() {
    const auto* e = selection();
    if (!e) return;
    auto id = uniqueId(e->id);
    auto item = serialize(scene()).at("entities").at(std::size_t(e-scene().entities.data()));
    item["id"] = id;
    item["position"][0] = e->position[0] + (e->flat() ? 16.f : .5f);
    commit({{"op","add"},{"entity",item}},id);
}

void Session::remove() {
    if (const auto* e = selection()) commit({{"op","remove"},{"id",e->id}},e->parent);
}

void Session::reparent(const std::string& parent) {
    const auto* child = find(view_,selected());
    if (!child) return;
    auto local = child->position;
    auto angles = child->rotation;
    auto velocity = child->velocity;
    if (!parent.empty()) {
        const auto* p = find(view_,parent);
        if (!p) throw std::invalid_argument("Unknown parent");
        for (int a = 0; a < 3; ++a) local[a] -= p->position[a];
        const auto inverse = rotation(p->rotation).inverted();
        local = inverse.apply(local);
        velocity = inverse.apply(velocity);
        angles = (inverse * rotation(angles)).degrees();
    }
    change({{"parent",parent.empty() ? Json(nullptr) : Json(parent)},{"position",local},
            {"rotation",angles},{"velocity",velocity}});
}

void Session::restore(History& from, History& to) {
    if (from.empty()) return;
    prepare(from.back().scene);
    to.push_back(std::move(current_));
    current_ = std::move(from.back());
    from.pop_back();
    rebuild();
}
void Session::undo() { restore(undo_,redo_); }
void Session::redo() { restore(redo_,undo_); }

bool Session::isDiskSnapshot(const Scene& incoming) const {
    return incoming.revision == diskRevision_ && serialize(incoming).dump() == *diskContent_;
}

Scene Session::previousView() const {
    if (undo_.empty()) throw std::logic_error("no previous scene");
    return worldSpace(undo_.back().scene);
}

void Session::save() {
    if (!dirty()) return;
    auto next = scene();
    next.revision = diskRevision_+1;
    auto content = std::make_shared<const std::string>(serialize(next).dump());
    haniya::save(file_,next,diskRevision_,*diskContent_);
    diskContent_ = std::move(content);
    current_.scene.revision = view_.revision = diskRevision_ = next.revision;
    saved_ = current_.serial;
}
}
