#include "Session.hpp"
#include "Engine/Hierarchy.hpp"
#include "Engine/Script.hpp"
#include "Tools/AssetManifest.hpp"
#include <map>
#include <set>

namespace haniya::studio {
namespace {
using Json = nlohmann::json;

Json differences(const Scene& original, const Scene& proposed) {
    const auto a = serialize(original), b = serialize(proposed);
    std::map<std::string,const Json*> before, after;
    for (const auto& item : a.at("entities")) before[item.at("id").get<std::string>()] = &item;
    for (const auto& item : b.at("entities")) after[item.at("id").get<std::string>()] = &item;
    auto changes = Json::array();
    auto compare = [&](const Json& id,const Json& left,const Json& right) {
        std::set<std::string> keys;
        for (const auto& p : left.items()) keys.insert(p.key());
        for (const auto& p : right.items()) keys.insert(p.key());
        for (const auto& k : keys) {
            if (k=="revision" || k=="entities") continue;
            const auto from = left.value(k,Json(nullptr)), to = right.value(k,Json(nullptr));
            if (from != to) changes.push_back({{"id",id},{"field",k},{"from",from},{"to",to}});
        }
    };
    compare(nullptr,a,b);
    for (const auto& [id,item] : before) {
        if (auto it = after.find(id); it != after.end()) compare(id,*item,*it->second);
        else changes.push_back({{"id",id},{"field","entity"},{"from",*item},{"to",nullptr}});
    }
    for (const auto& [id,item] : after)
        if (!before.contains(id)) changes.push_back({{"id",id},{"field","entity"},{"from",nullptr},{"to",*item}});
    if (changes.empty() && a.at("entities") != b.at("entities"))
        changes.push_back({{"id",nullptr},{"field","drawOrder"}});
    return changes;
}

void fields(const Json& item, std::initializer_list<const char*> allowed) {
    if (!item.is_object()) throw std::invalid_argument("expected an object");
    for (auto& p : item.items()) {
        if (std::find(allowed.begin(),allowed.end(),p.key()) == allowed.end())
            throw std::invalid_argument("unknown field: "+p.key());
    }
}
}

Json Session::compareSnapshot(Scene original) {
    if (dirty()) throw std::invalid_argument("compare against a saved scene");
    auto changes = differences(original,scene());
    if (changes.empty()) return {};
    const auto previous = original.revision;
    loadScript(original,file_);
    inspectAssets(original,file_);
    undo_.push_back({std::move(original),{},++serial_});
    if (undo_.size()>64) undo_.pop_front();
    redo_.clear();
    return {{"external",true},{"baseRevision",previous},{"revision",diskRevision_},
            {"changes",std::move(changes)}};
}

Json Session::receiveDisk(Scene incoming) {
    if (isDiskSnapshot(incoming)) return {};
    const auto previous = diskRevision_;
    const bool hadLocal = dirty();
    auto changes = differences(scene(),incoming);
    inspectAssets(incoming,file_);
    auto content = std::make_shared<const std::string>(serialize(incoming).dump());
    const auto revision = incoming.revision;
    if (!changes.empty()) {
        auto selection = selected();
        if (std::none_of(incoming.entities.begin(),incoming.entities.end(),
                         [&](const Entity& e){return e.id==selection;})) selection.clear();
        if (prepareAssets) prepareAssets(incoming);
        undo_.push_back(std::move(current_));
        if (undo_.size()>64) undo_.pop_front();
        redo_.clear();
        current_ = {std::move(incoming),std::move(selection),++serial_};
        rebuild();
    }
    diskRevision_ = current_.scene.revision = view_.revision = revision;
    diskContent_ = std::move(content);
    saved_ = current_.serial;
    if (changes.empty()) return {};
    return {{"external",true},{"hadLocal",hadLocal},{"baseRevision",previous},
            {"revision",revision},{"changes",std::move(changes)}};
}

Json Session::rehearse(const Json& request, const Scene* base) {
    fields(request,{"revision","actions"});
    if (base && serialize(*base) != serialize(scene()))
        throw std::invalid_argument("feedback is stale: local scene differs from the annotated snapshot");
    if ((!base && dirty()) || !request.at("revision").is_number_integer() ||
        request.at("revision") != (base ? scene().revision : diskRevision_))
        throw std::invalid_argument("proposal revision conflict; start from the saved scene");
    const auto& actions = request.at("actions");
    if (!actions.is_array() || actions.empty() || actions.size()>512)
        throw std::invalid_argument("expected 1..512 actions");
    Session staged(*this);
    staged.prepareAssets = {};
    staged.undo_.clear();
    staged.redo_.clear();
    staged.select("");
    Json queries = Json::array();
    for (std::size_t i = 0; i < actions.size(); ++i) {
        const auto& action = actions.at(i);
        try {
            const auto op = action.at("op").get<std::string>();
            if (op == "select") {
                fields(action,{"op","id"});
                staged.select(action.at("id").get<std::string>());
            } else if (op == "create") {
                fields(action,{"op","kind"});
                staged.add(action.at("kind").get<std::string>());
            } else if (op == "undo" || op == "redo") {
                fields(action,{"op"});
                if (op=="undo" ? !staged.canUndo() : !staged.canRedo())
                    throw std::invalid_argument("no history for "+op);
                if (op=="undo") staged.undo(); else staged.redo();
            } else if (op == "camera") {
                staged.commit(action,staged.selected());
            } else {
                if (!staged.selection()) throw std::invalid_argument("select or create an entity first");
                if (op == "set") {
                    fields(action,{"op","changes"});
                    staged.change(action.at("changes"));
                } else if (op == "reparent") {
                    fields(action,{"op","parent"});
                    staged.reparent(action.at("parent").is_null() ? "" : action.at("parent").get<std::string>());
                } else {
                    fields(action,{"op"});
                    if (op=="duplicate") staged.duplicate();
                    else if (op=="delete") staged.remove();
                    else if (op=="inspect") {
                        const auto index = std::size_t(staged.selection()-staged.scene().entities.data());
                        const auto& e = staged.view().entities[index];
                        queries.push_back({{"action",i},{"entity",serialize(staged.scene()).at("entities").at(index)},
                                           {"worldPosition",e.position},{"worldRotation",e.rotation}});
                    } else throw std::invalid_argument("unknown action: "+op);
                }
            }
        } catch (const std::exception& error) {
            throw std::invalid_argument("actions["+std::to_string(i)+"]: "+error.what());
        }
    }
    auto changes = differences(scene(),staged.scene());
    if (!changes.empty()) {
        staged.current_.scene.revision = diskRevision_+1;
        inspectAssets(staged.scene(),file_);
        prepare(staged.scene());
        undo_.push_back(std::move(current_));
        if (undo_.size()>64) undo_.pop_front();
        redo_.clear();
        current_ = std::move(staged.current_);
        current_.serial = ++serial_;
        rebuild();
    } else select(staged.selected());
    return {{"baseRevision",diskRevision_},{"revision",scene().revision},{"selected",selected()},
            {"changes",std::move(changes)},{"queries",std::move(queries)}};
}
}
