#include "SceneEditing.hpp"
#include <charconv>
#include <numbers>
#include <utility>

namespace haniya {
using base::Vec3;
using Json = nlohmann::json;
namespace {
template<class T> T get(base::Result<T> r) {
    if (auto* e = std::get_if<base::Error>(&r)) throw *e;
    return std::get<T>(std::move(r));
}
void check(const std::optional<base::Error>& e) { if (e) throw *e; }
std::string shown(const base::Error& e) { return e.path.empty() ? e.message : e.path + ": " + e.message; }

// With the digits a person would write, so that the file holds the same as after a command.
double plain(float v) {
    char text[32];
    const auto end = std::to_chars(text, text + sizeof text, v == 0 ? 0.f : v).ptr;
    double out = 0;
    std::from_chars(text, end, out);
    return out;
}
Json numbers(Vec3 v) { return {plain(v.x), plain(v.y), plain(v.z)}; }

constexpr auto letter(char c) { return std::uint16_t(std::uint16_t(platform::Key::A) + c - 'A'); }
constexpr std::uint16_t deleteKey = 76, rightCtrl = 228;

base::Affine worldOf(world::World& world, world::EntityHandle e) { return get(world.worldTransform(e)); }

// All of an entity that has a mesh, in the space of the entity.
bool boxOf(runtime::Session& session, world::EntityHandle top, render::Bounds& box) {
    auto& world = session.world();
    const auto back = worldOf(world, top).inverse();
    if (!back) return false;
    bool any = false;
    std::vector<world::EntityHandle> todo{top};
    while (!todo.empty()) {
        const auto e = todo.back();
        todo.pop_back();
        for (const auto child : world.children(e)) todo.push_back(child);
        const auto* mesh = world.find<render::MeshInstance>(e);
        const auto data = mesh ? session.resources().mesh(mesh->mesh) : nullptr;
        if (!data) continue;
        const auto b = render::bounds(*data);
        const auto place = *back * worldOf(world, e);
        for (int i = 0; i < 8; ++i) {
            const auto p = place.point({i & 1 ? b.high.x : b.low.x, i & 2 ? b.high.y : b.low.y, i & 4 ? b.high.z : b.low.z});
            if (!std::exchange(any, true)) box = {p, p};
            box.low = {std::min(box.low.x, p.x), std::min(box.low.y, p.y), std::min(box.low.z, p.z)};
            box.high = {std::max(box.high.x, p.x), std::max(box.high.y, p.y), std::max(box.high.z, p.z)};
        }
    }
    return any;
}

// From the member that was hit up to what a person takes for the object: as long as what holds it has a
// mesh itself or was made by the same call, as the parts of a model are.
std::vector<std::string> levels(const runtime::PlacedThing& thing, const std::string& hit) {
    const auto& all = thing.members;
    auto at = std::find_if(all.begin(), all.end(), [&](const auto& m) { return m.name == hit; });
    if (at == all.end()) return {};
    if (at->owner != at->name) at = std::find_if(all.begin(), all.end(), [&](const auto& m) { return m.name == at->owner; });
    if (at == all.end()) return {};
    std::vector<std::string> out{at->name};
    while (at->parent >= 0) {
        const auto up = all.begin() + at->parent;
        if (!up->mesh && up->location != at->location) break;
        if (up->moves) out.push_back(up->name);
        at = up;
    }
    std::reverse(out.begin(), out.end());
    return out;
}
// Which one, and how to edit it.
std::string elsewhere(runtime::Session& session, world::EntityHandle entity) {
    const auto open = session.host().openScenes();
    for (std::optional<world::EntityHandle> at = entity; at; at = session.world().parent(*at))
        for (const auto& s : open)
            if (s.id && s.root == *at) {
                const auto& files = session.manifest().scenes;
                const bool file = std::any_of(files.begin(), files.end(), [&](const auto& f) { return f.name == s.name; });
                return ", " + s.name + (file ? "; open the preview with --scene " + s.name + " to edit that" : ", which the code makes; change it there");
            }
    return "";
}
}  // namespace

runtime::HostCallbacks SceneEditing::prepare(runtime::HostCallbacks callbacks) {
    moving_.reset();
    if (!editor_ || (!editor_->dirty() && editor_->changedOutside())) {
        editor_.reset();
        auto opened = operations::SceneEditor::open(project_, scene_);
        if (auto* error = std::get_if<base::Error>(&opened)) closed_ = shown(*error);
        else editor_ = std::get<std::unique_ptr<operations::SceneEditor>>(std::move(opened));
    }
    return editor_ ? editor_->withFiles(std::move(callbacks)) : callbacks;
}

render::Status SceneEditing::attach() {
    if (!editor_) return {};
    if (auto error = editor_->attach(*play_.session())) return error;
    if (editor_->changedOutside()) return follow();
    refresh();
    return {};
}

bool SceneEditing::others(const std::vector<std::filesystem::path>& changed) const {
    const auto& manifest = play_.session()->manifest();
    return std::any_of(manifest.scenes.begin(), manifest.scenes.end(), [&](const auto& s) {
        return s.id != manifest.startScene && std::any_of(changed.begin(), changed.end(), [&](const auto& file) { return base::pathText(file.filename()) == base::pathText(base::pathOf(s.path).filename()); });
    });
}

render::Status SceneEditing::follow() {
    finishDrag();
    // The scene that is edited, with what is not saved yet, and then the others.
    auto error = editor_->changedOutside() ? editor_->rebase(*play_.session()) : render::Status{};
    if (!error) error = play_.session()->refreshScenes();
    refresh();
    return error;
}

void SceneEditing::enter(const render::Frame& frame) {
    on_ = true;
    render::ViewItem seen;
    seen.world.origin = {0, 2, 8};
    if (!frame.views.empty()) seen = frame.views.front();
    lens_ = seen.lens;
    lens_.viewport = {0, 0, 1, 1};
    lens_.layers = ~0u;
    lens_.projection.reset();  // It belongs to the place and the window it was made for.
    fly_.start(seen.world);
    pan_ = seen.world.origin;
    play_.canvas = lens_.orthographic;  // What is over a 3D view is no part of the scene and would be in the way.
    play_.holdMouse = true;
    play_.clearInput();
    (void)play_.window().setMouseLocked(false);
    (void)play_.window().setCursor("default");
    refresh();
    if (!editor_) wrong(closed_);
}

void SceneEditing::leave() {
    finishDrag();
    look(false);
    on_ = panning_ = ctrl_ = shift_ = false;
    press_.reset();
    play_.canvas = true;
    play_.releaseMouse();
}

std::optional<world::EntityHandle> SceneEditing::entity() const {
    if (!selected_ || !play_.session()) return {};
    return play_.session()->sceneEntity(selected_->object, selected_->member);
}
void SceneEditing::clear() {
    selected_.reset();
    moving_.reset();
    press_.reset();
}

void SceneEditing::select(const std::string& object, const std::string& member) {
    auto& session = *play_.session();
    const auto things = get(session.placed());
    const auto thing = std::find_if(things.begin(), things.end(), [&](const auto& t) { return t.id.text() == object || t.name == object; });
    selected_.reset();
    if (thing == things.end()) return;
    const auto m = std::find_if(thing->members.begin(), thing->members.end(), [&](const auto& each) { return each.name == member; });
    if (m == thing->members.end()) return;
    // By name, as a person would write it, when that means the same.
    const auto named = session.thing(thing->name);
    const bool same = std::holds_alternative<runtime::PlacedThing>(named) && std::get<runtime::PlacedThing>(named).id == thing->id;
    Selected s{same ? thing->name : thing->id.text(), member, session.host().source(m->location), m->local, {}};
    s.moves = m->moves;
    if (session.scene() && member.empty())
        for (const auto& o : session.scene()->objects) if (o.id == thing->id) s.flat = o.flat;
    selected_ = std::move(s);
    if (const auto e = entity()) selected_->boxed = boxOf(session, *e, selected_->box);
    else selected_.reset();
}

void SceneEditing::refresh() {
    if (!selected_ || !play_.session()) return;
    try {
        select(std::string(selected_->object), std::string(selected_->member));
    } catch (const base::Error&) {
        clear();
    }
}

Json SceneEditing::run(const Json& request) {
    if (!editor_) throw base::Error{base::ErrorCode::Unsupported, {}, closed_};
    if (!play_.session()) throw base::Error{base::ErrorCode::Unsupported, {}, "the game does not run"};
    finishDrag();
    if (request.is_object() && request.value("op", Json()) == "save") {
        if (editor_->changedOutside()) check(follow());
        check(editor_->save());
        return {{"op", "save"}};
    }
    auto answer = Json::parse(get(editor_->run(*play_.session(), request.dump())));
    refresh();
    return answer;
}

void SceneEditing::ask(const Json& request) {
    try {
        const auto answer = run(request);
        if (request.at("op") == "copy") select(answer.at("id").get<std::string>(), {});
        wrong({});
        tell({{"request", request}, {"answer", answer}});
    } catch (const base::Error& error) {
        refresh();
        wrong(shown(error));
    }
}

void SceneEditing::press(float x, float y) {
    if (moving_) return;
    const auto v = view();
    if (selected_ && entity() && selected_->moves) {
        const auto g = gizmo();
        if (const auto grip = g.under(v, x, y); grip != Grip::None) {
            auto& world = play_.session()->world();
            const auto e = *entity();
            const auto up = world.parent(e);
            const auto start = *std::as_const(world).find<world::Transform>(e);
            moving_ = Moving{Drag(v, g, grip, g.at.origin, x, y), start, up ? placeOf(*up) : base::Affine{}, start, x, y};
            return;
        }
    }
    touch(x, y);
}

void SceneEditing::touch(float x, float y) {
    const auto v = view();
    const float px = float(play_.window().pixelWidth()) / v.width, py = float(play_.window().pixelHeight()) / v.height;
    const auto hit = x >= 0 && y >= 0 ? play_.pick(std::uint32_t(x * px), std::uint32_t(y * py)) : std::nullopt;
    const auto* origin = hit ? world::originOf(play_.session()->world(), hit->entity) : nullptr;
    if (!origin || origin->object.empty()) {
        clear();
        wrong(origin ? "The game makes this while it runs, at " + play_.session()->host().source(origin->location) + ". Only what the scene places can be changed by hand." : "");
        return;
    }
    const auto things = get(play_.session()->placed());
    const auto thing = std::find_if(things.begin(), things.end(), [&](const auto& t) { return t.id.text() == origin->object; });
    if (thing == things.end()) {
        clear();
        wrong("This belongs to another scene than the one being edited" + elsewhere(*play_.session(), hit->entity) + ".");
        return;
    }
    auto chain = levels(*thing, origin->member);
    if (chain.empty()) return clear();
    wrong({});
    const auto object = thing->id.text();
    const bool before = selected_ && (selected_->object == object || selected_->object == thing->name);
    const auto at = before ? std::find(chain.begin(), chain.end(), selected_->member) : chain.end();
    Press p{x, y, at != chain.end(), {}, object, hit->place};
    if (p.again) p.deeper.assign(at + 1, chain.end());
    else select(object, ctrl_ ? chain.back() : chain.front());
    press_ = std::move(p);
}

void SceneEditing::drag(float x, float y) {
    if (press_ && !moving_ && std::hypot(x - press_->x, y - press_->y) > 4) {
        // The object itself is dragged: along the ground, whatever tool is chosen.
        const auto e = entity();
        const auto from = *press_;
        press_.reset();
        if (!e || !selected_->moves) return;
        auto g = gizmo();
        g.tool = Tool::Move;
        auto& world = play_.session()->world();
        const auto up = world.parent(*e);
        const auto start = *std::as_const(world).find<world::Transform>(*e);
        moving_ = Moving{Drag(view(), g, Grip::Whole, from.place.value_or(g.at.origin), from.x, from.y), start, up ? placeOf(*up) : base::Affine{}, start, from.x, from.y};
    }
    if (!moving_ || (!moving_->changed && std::hypot(x - moving_->x, y - moving_->y) < 3)) return;
    const auto e = entity();
    if (!e) return clear();
    auto& m = *moving_;
    const auto change = m.drag.to(view(), x, y);
    m.now = m.start;
    const auto back = m.parent.inverse();
    if (!back) return;
    if (m.drag.tool() == Tool::Move) m.now.position = m.start.position + back->direction(change.move);
    if (m.drag.tool() == Tool::Scale) m.now.scale = {m.start.scale.x * change.scale.x, m.start.scale.y * change.scale.y, m.start.scale.z * change.scale.z};
    if (m.drag.tool() == Tool::Rotate) {
        const auto turned = base::axisAngle(back->direction(change.axis), m.parent.determinant() < 0 ? -change.angle : change.angle) * m.start.rotation;
        const float n = base::norm(turned);
        m.now.rotation = {turned.x / n, turned.y / n, turned.z / n, turned.w / n};
    }
    m.changed = true;
    check(play_.session()->world().setTransform(*e, m.now));
}

Json SceneEditing::commit(const Moving& m) const {
    const auto& placed = selected_->placed;
    Json values;
    if (m.drag.tool() == Tool::Move) {
        const auto to = placed.position + (m.now.position - m.start.position);
        values["translation"] = selected_->flat ? Json{plain(to.x), plain(-to.y)} : numbers(to);
    } else if (m.drag.tool() == Tool::Scale) {
        const auto grow = [](float from, float a, float b) { return a != 0 ? from * (b / a) : from; };
        const Vec3 to{grow(placed.scale.x, m.start.scale.x, m.now.scale.x), grow(placed.scale.y, m.start.scale.y, m.now.scale.y), grow(placed.scale.z, m.start.scale.z, m.now.scale.z)};
        values["scale"] = selected_->flat ? Json{plain(to.x), plain(to.y)} : numbers(to);
    } else {
        const auto& s = m.start.rotation;
        const auto q = m.now.rotation * base::Quat{-s.x, -s.y, -s.z, s.w} * placed.rotation;
        const float n = base::norm(q);
        if (selected_->flat) values["rotation"] = plain(-2 * std::atan2(q.z, q.w));
        else values["rotation"] = {plain(q.x / n), plain(q.y / n), plain(q.z / n), plain(q.w / n)};
    }
    return {{"op", "set"}, {"object", selected_->object}, {"member", selected_->member}, {"values", values}};
}

void SceneEditing::finishDrag() {
    press_.reset();
    if (!moving_) return;
    const auto done = std::move(*moving_);
    moving_.reset();
    const auto e = entity();
    if (!e || !done.changed) return;
    const auto request = commit(done);
    check(play_.session()->world().setTransform(*e, done.start));  // The request moves it, or nothing does.
    ask(request);
}
void SceneEditing::cancelDrag() {
    press_.reset();
    if (!moving_) return;
    if (const auto e = entity()) check(play_.session()->world().setTransform(*e, moving_->start));
    moving_.reset();
}
void SceneEditing::release(float x, float y) {
    if (moving_ && moving_->changed) return finishDrag();
    if (moving_) {  // A click on a handle means what is behind it.
        moving_.reset();
        touch(x, y);
    }
    if (!press_) return;
    const auto p = std::move(*press_);
    press_.reset();
    if (p.again && !p.deeper.empty()) select(p.object, ctrl_ ? p.deeper.back() : p.deeper.front());
}

bool SceneEditing::key(const platform::KeyEvent& e) {
    if (e.scancode == std::uint16_t(platform::Key::LeftCtrl) || e.scancode == rightCtrl) ctrl_ = e.down;
    if (e.scancode == std::uint16_t(platform::Key::LeftShift)) shift_ = e.down;
    if (looking_) return fly_.take(e);
    if (!e.down || e.repeat) return true;
    const auto request = [&](const char* op) { return Json{{"op", op}, {"object", selected_->object}, {"member", selected_->member}}; };
    if (ctrl_) {
        if (e.scancode == letter('S')) ask({{"op", "save"}});
        if (e.scancode == letter('Z')) ask({{"op", shift_ ? "redo" : "undo"}});
        if (e.scancode == letter('Y')) ask({{"op", "redo"}});
        if (e.scancode == letter('D')) {
            finishDrag();
            if (selected_) ask(request("copy"));
        }
        return true;
    }
    if (e.scancode == letter('W')) finishDrag(), tool_ = Tool::Move;
    if (e.scancode == letter('E')) finishDrag(), tool_ = Tool::Rotate;
    if (e.scancode == letter('R')) finishDrag(), tool_ = Tool::Scale;
    if (e.scancode == letter('F')) focus();
    if (e.key == platform::Key::Escape) moving_ ? cancelDrag() : clear();
    if (e.scancode == deleteKey && selected_) {
        cancelDrag();
        ask(request("delete"));
    }
    return true;
}

bool SceneEditing::take(const platform::Event& event) {
    if (const auto* focused = std::get_if<platform::FocusEvent>(&event)) {
        if (!focused->focused) {
            finishDrag();
            look(false);
            panning_ = ctrl_ = shift_ = false;
        }
        return false;  // The game wants to know, too.
    }
    if (!play_.session()) return false;
    if (const auto* e = std::get_if<platform::KeyEvent>(&event)) return key(*e);
    if (const auto* e = std::get_if<platform::MouseMoveEvent>(&event)) {
        if (looking_) return fly_.take(event);
        mouseX_ = e->x, mouseY_ = e->y;
        if (panning_) {
            const float unit = lens_.height / float(play_.window().logicalHeight());
            pan_ = pan_ + Vec3{-e->dx * unit, e->dy * unit, 0};
        } else {
            drag(e->x, e->y);
        }
        return true;
    }
    if (const auto* e = std::get_if<platform::MouseButtonEvent>(&event)) {
        mouseX_ = e->x, mouseY_ = e->y;
        if (e->button == platform::MouseButton::Left && !looking_) e->down ? press(e->x, e->y) : release(e->x, e->y);
        if (e->button == platform::MouseButton::Right) {
            finishDrag();
            if (lens_.orthographic) panning_ = e->down;
            else look(e->down);
        }
        return true;
    }
    if (const auto* e = std::get_if<platform::WheelEvent>(&event)) {
        if (looking_) return fly_.take(event);
        if (moving_) return true;
        const auto ray = view().ray(mouseX_, mouseY_);
        const auto target = entity();
        const float far = target ? base::length(placeOf(*target).origin - fly_.position) : 10.f;
        if (!lens_.orthographic) fly_.position = fly_.position + ray.along * (e->y * std::max(far, .1f) * .12f);
        else {
            lens_.height *= std::pow(.88f, e->y);
            const auto now = view().ray(mouseX_, mouseY_);
            pan_ = pan_ + (ray.from - now.from);  // What is under the mouse stays there.
        }
        return true;
    }
    return std::holds_alternative<platform::TextEvent>(event) || std::holds_alternative<platform::CompositionEvent>(event);
}

}  // namespace haniya
