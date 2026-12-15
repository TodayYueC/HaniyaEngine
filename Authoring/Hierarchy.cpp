#include <haniya/authoring/Hierarchy.hpp>
#include <cmath>

namespace haniya::authoring {
namespace {
double dot(Vec3 a,Vec3 b) {
    return a[0]*b[0]+a[1]*b[1]+a[2]*b[2];
}
Vec3 cross(Vec3 a,Vec3 b) {
    return {a[1]*b[2]-a[2]*b[1],a[2]*b[0]-a[0]*b[2],a[0]*b[1]-a[1]*b[0]};
}
void finite(const Affine& m) {
    for (auto col:m.axis) for (auto n:col)
        if (!std::isfinite(n)) throw std::invalid_argument("nonfinite basis");
    for (auto n:m.origin)
        if (!std::isfinite(n)) throw std::invalid_argument("nonfinite translation");
}

void validate(const Node& node) {
    const auto& m=node.local;
    finite(m);
    if (node.flat && (m.origin[2]!=0 || m.axis[2]!=Vec3{0,0,1} ||
                       m.axis[0][2]!=0 || m.axis[1][2]!=0))
        throw std::invalid_argument("invalid 2D transform");
    for (int i=0;i<3;++i) {
        auto a=m.axis[i], b=m.axis[(i+1)%3];
        const auto scale=std::sqrt(dot(a,a))*std::sqrt(dot(b,b));
        if (!std::isfinite(scale) || std::abs(dot(a,b))>1e-7*scale)
            throw std::invalid_argument("local shear unsupported");
    }
}
}

Affine Affine::trs(Vec3 position,Vec4 q,Vec3 scale) {
    auto [x,y,z,w]=q;
    double n=x*x+y*y+z*z+w*w;
    if (!std::isfinite(n) || std::abs(n-1)>1e-6)
        throw std::invalid_argument("invalid quaternion");
    double k=2/n;
    Affine result;
    result.axis={{{1-k*(y*y+z*z),k*(x*y+w*z),k*(x*z-w*y)},
                  {k*(x*y-w*z),1-k*(x*x+z*z),k*(y*z+w*x)},
                  {k*(x*z+w*y),k*(y*z-w*x),1-k*(x*x+y*y)}}};
    for (int i=0;i<3;++i) for(auto& v:result.axis[i]) v*=scale[i];
    result.origin=position;
    finite(result);
    return result;
}

Vec3 Affine::direction(Vec3 p) const {
    Vec3 result{};
    for (int i=0;i<3;++i) for (int j=0;j<3;++j)
        result[i]+=axis[j][i]*p[j];
    return result;
}

Affine Affine::operator*(const Affine& child) const {
    Affine result;
    for (int i=0;i<3;++i) result.axis[i]=direction(child.axis[i]);
    result.origin=direction(child.origin);
    for (int i=0;i<3;++i) result.origin[i]+=origin[i];
    finite(result);
    return result;
}

Affine Affine::inverse() const {
    const auto det=dot(axis[0],cross(axis[1],axis[2]));
    if (!std::isfinite(det) || std::abs(det)<1e-12)
        throw std::invalid_argument("singular parent transform");
    Affine result;
    for (int i=0;i<3;++i) {
        const auto row=cross(axis[(i+1)%3],axis[(i+2)%3]);
        for(int j=0;j<3;++j) result.axis[j][i]=row[j]/det;
    }
    result.origin=result.direction(origin);
    for(auto& n:result.origin) n=-n;
    finite(result);
    return result;
}

WorldTransforms resolveHierarchy(const Nodes& nodes) {
    WorldTransforms out;
    std::set<ObjectId> visiting;
    std::vector<ObjectId> chain;
    for (const auto& [key,_]:nodes) {
        auto id=key;
        while (!out.contains(id)) {
            if (!visiting.insert(id).second) throw std::invalid_argument("parent cycle: "+id.text());
            const auto& node=nodes.at(id);
            validate(node);
            chain.push_back(id);
            if (!node.parent) break;
            id=*node.parent;
            if (!nodes.contains(id) || nodes.at(id).flat!=node.flat)
                throw std::invalid_argument("missing or mismatched parent: "+id.text());
        }
        while(!chain.empty()) {
            id=chain.back();
            chain.pop_back();
            visiting.erase(id);
            const auto& node=nodes.at(id);
            out.emplace(id,node.parent ? out.at(*node.parent)*node.local : node.local);
        }
    }
    return out;
}

void reparent(Nodes& nodes,ObjectId child,std::optional<ObjectId> parent) {
    const auto world=resolveHierarchy(nodes);
    auto& node=nodes.at(child);
    if (node.parent==parent) return;
    if (parent && (!nodes.contains(*parent) || nodes.at(*parent).flat!=node.flat))
        throw std::invalid_argument("invalid parent");
    for (auto p=parent;p;p=nodes.at(*p).parent)
        if (*p==child) throw std::invalid_argument("parent cycle");
    auto candidate=node;
    candidate.parent=parent;
    candidate.local=parent ? world.at(*parent).inverse()*world.at(child) : world.at(child);
    validate(candidate);
    node=std::move(candidate);
}

void instantiate(Nodes& destination,const Nodes& source,ObjectId root,
                 std::optional<ObjectId> parent,const IdMap& freshIds) {
    resolveHierarchy(source);
    if (!source.contains(root)) throw std::invalid_argument("unknown root");
    std::map<ObjectId,std::vector<ObjectId>> children;
    for (const auto& [id,node]:source) if (node.parent) children[*node.parent].push_back(id);
    std::vector<ObjectId> order{root};
    for (std::size_t i=0;i<order.size();++i) {
        const auto& next=children[order[i]];
        order.insert(order.end(),next.begin(),next.end());
    }
    if (order.size()!=freshIds.size() || (parent && !destination.contains(*parent)))
        throw std::invalid_argument("invalid instance scope");
    auto staged=destination;
    for (auto id:order) {
        if (!freshIds.contains(id) || source.contains(freshIds.at(id)))
            throw std::invalid_argument("invalid instance map");
        auto copy=source.at(id);
        if (id==root) copy.parent=parent;
        else copy.parent=freshIds.at(*copy.parent);
        for (auto& [_,target]:copy.links) {
            auto remap=[&](ObjectId& key){
                if (freshIds.contains(key)) key=freshIds.at(key);
            };
            if (auto object=std::get_if<ObjectId>(&target)) remap(*object);
            if (auto member=std::get_if<MemberRef>(&target)) remap(member->generator);
        }
        if (!staged.emplace(freshIds.at(id),std::move(copy)).second)
            throw std::invalid_argument("duplicate instance ID");
    }
    resolveHierarchy(staged);
    destination.swap(staged);
}
}
