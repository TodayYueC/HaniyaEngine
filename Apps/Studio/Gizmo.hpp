#pragma once
#include "Session.hpp"
#include "raylib.h"

namespace haniya::studio {
enum class Tool { Move, Resize };

// Coordinates here are always native viewport pixels, not window or panel pixels.
class Gizmo {
public:
    Tool tool = Tool::Move;
    bool active() const { return drag_.has_value(); }
    const Scene& view(const Session& session) const;
    bool begin(const Session& session, Vector2 pixel);
    void update(const Session& session, Vector2 pixel, bool snap);
    void finish(Session& session);
    void cancel() { drag_.reset(); }
    void draw(const Session& session, Vector2 pixel) const;
    std::string description() const;
private:
    struct Drag {
        Scene preview;
        std::size_t index;
        std::vector<std::size_t> subtree;
        int axis;
        Vector2 start;
        Vec3 value;
        Tool tool;
    };
    std::optional<Drag> drag_;
};
}
