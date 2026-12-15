#pragma once
#include <haniya/authoring/Hierarchy.hpp>
#include <span>

namespace haniya::authoring {
using MemberKey = std::vector<std::string>;
struct Generator {
    bool operator==(const Generator&) const = default;
    ObjectId id;
    std::string rule;
    unsigned version;
    std::uint64_t seed;
    schema::Values parameters;
    bool flat;
};

struct Instance {
    bool operator==(const Instance&) const = default;
    MemberKey key;
    AssetId asset;
    Affine pose;
    schema::Values fields;
};

class Collection {
public:
    bool operator==(const Collection&) const = default;
    Collection(Generator generator,std::vector<Instance> instances);
    const Generator& generator() const { return generator_; }
    std::span<const Instance> instances() const { return instances_; }
    const Instance* find(const MemberRef& ref) const;
    MemberRef member(std::size_t offset) const;
    void registerMembers(IdentityIndex& index) const;
private:
    Generator generator_;
    std::vector<Instance> instances_;
    std::map<MemberKey,std::size_t> offsets_;
};
}
