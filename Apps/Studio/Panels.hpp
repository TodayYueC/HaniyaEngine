#pragma once
#include "Gizmo.hpp"
#include "Apps/Window.hpp"
#include <algorithm>

namespace haniya::studio {
inline constexpr int canvasW = 1440, canvasH = 768;
inline constexpr Rectangle viewport{218,100,width,height};

struct CanvasFit {
    float scale;
    Rectangle dest;
    CanvasFit(int w, int h)
        : scale(std::min(float(w)/canvasW,float(h)/canvasH)),
          dest{(w-canvasW*scale)/2,(h-canvasH*scale)/2,canvasW*scale,canvasH*scale} {}
    Vector2 local(Vector2 p) const {
        if (scale <= 0) return {-1,-1};
        return {(p.x-dest.x)/scale,(p.y-dest.y)/scale};
    }
};

enum class Op { None, Play, Save, Undo, Redo, Select, Create, Clone, Delete,
                Adjust, Color, Parent, Detach, Body, Discard, Cancel, Projection, Focus, Move, Resize, Rotate };
struct Action {
    Op op = Op::None;
    std::string value{};
    int axis = 0, sign = 0;
};
class Panels {
public:
    Panels();
    ~Panels();
    Panels(const Panels&) = delete;
    Action draw(const Session& session, Texture2D image, Vector2 pointer, const std::string& file,
                const std::string& status, bool playing, bool closing, bool click, Tool tool = Tool::Move);
private:
    Font font_{};
    int scroll_ = 0;
    std::string previous_;
    Vector2 pointer_{};
    bool clicked_ = false;
    Action result_;
    void text(int x, int y, const char* label, Color color, int size = 16) const;
    void button(int x, int y, int w, const char* label, Action action, bool enabled = true,
                bool primary = false);
    void hierarchy(const Session& session, bool interactive);
    void inspector(const Session& session);
};
}
