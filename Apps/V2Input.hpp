#pragma once
// Translates haniya::platform::Event into script::InputState, clearing held state on focus loss.
#include <haniya/platform/Window.hpp>
#include <haniya/script/Types.hpp>

namespace haniya {

struct V2InputPoll {
    bool quit = false;
    bool resized = false;
};

inline void syncWindowMetrics(script::InputState& state, const platform::Window& window) {
    state.width = window.pixelWidth();
    state.height = window.pixelHeight();
    state.logicalWidth = window.logicalWidth();
    state.logicalHeight = window.logicalHeight();
    state.dpiScale = window.displayScale();
}

inline V2InputPoll applyPlatformEvent(script::InputState& state, const platform::Event& event) {
    V2InputPoll out{};
    if (std::holds_alternative<platform::QuitEvent>(event) || std::holds_alternative<platform::CloseEvent>(event)) {
        out.quit = true;
        return out;
    }
    if (const auto* r = std::get_if<platform::ResizeEvent>(&event)) {
        state.width = r->width;
        state.height = r->height;
        out.resized = true;
    } else if (const auto* ds = std::get_if<platform::DisplayScaleEvent>(&event)) {
        if (ds->scale > 0.0f) state.dpiScale = ds->scale;
    } else if (const auto* f = std::get_if<platform::FocusEvent>(&event)) {
        if (!f->focused) state.clearOnFocusLost();
        else state.focused = true;
    } else if (const auto* m = std::get_if<platform::MinimizeEvent>(&event)) {
        if (m->minimized) state.clearOnFocusLost();
    } else if (const auto* k = std::get_if<platform::KeyEvent>(&event)) {
        if (k->scancode < script::InputState::keyCount) {
            if (k->down) {
                if (!state.keysDown[k->scancode] && !k->repeat) state.keysPressed[k->scancode] = 1;
                state.keysDown[k->scancode] = 1;
            } else {
                if (state.keysDown[k->scancode]) state.keysReleased[k->scancode] = 1;
                state.keysDown[k->scancode] = 0;
            }
        }
    } else if (const auto* mm = std::get_if<platform::MouseMoveEvent>(&event)) {
        state.mouseX = mm->x;
        state.mouseY = mm->y;
        state.mouseDx += mm->dx;
        state.mouseDy += mm->dy;
    } else if (const auto* mb = std::get_if<platform::MouseButtonEvent>(&event)) {
        const auto btn = static_cast<std::size_t>(mb->button);
        state.mouseX = mb->x;
        state.mouseY = mb->y;
        if (btn < script::InputState::mouseButtonCount) {
            if (mb->down) {
                if (!state.mouseDown[btn]) state.mousePressed[btn] = 1;
                state.mouseDown[btn] = 1;
            } else {
                if (state.mouseDown[btn]) state.mouseReleased[btn] = 1;
                state.mouseDown[btn] = 0;
            }
        }
    } else if (const auto* w = std::get_if<platform::WheelEvent>(&event)) {
        state.wheelX += w->x;
        state.wheelY += w->y;
    } else if (const auto* t = std::get_if<platform::TextEvent>(&event)) {
        state.text += t->utf8;
    }
    return out;
}

}  // namespace haniya
