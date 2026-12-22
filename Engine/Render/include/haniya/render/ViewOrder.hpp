#pragma once

#include <haniya/render/Frame.hpp>
#include <algorithm>
#include <tuple>
#include <vector>

namespace haniya::render {

// Extraction already orders the first view. Other 3D views, including ones the frame does not
// list, need a permutation;
// keep Frame::items intact because pick ids and resident instance slots index that order.
inline bool needsBlendOrder(const Frame& frame, const ViewItem& view) {
    return (frame.views.empty() || &view != &frame.views.front()) && frame.canvasBegin - frame.blendedBegin > 1;
}

struct BlendIndex {
    std::uint32_t index;
    float z;
};

inline std::vector<BlendIndex> blendOrderForView(const Frame& frame, const ViewItem& view) {
    const auto camera = view.world.inverse().value_or(Affine{});
    std::vector<BlendIndex> order;
    order.reserve(frame.canvasBegin - frame.blendedBegin);
    for (auto i = frame.blendedBegin; i < frame.canvasBegin; ++i) {
        const auto& item = frame.items[i];
        if (item.layers & view.lens.layers)
            order.push_back({i, camera.point((item.bounds.low + item.bounds.high) * .5f).z});
    }
    std::sort(order.begin(), order.end(), [&](BlendIndex a, BlendIndex b) {
        if (a.z != b.z) return a.z < b.z;  // Camera looks down -Z.
        const auto& x = frame.items[a.index];
        const auto& y = frame.items[b.index];
        return std::tie(x.entity.slot, x.slot, x.part) < std::tie(y.entity.slot, y.slot, y.part);
    });
    return order;
}

}  // namespace haniya::render
