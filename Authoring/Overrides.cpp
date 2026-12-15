#include <haniya/authoring/Overrides.hpp>

namespace haniya::authoring {
namespace {
const schema::Value* lookup(const Collection& collection,const FieldRef& field) {
    const auto* item=collection.find(field.member);
    if (!item) return nullptr;
    const auto it=item->fields.find(field.name);
    return it==item->fields.end() ? nullptr : &it->second;
}
}

void Overrides::set(const Collection& collection,FieldRef field,schema::Value value,bool pinned) {
    const auto* base=lookup(collection,field);
    if (!base || extracted_.contains(field.member) || base->index()!=value.index())
        throw std::invalid_argument("override.invalid: "+field.name);
    if (!pinned && value==*base) edits_.erase(field);
    else edits_.insert_or_assign(std::move(field),Override{*base,std::move(value),pinned});
}

std::vector<Conflict> Overrides::reconcile(const Collection& next) {
    std::vector<Conflict> conflicts;
    auto merged=edits_;
    for (const auto& [key,edit]:edits_) {
        if (key.member.generator!=next.generator().id) continue;
        const auto* value=lookup(next,key);
        if (!value || value->index()!=edit.base.index()) {
            conflicts.push_back({key,edit,value?std::optional{*value}:std::nullopt});
        } else if (*value==edit.edited) {
            if (edit.pinned) merged.at(key).base=*value;
            else merged.erase(key);
        } else if (*value!=edit.base) {
            conflicts.push_back({key,edit,*value});
        }
    }
    if (conflicts.empty()) edits_.swap(merged);
    return conflicts;
}

void Overrides::keep(const Collection& next,const FieldRef& key) {
    auto edit=edits_.at(key);
    set(next,key,edit.edited,edit.pinned);
}

void Overrides::rebind(const Collection& next,const FieldRef& key,MemberRef target) {
    auto edit=edits_.at(key);
    FieldRef dest{std::move(target),key.name};
    if (edits_.contains(dest)) throw std::invalid_argument("override.destination.occupied");
    set(next,dest,edit.edited,edit.pinned);
    edits_.erase(key);
}

Instance Overrides::effective(const Collection& collection,const MemberRef& member) const {
    auto item=collection.find(member);
    if (!item || extracted_.contains(member)) throw std::invalid_argument("member.unavailable");
    auto result=*item;
    for (auto it=edits_.lower_bound({member,{}});it!=edits_.end() && it->first.member==member;++it) {
        const auto& edit=it->second;
        auto& value=result.fields.at(it->first.name);
        if (value!=edit.base) throw std::invalid_argument("override.conflict");
        value=edit.edited;
    }
    return result;
}

void Overrides::extract(const Collection& collection,const MemberRef& member,ObjectId id,Nodes& nodes) {
    auto instance=effective(collection,member);
    if (!nodes.contains(member.generator) || nodes.contains(id) ||
        nodes.at(member.generator).flat!=collection.generator().flat)
        throw std::invalid_argument("extraction.invalid");
    auto staged=nodes;
    staged.emplace(id,Node{collection.generator().flat,member.generator,instance.pose,
                           {{"asset",instance.asset}}});
    for (auto& [_,node]:staged) for (auto& [field,target]:node.links)
        if (const auto* ref=std::get_if<MemberRef>(&target);ref && *ref==member) target=id;
    resolveHierarchy(staged);
    extracted_.emplace(member,Extracted{id,std::move(instance)});
    std::erase_if(edits_,[&](const auto& pair){return pair.first.member==member;});
    nodes.swap(staged);
}
}
