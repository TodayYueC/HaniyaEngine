#pragma once
#include <haniya/base/Id.hpp>
#include <map>
#include <vector>
#include <set>
#include <random>
#include <stdexcept>

namespace haniya::authoring {
using base::AssetId;
using base::ObjectId;
using base::SceneId;
using base::ProjectId;

// The owner supplies entropy. The catalog checks collisions on insertion.
template<class Id, std::uniform_random_bit_generator Source>
Id generateId(Source& source) {
    std::uniform_int_distribution<unsigned> digit(0,15);
    std::string text(32,'0');
    for (unsigned attempt=0;attempt<8;++attempt) {
        for (auto& c:text) c="0123456789abcdef"[digit(source)];
        if (auto id=Id::decode(text)) return *id;
    }
    throw std::runtime_error("id.generation.failed");
}

struct MemberRef {
    ObjectId generator;
    std::vector<std::string> segments;
    auto operator<=>(const MemberRef&) const = default;
};

using Target = std::variant<SceneId,ObjectId,AssetId,MemberRef>;
enum class Strength { Weak, Strong };
struct Reference {
    ObjectId owner;
    std::string field;
    Target target;
    Strength strength;
};

// One index per authoring snapshot. Resolve references after all nodes are known.
class IdentityIndex {
public:
    explicit IdentityIndex(ProjectId id): project_(id) {}
    ProjectId project() const { return project_; }
    void addScene(SceneId id);
    void addObject(SceneId scene, ObjectId id, std::string displayName);
    void addAsset(AssetId id, std::string path);
    void moveAsset(AssetId id, std::string path);
    void addMember(MemberRef ref);
    void alias(std::string name, AssetId id);
    AssetId resolveAlias(const std::string& name) const;
    const std::string& path(AssetId id) const;
    void bind(Reference ref);
    bool exists(const Target& target) const;
    std::vector<ObjectId> users(const Target& target) const;
    std::vector<Reference> unresolved() const;
    void validate() const;
private:
    ProjectId project_;
    std::set<SceneId> scenes_;
    std::map<ObjectId,std::pair<SceneId,std::string>> objects_;
    std::map<AssetId,std::string> assets_;
    std::map<std::string,AssetId> paths_, aliases_;
    std::set<MemberRef> members_;
    std::map<Target,std::vector<Reference>> incoming_;
    std::set<std::pair<ObjectId,std::string>> fields_;
};
}
