#pragma once
// The handles on a selected object: where they are on the screen, and what dragging one of them means.
// Only mathematics; nothing here knows of windows, scenes or files.
#include <haniya/render/Components.hpp>
#include <haniya/script/Types.hpp>
#include <optional>
#include <vector>

namespace haniya {
// A camera and the window it fills, in the units of the mouse.
struct EditView {
    struct Ray {
        base::Vec3 from, along;
    };
    struct Point {
        float x, y;
    };
    base::Affine camera;  // Looks along -Z.
    render::Lens lens;
    float width = 1, height = 1;

    Ray ray(float x, float y) const;
    std::optional<Point> screen(base::Vec3 p) const;  // None behind the camera.
    float unit(base::Vec3 p) const;                   // How long a unit of the mouse is in the world there.
};

enum class Tool { Move, Rotate, Scale };
enum class Grip { None, X, Y, Z, Whole };

struct Gizmo {
    Tool tool = Tool::Move;
    bool flat = false;    // 2D: only x and y, and turning about z.
    base::Affine at;      // Of the selected object, in the world.
    float scale = 1;      // Of the display.

    std::vector<script::DebugLine> lines(const EditView&, Grip hot) const;
    Grip under(const EditView&, float x, float y) const;
    base::Vec3 axis(Grip) const;
    float size(const EditView&) const;
    base::Vec3 end(const EditView&, Grip) const;  // Where one can take hold of it.
};

// From taking hold to letting go. What it returns is always the change since the start, so nothing adds up.
class Drag {
public:
    struct Change {
        base::Vec3 move{};
        base::Vec3 axis{0, 1, 0};
        float angle = 0;  // Radians about the axis, in the world.
        base::Vec3 scale{1, 1, 1};
    };
    // `held` is the point of the object that was grabbed.
    Drag(const EditView&, const Gizmo&, Grip, base::Vec3 held, float x, float y);
    Change to(const EditView&, float x, float y);
    Tool tool() const { return gizmo_.tool; }

private:
    float along(const EditView&, float x, float y) const;
    std::optional<base::Vec3> onPlane(const EditView&, float x, float y) const;

    Gizmo gizmo_;
    Grip grip_;
    base::Vec3 held_, normal_, from_;
    base::Vec3 side_{}, away_{};  // What a mouse unit to the right and up means when the ground is seen from its side.
    EditView::Point start_, tangent_{};  // The tangent when the ring is seen from its side.
    float begin_ = 0;
    Change last_;
};
}  // namespace haniya
