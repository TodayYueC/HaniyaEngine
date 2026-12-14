#pragma once
#include "Ui.hpp"

namespace haniya::studio {
// The OpenGL context belongs to raylib. The editor alone owns an ImGui context.
class Platform {
public:
    Platform();
    ~Platform();
    Platform(const Platform&) = delete;
    void begin(bool snapshot = false);
    void render();
private:
    int cursor_ = -1;
};
}
