#pragma once

#include <haniya/render/Frame.hpp>
#include <algorithm>
#include <tuple>
#include <vector>

namespace haniya::render {

// How far things are for the order of blended ones: along the look of the camera, not as a distance to it. What lies in
// front in a 2D game then stays in front wherever it is on the screen.
struct ViewDepth {
    Vec3 forward;
    explicit ViewDepth(const Affine& camera) : forward(camera.direction({0, 0, -1})) {}
    float operator()(const Bounds& bounds) const { return base::dot((bounds.low + bounds.high) * .5f, forward); }
};

// Extraction already orders the first view. Other 3D views, including ones the frame does not
// list, need a permutation;
// keep Frame::items intact because pick ids and resident instance slots index that order.
inline bool needsBlendOrder(const Frame& frame, const ViewItem& view) {
    return (frame.views.empty() || &view != &frame.views.front()) && frame.canvasBegin - frame.blendedBegin > 1;
}

struct BlendIndex {
    std::uint32_t index;
    float depth;
};

inline std::vector<BlendIndex> blendOrderForView(const Frame& frame, const ViewItem& view) {
    const ViewDepth depth(view.world);
    std::vector<BlendIndex> order;
    order.reserve(frame.canvasBegin - frame.blendedBegin);
    for (auto i = frame.blendedBegin; i < frame.canvasBegin; ++i) {
        const auto& item = frame.items[i];
        if (item.layers & view.lens.layers)
            order.push_back({i, depth(item.bounds)});
    }
    std::sort(order.begin(), order.end(), [&](BlendIndex a, BlendIndex b) {
        if (a.depth != b.depth) return a.depth > b.depth;
        const auto& x = frame.items[a.index];
        const auto& y = frame.items[b.index];
        return std::tie(x.entity.slot, x.slot, x.part) < std::tie(y.entity.slot, y.slot, y.part);
    });
    return order;
}

}  // namespace haniya::render
