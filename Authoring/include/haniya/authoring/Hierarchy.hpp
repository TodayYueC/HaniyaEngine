#pragma once
#include <haniya/authoring/Identity.hpp>
#include <haniya/schema/Registry.hpp>

namespace haniya::authoring {
using schema::Vec3;
using schema::Vec4;

struct Affine {
    bool operator==(const Affine&) const = default;
    std::array<Vec3,3> axis{{{1,0,0},{0,1,0},{0,0,1}}};
    Vec3 origin{};
    static Affine trs(Vec3 translation,Vec4 quaternion,Vec3 scale);
    Vec3 direction(Vec3 value) const;
    Affine operator*(const Affine& child) const;
    Affine inverse() const;
};

struct Node {
    bool operator==(const Node&) const = default;
    bool flat;
    std::optional<ObjectId> parent;
    Affine local;
    std::map<std::string,Target> links{};
};

using Nodes = std::map<ObjectId,Node>;
using WorldTransforms = std::map<ObjectId,Affine>;
using IdMap = std::map<ObjectId,ObjectId>;

WorldTransforms resolveHierarchy(const Nodes& nodes);
void reparent(Nodes& nodes,ObjectId child,std::optional<ObjectId> parent);
void instantiate(Nodes& destination,const Nodes& source,ObjectId root,
                 std::optional<ObjectId> parent,const IdMap& freshIds);
}
