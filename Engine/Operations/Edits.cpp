// The operations on a scene.
#include "Editor.hpp"
#include <haniya/base/Paths.hpp>
#include <haniya/base/Sha256.hpp>
#include <haniya/import/Import.hpp>
#include <algorithm>
#include <fstream>

namespace haniya::operations {
namespace {
namespace fs = std::filesystem;
using runtime::Session;
using State = SceneEditor::State;

std::string named(const Target& t) { return t.member.empty() ? t.object : t.object + "/" + t.member; }

// The object in the document. A map of a module that the file does not mention yet gets an object there,
// with the id it always has, so that whatever changes about it has an owner.
std::string owner(Session& session, State& state, const std::string& name) {
    const auto thing = take(session.thing(name));
    const auto id = thing.id.text();
    SceneText text(state);
    if (!text.object(id)) text.addObject(id, text.freeName(thing.name), nullptr, {}, text.assetOfContent(thing.content, {}));
    return id;
}

// The member whose changes count: for the object itself, the one it shows as a copy.
std::string memberFor(Session& session, const Target& target, const std::string& field) {
    if (!target.member.empty()) return target.member;
    const auto thing = take(session.thing(target.object));
    const bool own = field == "translation" || field == "rotation" || field == "scale" || field == "visible" || field.starts_with("component:core.");
    return own ? std::string{} : thing.only;
}

void checkValue(const Change& change, const runtime::FieldState& state) {
    const auto& like = state.now ? state.now : state.code;
    if (!like) {
        const auto slash = change.field.find('/');
        const auto part = change.field.substr(0, slash);
        fail(ErrorCode::MissingInput, named(change.target) + "." + change.field,
             change.field.starts_with("component:") && slash != std::string::npos ? "it has no such field; for a component it does not have, set " + part + " to true first" : "it has no such field");
    }
    if (like->index() != change.value.index()) {
        static constexpr const char* kinds[]{"true or false", "a number", "text", "2 numbers", "3 numbers", "4 numbers", "an asset"};
        fail(ErrorCode::InvalidValue, named(change.target) + "." + change.field, std::string("expected ") + kinds[like->index()]);
    }
}

void setField(Session& session, State& state, const Change& change) {
    SceneText text(state);
    const auto id = owner(session, state, change.target.object);
    const auto member = memberFor(session, change.target, change.field);
    if (member.empty()) {
        if (change.field == "deleted") fail(ErrorCode::Unsupported, named(change.target), "delete the object itself with the operation for it");
        return SceneText::setOwn(*text.object(id), change.field, change.value);
    }
    const auto at = take(session.field(change.target.object, member, change.field));
    checkValue(change, at);
    // A component that was added by hand starts with its own values; those are what the code would have.
    text.edit(id, member, change.field, at.code ? *at.code : *at.now, change.value);
}

// Copies what was changed by hand below `from` of one object to another that shows the same content.
void copyEdits(SceneText& text, const std::string& from, const std::string& member, const std::string& to) {
    std::vector<Json> made;
    for (const auto& e : text.edits()) {
        if (!SceneText::under(e, from, member)) continue;
        const auto field = e.at("field").get<std::string>();
        if (!member.empty() && SceneText::memberOf(e) == member && (field == "translation" || field == "rotation" || field == "scale" || field == "deleted" || field == "visible")) continue;
        made.push_back(e);
        made.back()["generator"] = to;
    }
    for (auto& e : made) text.edits().push_back(std::move(e));
}

std::string copyObject(Session& session, State& state, const Target& target, const std::string& wanted, const std::optional<world::Transform>& place) {
    SceneText text(state);
    const auto thing = take(session.thing(target.object));
    const auto at = place ? *place : take(session.placeOf(target.object, target.member));
    const auto source = thing.id.text();
    if (!target.member.empty() || thing.automatic) {
        const auto name = text.freeName(!wanted.empty() ? wanted : target.member.empty() ? thing.name + " 2" : target.member.substr(target.member.rfind('/') + 1));
        if (thing.content.empty()) fail(ErrorCode::InvalidValue, named(target), "shows no content");
        const auto id = text.freeId(name);
        const auto* over = text.object(source);
        const Json parent = over ? over->at("parent") : Json();
        text.addObject(id, name, parent, at, text.assetOfContent(thing.content, target.member));
        copyEdits(text, source, target.member, id);
        return id;
    }
    // An object of the file, with what hangs on it.
    std::map<std::string, std::string> ids;
    for (const auto& each : text.family(source)) {
        auto made = *text.object(each);
        const bool top = each == source;
        made["name"] = text.freeName(top && !wanted.empty() ? wanted : made.at("name").get<std::string>());
        made["id"] = ids[each] = text.freeId(made["name"].get<std::string>());
        if (!top) made["parent"] = ids.at(made.at("parent").get<std::string>());
        else if (place) SceneText::place(made, *place);
        text.objects().push_back(std::move(made));
        copyEdits(text, each, {}, ids[each]);
    }
    return ids.at(source);
}

std::string freeFile(const fs::path& root, const State& state, const std::string& folder, const std::string& name) {
    std::string clean;
    for (const char c : name) clean += std::string_view("<>:\"/\\|?*#").find(c) == std::string_view::npos && std::uint8_t(c) >= 32 ? c : '_';
    for (int n = 1;; ++n) {
        const auto file = folder + "/" + clean + (n > 1 ? " " + std::to_string(n) : "") + ".glb";
        if (!state.files.contains(file) && !fs::exists(root / fs::path(std::u8string(file.begin(), file.end())))) return file;
    }
}

void detachObject(Session& session, State& state, const fs::path& root, const std::string& folder, const Target& target, SceneEditor::Detached& out) {
    SceneText text(state);
    const auto thing = take(session.thing(target.object));
    if (!thing.only.empty() && !target.member.empty()) fail(ErrorCode::Unsupported, named(target), "is part of a copy; detach the copy as a whole first");
    const auto id = owner(session, state, target.object);
    auto taken = take(session.take(target.object, target.member));
    out.losses = std::move(taken.losses);
    auto bytes = take(importers::writeGlb(taken.model, out.losses));
    const auto short_ = target.member.empty() ? thing.name : target.member.substr(target.member.rfind('/') + 1);
    if (out.file.empty()) out.file = freeFile(root, state, folder, short_);
    else if (!runtime::isCleanRelativePath(out.file) || !out.file.ends_with(".glb")) fail(ErrorCode::InvalidValue, out.file, "expected a path below the project that ends in .glb");
    else if (state.files.contains(out.file) || fs::exists(root / fs::path(std::u8string(out.file.begin(), out.file.end())))) fail(ErrorCode::Conflict, out.file, "there is such a file already");
    state.files[out.file] = std::make_shared<const Bytes>(std::move(bytes));
    const auto asset = text.assetOfPath(out.file, {});
    const auto forget = [&](const auto& which) {
        auto& edits = text.edits();
        for (auto it = edits.begin(); it != edits.end();) it = which(*it) ? edits.erase(it) : it + 1;
    };
    if (target.member.empty()) {
        // The object stays, also its id, and shows the file. Its changes by hand are in there.
        auto& components = (*text.object(id))["components"];
        components["engine.Visual"]["version"] = 1;
        components["engine.Visual"]["data"]["asset"] = asset;
        forget([&](const Json& e) { return e.at("generator") == id; });
        auto& extractions = text.extractions();
        for (auto it = extractions.begin(); it != extractions.end();) it = it->at("generator") == id ? extractions.erase(it) : it + 1;
        text.dropUnusedAssets();
        out.object = id;
        return;
    }
    const auto name = text.freeName(short_);
    out.object = text.freeId(name);
    // Below the object, where the original stood.
    text.addObject(out.object, name, id, taken.place, asset);
    const auto m = taken.place.matrix();
    Json fields = Json::object();
    for (const auto& e : text.edits()) if (SceneText::names(e, id, target.member)) fields[e.at("field").get<std::string>()] = e.at("edited");
    forget([&](const Json& e) { return SceneText::names(e, id, target.member); });
    Json axes = Json::array();
    for (const auto& a : m.axis) axes.push_back({a.x, a.y, a.z});
    text.extractions().push_back({{"generator", id}, {"segments", SceneText::segments(target.member)}, {"object", out.object}, {"asset", asset},
                                  {"origin", {m.origin.x, m.origin.y, m.origin.z}}, {"axes", std::move(axes)}, {"fields", std::move(fields)}});
}

void revertTarget(Session& session, State& state, const Target& target, const std::string& field) {
    SceneText text(state);
    const auto thing = take(session.thing(target.object));
    const auto id = thing.id.text();
    const auto member = field.empty() ? target.member : memberFor(session, target, field);
    bool any = false;
    auto& edits = text.edits();
    for (auto it = edits.begin(); it != edits.end();) {
        const bool hit = field.empty() ? SceneText::under(*it, id, member) : SceneText::names(*it, id, member) && it->at("field") == field;
        it = hit ? (any = true, edits.erase(it)) : it + 1;
    }
    if (field.empty()) {
        std::vector<Json> attached;
        auto& all = text.extractions();
        for (auto it = all.begin(); it != all.end();) {
            if (!SceneText::under(*it, id, member)) {
                ++it;
                continue;
            }
            attached.push_back(*it);
            it = all.erase(it);
            any = true;
        }
        for (const auto& each : attached) text.erase(each.at("object").get<std::string>());
    }
    if (!any && field.empty() && member.empty()) {
        // A whole map that was detached, or its own place.
        for (const auto& map : session.host().scenes()) {
            if (runtime::mapObject(map.key) != thing.id || !text.object(id)) continue;
            auto& object = *text.object(id);
            SceneText::place(object, {});
            object["components"]["engine.Visual"] = {{"version", 1}, {"data", {{"asset", text.assetOfContent(map.key, {})}, {"visible", true}}}};
            any = true;
        }
    }
    if (!any) fail(ErrorCode::MissingInput, named(target) + (field.empty() ? "" : "." + field), "nothing was changed there by hand");
    text.dropUnusedAssets();
}
}  // namespace

Status SceneEditor::set(Session& session, std::vector<Change> changes) {
    return guarded([&] {
        // What a component holds can be set once the object has it.
        const auto holds = [](const Change& c) { return c.field.starts_with("component:") && !std::holds_alternative<bool>(c.value); };
        const auto rest = std::stable_partition(changes.begin(), changes.end(), [&](const Change& c) { return !holds(c); });
        const auto first = rest == changes.end() ? changes.size() : std::size_t(rest - changes.begin());
        const bool gives = std::any_of(changes.begin(), rest, [](const Change& c) { return c.field.starts_with("component:"); });
        impl_->apply(session, [impl = impl_.get(), changes = std::move(changes), first, gives](Session& s, State& state) {
            for (std::size_t i = 0; i < changes.size(); ++i) {
                if (i == first && gives) impl->refresh(s, state);
                setField(s, state, changes[i]);
            }
        });
    });
}

Status SceneEditor::erase(Session& session, const std::vector<Target>& targets) {
    return guarded([&] {
        impl_->apply(session, [targets](Session& s, State& state) {
            for (const auto& target : targets) {
                SceneText text(state);
                if (!target.member.empty()) {
                    take(s.field(target.object, target.member, "deleted"));  // It has to be there.
                    text.edit(owner(s, state, target.object), target.member, "deleted", false, true);
                    continue;
                }
                const auto thing = take(s.thing(target.object));
                const auto scenes = s.host().scenes();
                const bool map = std::any_of(scenes.begin(), scenes.end(), [&](const auto& m) { return m.scene->automatic && runtime::mapObject(m.key) == thing.id; });
                if (map) {
                    // The object stays and shows nothing, or the map would be placed again by itself.
                    auto& components = (*text.object(owner(s, state, target.object)))["components"];
                    components["engine.Visual"]["data"]["asset"] = nullptr;
                    text.dropUnusedAssets();
                } else {
                    text.erase(thing.id.text());
                }
            }
        });
    });
}

Result<std::string> SceneEditor::copy(Session& session, const Target& target, std::string name, std::optional<world::Transform> place) {
    auto id = std::make_shared<std::string>();
    if (auto error = guarded([&] {
            impl_->apply(session, [id, target, name = std::move(name), place](Session& s, State& state) { *id = copyObject(s, state, target, name, place); });
        })) return *error;
    return *id;
}

Result<SceneEditor::Detached> SceneEditor::detach(Session& session, const Target& target, std::string file) {
    auto out = std::make_shared<Detached>();
    if (auto error = guarded([&] {
            impl_->apply(session, [out, target, file = std::move(file), root = impl_->root, folder = impl_->assetsDir](Session& s, State& state) {
                *out = {{}, file, {}};
                detachObject(s, state, root, folder, target, *out);
            });
        })) return *error;
    return *out;
}

Status SceneEditor::revert(Session& session, const Target& target, const std::string& field) {
    return guarded([&] { impl_->apply(session, [target, field](Session& s, State& state) { revertTarget(s, state, target, field); }); });
}

Status SceneEditor::keep(Session& session, const Target& target, const std::string& field, bool pin) {
    return guarded([&] {
        impl_->apply(session, [target, field, pin](Session& s, State& state) {
            SceneText text(state);
            const auto id = take(s.thing(target.object)).id.text();
            const auto member = memberFor(s, target, field);
            const auto at = take(s.field(target.object, member, field));
            for (auto& e : text.edits()) {
                if (!SceneText::names(e, id, member) || e.at("field") != field) continue;
                if (at.code) e["base"] = valueJson(*at.code);
                e["pinned"] = pin;
                return;
            }
            fail(ErrorCode::MissingInput, named(target) + "." + field, "was not changed by hand");
        });
    });
}

Result<std::string> SceneEditor::add(Session& session, const Added& added) {
    auto id = std::make_shared<std::string>();
    if (auto error = guarded([&] {
            impl_->apply(session, [id, added, root = impl_->root](Session& s, State& state) {
                SceneText text(state);
                std::string asset;
                if (!added.shows.empty()) {
                    if (s.host().declares(added.shows)) asset = text.assetOfContent(added.shows, {});
                    else if (runtime::isCleanRelativePath(added.shows) && fs::is_regular_file(root / fs::path(std::u8string(added.shows.begin(), added.shows.end())))) asset = text.assetOfPath(added.shows, {});
                    else fail(ErrorCode::MissingInput, added.shows, "is neither content that a module declares nor a scene or a file of the project");
                }
                Json parent;
                if (!added.parent.empty()) parent = owner(s, state, added.parent);
                const auto short_ = added.shows.substr(added.shows.rfind('/') + 1);
                const auto name = text.freeName(!added.name.empty() ? added.name : short_.empty() ? "object" : short_.substr(0, short_.rfind('.')));
                *id = text.freeId(name);
                auto& object = text.addObject(*id, name, parent, added.place, asset);
                if (added.components.empty()) return;
                const auto components = Json::parse(added.components);
                for (const auto& [key, data] : components.items()) object["components"][key] = {{"version", 1}, {"data", data}};
            });
        })) return *error;
    return *id;
}

Status SceneEditor::addScene(Session& session, const std::string& name) {
    return guarded([&] {
        impl_->apply(session, [name, root = impl_->root](Session& s, State& state) {
            const auto path = "Scenes/" + name + ".json";
            if (name.empty() || !runtime::isCleanRelativePath(path)) fail(ErrorCode::InvalidValue, name, "a scene needs a name that a file can have");
            auto& scenes = state.project["scenes"];
            if (s.host().declares(name)) fail(ErrorCode::Conflict, name, "there is a scene or other content with this name");
            const auto id = base::sha256("haniya scene " + name + " of " + state.project.at("id").get<std::string>()).substr(0, 32);
            for (const auto& each : scenes) if (each.at("id") == id || each.at("path") == path) fail(ErrorCode::Conflict, path, "is another scene of project.haniya");
            if (fs::exists(root / base::pathOf(path))) fail(ErrorCode::Conflict, path, "a file with this name is there already");
            Json entry{{"id", id}, {"path", path}};
            if (base::pathText(base::pathOf(path).stem()) != name) entry["name"] = name;
            if (!state.project.contains("startScene")) state.project["startScene"] = scenes[0].at("id");  // Which it was as the only one.
            scenes.push_back(std::move(entry));
            const auto text = pretty({{"version", 2}, {"sceneId", id}, {"revision", 0}, {"objects", Json::array()}});
            state.files[path] = std::make_shared<const Bytes>(text.begin(), text.end());
        });
    });
}

Status SceneEditor::rename(Session& session, const Target& target, const std::string& name) {
    return guarded([&] {
        impl_->apply(session, [target, name](Session& s, State& state) {
            if (!target.member.empty()) fail(ErrorCode::Unsupported, named(target), "is named by the code");
            if (name.empty()) fail(ErrorCode::InvalidValue, target.object, "needs a name");
            SceneText text(state);
            const auto id = owner(s, state, target.object);
            for (const auto& o : text.objects()) if (o.at("name") == name && o.at("id") != id) fail(ErrorCode::Conflict, name, "another object has this name");
            (*text.object(id))["name"] = name;
        });
    });
}

Result<std::vector<content::Loss>> exportGlb(Session& session, const Target& target, const fs::path& to) {
    std::vector<content::Loss> losses;
    const auto file = session.manifest().root / to;  // Like every other path of a project, or anywhere when it is a full one.
    if (auto error = guarded([&] {
            auto taken = take(session.take(target.object, target.member));
            losses = std::move(taken.losses);
            const auto bytes = take(importers::writeGlb(taken.model, losses));
            std::error_code ec;
            fs::create_directories(file.parent_path(), ec);
            std::ofstream out(file, std::ios::binary);
            out.write(reinterpret_cast<const char*>(bytes.data()), std::streamsize(bytes.size()));
            out.close();
            if (!out) fail(ErrorCode::InvalidValue, base::pathText(file), "cannot be written");
        })) return *error;
    return losses;
}
}
