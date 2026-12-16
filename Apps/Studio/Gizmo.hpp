#pragma once
#include "Session.hpp"
#include <haniya/base/Math.hpp>
#include <imgui.h>

namespace haniya::studio {
enum class Tool { Move, Resize, Rotate };

// Coordinates here are always native viewport pixels, not window or panel pixels.
class Gizmo {
public:
    Tool tool = Tool::Move;
    float displayScale = 1;
    int rotationAxis = 2; // World X/Y/Z; flat selections always use Z.
    bool active() const { return drag_.has_value(); }
    const Scene& view(const Session& session) const;
    bool begin(const Session& session, ImVec2 pixel, bool direct = false);
    void update(const Session& session, ImVec2 pixel, bool snap);
    void finish(Session& session);
    void cancel() { drag_.reset(); }
    void draw(const Session& session, ImVec2 origin, ImVec2 pixel) const;
    std::string description() const;
private:
    struct Drag {
        Scene preview;
        std::size_t index;
        std::vector<std::size_t> subtree;
        int axis;
        ImVec2 start;
        Vec3 value;
        Tool tool;
        Vec3 parentRotation{};
        float angle = 0;
        bool ground = false;
        std::optional<base::Vec3> grab{};
    };
    std::optional<Drag> drag_;
};
}
