// What editing shows: its camera, the handles, the box around what is selected, and the text beside it.
#include "SceneEditing.hpp"

namespace haniya {
using base::Vec3;
using Json = nlohmann::json;

base::Affine SceneEditing::placeOf(world::EntityHandle entity) const {
    auto place = play_.session()->world().worldTransform(entity);
    if (auto* error = std::get_if<base::Error>(&place)) throw *error;
    return std::get<base::Affine>(place);
}

EditView SceneEditing::view() const {
    auto camera = fly_.matrix();
    if (lens_.orthographic) camera.origin = pan_;
    return {camera, lens_, float(play_.window().logicalWidth()), float(play_.window().logicalHeight())};
}
void SceneEditing::aim(render::Frame& frame) const {
    const auto v = view();
    frame.views.resize(1);
    frame.views[0].world = v.camera;
    frame.views[0].lens = v.lens;
}
void SceneEditing::update(float seconds) {
    if (looking_) fly_.update(seconds);
}
void SceneEditing::look(bool on) {
    if (looking_ == on) return;
    looking_ = on;
    fly_.begin();
    (void)play_.window().setMouseLocked(on);
}

Gizmo SceneEditing::gizmo() const { return {tool_, selected_->flat, placeOf(*entity()), play_.window().displayScale() * float(play_.window().logicalWidth()) / float(play_.window().pixelWidth())}; }

void SceneEditing::focus() {
    const auto e = entity();
    if (!e) return;
    const auto place = placeOf(*e);
    const auto center = selected_->boxed ? place.point((selected_->box.low + selected_->box.high) * .5f) : place.origin;
    const float radius = std::max(selected_->boxed ? base::length(place.direction(selected_->box.high - selected_->box.low)) * .5f : 1.f, 1e-3f);
    const auto back = fly_.matrix().axis[2];
    if (lens_.orthographic) {
        pan_ = {center.x, center.y, pan_.z};
        lens_.height = radius * 3;
    } else {
        fly_.position = center + back * (1.3f * radius / std::sin(lens_.fovY * .5f));
    }
}

std::vector<script::DebugLine> SceneEditing::lines() const {
    const auto e = entity();
    if (!on_ || !e) return {};
    const auto g = gizmo();
    std::vector<script::DebugLine> out;
    if (selected_->boxed) {
        const auto& b = selected_->box;
        const auto corner = [&](int i) { return g.at.point({i & 1 ? b.high.x : b.low.x, i & 2 ? b.high.y : b.low.y, i & 4 ? b.high.z : b.low.z}); };
        for (int i = 0; i < 8; ++i)
            for (const int bit : {1, 2, 4}) if (!(i & bit)) out.push_back({corner(i), corner(i | bit), {1, .75f, .2f, .8f}});
    }
    if (!selected_->moves) return out;
    const auto v = view();
    const auto handles = g.lines(v, moving_ || looking_ ? Grip::None : g.under(v, mouseX_, mouseY_));
    out.insert(out.end(), handles.begin(), handles.end());
    return out;
}

std::vector<TextPanels::Line> SceneEditing::facts() const {
    std::vector<TextPanels::Line> out;
    const auto text = [](const char* pattern, auto... v) {
        char s[200];
        std::snprintf(s, sizeof s, pattern, v...);
        return std::string(s);
    };
    out.push_back({unsaved() ? "Editing, not saved yet" : "Editing", {1, .8f, .35f, 1}});
    if (selected_) {
        out.push_back({selected_->object + (selected_->member.empty() ? "" : " / " + selected_->member)});
        if (!selected_->source.empty()) out.push_back({selected_->source, {.6f, .65f, .7f, 1}});
        const auto& p = moving_ ? moving_->now : selected_->placed;
        out.push_back({text("at %.2f  %.2f  %.2f   scale %.2f  %.2f  %.2f", p.position.x, p.position.y, p.position.z, p.scale.x, p.scale.y, p.scale.z)});
    } else {
        out.push_back({"Click something to select it, and again for its parts", {.6f, .65f, .7f, 1}});
    }
    out.push_back({"W move  E turn  R scale  F look at it  Ctrl+D copy  Del delete", {.6f, .65f, .7f, 1}});
    out.push_back({"Ctrl+Z undo  Ctrl+Y redo  Ctrl+S save  F6 back to the game", {.6f, .65f, .7f, 1}});
    out.push_back({lens_.orthographic ? "Right button moves the view, wheel zooms" : "Right button looks, with WASD QE flies; wheel goes closer", {.6f, .65f, .7f, 1}});
    return out;
}

Json SceneEditing::state() const {
    static constexpr const char* tools[]{"move", "rotate", "scale"};
    Json out{{"editing", on_}, {"unsaved", unsaved()}, {"tool", tools[std::size_t(tool_)]}, {"selected", nullptr}, {"dragging", moving_.has_value()}};
    if (!entity()) return out;
    out["selected"] = {{"object", selected_->object}, {"member", selected_->member}};
    if (!on_) return out;
    const auto v = view();
    const auto g = gizmo();
    for (const auto& [name, grip] : {std::pair{"x", Grip::X}, std::pair{"y", Grip::Y}, std::pair{"z", Grip::Z}, std::pair{"center", Grip::Whole}})
        if (const auto p = v.screen(g.end(v, grip))) out["handles"][name] = {p->x, p->y};
    return out;
}
}  // namespace haniya
