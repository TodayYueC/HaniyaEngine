#pragma once
// Translates haniya::platform::Event into script::InputState, clearing held state on focus loss.
#include <haniya/platform/Window.hpp>
#include <haniya/script/Types.hpp>
#include <algorithm>

namespace haniya {

struct V2InputPoll {
    bool quit = false;
    bool system = false;  // Call syncSystem.
    bool resized = false;
};

inline void syncWindowMetrics(script::InputState& state, const platform::Window& window) {
    state.width = window.pixelWidth();
    state.height = window.pixelHeight();
    state.logicalWidth = window.logicalWidth();
    state.logicalHeight = window.logicalHeight();
    state.dpiScale = window.displayScale();
    state.mouseLocked = window.mouseLocked();
    state.fullscreen = window.fullscreen();
    state.textInput = window.textInput();
}

// Asked again only when the system says that something changed.
inline void syncSystem(script::InputState& state, const platform::Window& window) {
    state.system.language = platform::preferredLanguage();
    state.system.displays.clear();
    for (auto& d : platform::displays()) state.system.displays.push_back({std::move(d.name), d.x, d.y, d.width, d.height, d.refreshRate, d.scale});
    state.system.display = window.display();
}

inline void applyGamepad(script::InputState& state, const platform::GamepadEvent& e) {
    if (state.gamepads.size() <= e.slot) state.gamepads.resize(e.slot + 1);
    auto& pad = state.gamepads[e.slot];
    pad = {};
    pad.connected = e.connected;
    pad.name = e.name;
}
inline void applyGamepadButton(script::GamepadState& pad, std::uint32_t button, bool down) {
    const std::uint32_t bit = 1u << button;
    if (down && !(pad.down & bit)) pad.pressed |= bit;
    if (!down && (pad.down & bit)) pad.released |= bit;
    pad.down = down ? pad.down | bit : pad.down & ~bit;
}
inline void applyTouch(script::InputState& state, const platform::TouchEvent& e) {
    using Phase = script::TouchState::Phase;
    auto it = std::find_if(state.touches.begin(), state.touches.end(),
                           [&](const auto& t) { return t.id == e.id && t.phase != Phase::Ended && !t.lifted; });
    if (it == state.touches.end()) {
        if (e.phase == platform::TouchPhase::Ended) return;  // Began before the window lost focus.
        state.touches.push_back({e.id, e.x, e.y, 0, 0, e.pressure, Phase::Began});
        return;
    }
    it->x = e.x;
    it->y = e.y;
    it->dx += e.dx;
    it->dy += e.dy;
    it->pressure = e.pressure;
    if (e.phase == platform::TouchPhase::Ended) {
        if (it->phase == Phase::Began) it->lifted = true;  // Shorter than a step: show both ends in turn.
        else it->phase = Phase::Ended;
    } else if (it->phase == Phase::Held) {
        it->phase = Phase::Moved;
    }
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
        state.composition.reset();
    } else if (const auto* c = std::get_if<platform::CompositionEvent>(&event)) {
        if (c->utf8.empty()) state.composition.reset();
        else state.composition = script::Composition{c->utf8, c->cursor, c->length};
    } else if (std::holds_alternative<platform::DisplaysEvent>(event) || std::holds_alternative<platform::LocaleEvent>(event)) {
        out.system = true;
    } else if (const auto* gp = std::get_if<platform::GamepadEvent>(&event)) {
        applyGamepad(state, *gp);
    } else if (const auto* ga = std::get_if<platform::GamepadAxisEvent>(&event)) {
        if (ga->slot < state.gamepads.size()) state.gamepads[ga->slot].axes[std::size_t(ga->axis)] = ga->value;
    } else if (const auto* gb = std::get_if<platform::GamepadButtonEvent>(&event)) {
        if (gb->slot < state.gamepads.size()) applyGamepadButton(state.gamepads[gb->slot], std::uint32_t(gb->button), gb->down);
    } else if (const auto* touch = std::get_if<platform::TouchEvent>(&event)) {
        applyTouch(state, *touch);
    }
    return out;
}

}  // namespace haniya
