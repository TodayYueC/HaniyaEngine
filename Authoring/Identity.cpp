#include <haniya/authoring/Identity.hpp>
#include <type_traits>

namespace haniya::authoring {
namespace {
void require(bool ok, const std::string& message) {
    if (!ok) throw std::invalid_argument(message);
}

std::string pathKey(std::string path) {
    require(!path.empty() && path.find_first_of("\\:")==std::string::npos &&
            path.find('\0')==std::string::npos,"asset.path.invalid");
    for (std::size_t i=0;;) {
        const auto end=path.find('/',i);
        const auto part=path.substr(i,end-i);
        require(!part.empty() && part.back()!='.' && part.back()!=' ',"asset.path.invalid");
        if (end==std::string::npos) break;
        i=end+1;
    }
    for (char& c:path) if (c>='A' && c<='Z') c=char(c-'A'+'a');
    return path;
}
}

void IdentityIndex::addScene(SceneId id) {
    require(scenes_.insert(id).second,"scene.id.duplicate");
}

void IdentityIndex::addObject(SceneId scene, ObjectId id, std::string name) {
    require(scenes_.contains(scene),"scene.missing");
    require(objects_.emplace(id,std::make_pair(scene,std::move(name))).second,"object.id.duplicate");
}

void IdentityIndex::addAsset(AssetId id, std::string path) {
    const auto key=pathKey(path);
    require(!assets_.contains(id),"asset.id.duplicate");
    require(!paths_.contains(key),"asset.path.duplicate");
    assets_.emplace(id,std::move(path));
    paths_.emplace(key,id);
}

void IdentityIndex::moveAsset(AssetId id, std::string path) {
    const auto key=pathKey(path);
    auto& old=assets_.at(id);
    const auto prev=pathKey(old);
    if (key!=prev) {
        require(paths_.emplace(key,id).second,"asset.path.duplicate");
        paths_.erase(prev);
    }
    old=std::move(path);
}

void IdentityIndex::addMember(MemberRef ref) {
    require(objects_.contains(ref.generator),"generator.missing");
    require(!ref.segments.empty(),"member.key.empty");
    for (const auto& segment:ref.segments) require(!segment.empty(),"member.key.empty");
    require(members_.insert(std::move(ref)).second,"member.key.duplicate");
}

void IdentityIndex::alias(std::string name, AssetId id) {
    require(assets_.contains(id),"asset.missing");
    require(!name.empty() && aliases_.emplace(std::move(name),id).second,"alias.invalid");
}

AssetId IdentityIndex::resolveAlias(const std::string& name) const { return aliases_.at(name); }
const std::string& IdentityIndex::path(AssetId id) const { return assets_.at(id); }

void IdentityIndex::bind(Reference ref) {
    require(objects_.contains(ref.owner),"owner.missing");
    require(!ref.field.empty() && fields_.emplace(ref.owner,ref.field).second,"field.invalid");
    incoming_[ref.target].push_back(std::move(ref));
}

bool IdentityIndex::exists(const Target& target) const {
    return std::visit([&](const auto& id){
        using T=std::decay_t<decltype(id)>;
        if constexpr (std::is_same_v<T,SceneId>) return scenes_.contains(id);
        else if constexpr (std::is_same_v<T,ObjectId>) return objects_.contains(id);
        else if constexpr (std::is_same_v<T,AssetId>) return assets_.contains(id);
        else return members_.contains(id);
    },target);
}

std::vector<ObjectId> IdentityIndex::users(const Target& target) const {
    std::set<ObjectId> ids;
    if (auto it=incoming_.find(target);it!=incoming_.end())
        for (const auto& ref:it->second) ids.insert(ref.owner);
    return {ids.begin(),ids.end()};
}

std::vector<Reference> IdentityIndex::unresolved() const {
    std::vector<Reference> missing;
    for (const auto& [target,refs]:incoming_)
        if (!exists(target)) missing.insert(missing.end(),refs.begin(),refs.end());
    return missing;
}

void IdentityIndex::validate() const {
    for (const auto& ref:unresolved()) if (ref.strength==Strength::Strong)
        throw std::invalid_argument("reference.missing: "+ref.owner.text()+"."+ref.field);
}
}
