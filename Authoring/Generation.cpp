#include <haniya/authoring/Generation.hpp>
#include <cmath>

namespace haniya::authoring {
Collection::Collection(Generator generator,std::vector<Instance> instances)
    :generator_(std::move(generator)),instances_(std::move(instances)) {
    if (generator_.rule.empty() || !generator_.version)
        throw std::invalid_argument("invalid generator");
    for (std::size_t i=0;i<instances_.size();++i) {
        const auto& item=instances_[i];
        if (item.key.empty()) throw std::invalid_argument("member.key.empty");
        for (const auto& part:item.key)
            if (part.empty()) throw std::invalid_argument("member.key.empty");
        if (!offsets_.emplace(item.key,i).second)
            throw std::invalid_argument("member.key.duplicate: "+generator_.id.text());
        const auto& pose=item.pose;
        for (const auto& axis:pose.axis) for (auto x:axis)
            if (!std::isfinite(x)) throw std::invalid_argument("invalid instance basis");
        for (auto x:pose.origin)
            if (!std::isfinite(x)) throw std::invalid_argument("invalid instance position");
        if (generator_.flat && (pose.origin[2]!=0 || pose.axis[2]!=Vec3{0,0,1} ||
            pose.axis[0][2]!=0 || pose.axis[1][2]!=0))
            throw std::invalid_argument("invalid 2D instance");
    }
}

const Instance* Collection::find(const MemberRef& ref) const {
    if (ref.generator!=generator_.id) return nullptr;
    auto it=offsets_.find(ref.segments);
    return it==offsets_.end() ? nullptr : &instances_[it->second];
}

MemberRef Collection::member(std::size_t offset) const {
    return {generator_.id,instances_.at(offset).key};
}

void Collection::registerMembers(IdentityIndex& index) const {
    if (!index.exists(generator_.id)) throw std::invalid_argument("generator.missing");
    auto candidate=index;
    for (const auto& item:instances_) {
        if (!candidate.exists(item.asset)) throw std::invalid_argument("asset.missing");
        candidate.addMember({generator_.id,item.key});
    }
    index=std::move(candidate);
}
}
