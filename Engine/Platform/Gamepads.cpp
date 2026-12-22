#include "Gamepads.hpp"
#include <SDL3/SDL.h>
#include <algorithm>
#include <cmath>

namespace haniya::platform {
namespace gamepads {
namespace {
static_assert(int(GamepadButton::Misc6) == SDL_GAMEPAD_BUTTON_MISC6 && int(GamepadAxis::RightTrigger) == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER);

std::vector<SDL_Gamepad*>& slots() {
    static std::vector<SDL_Gamepad*> list;
    return list;
}
std::optional<std::uint32_t> slotOf(SDL_JoystickID id) {
    auto& list = slots();
    for (std::size_t i = 0; i < list.size(); ++i)
        if (list[i] && SDL_GetGamepadID(list[i]) == id) return std::uint32_t(i);
    return std::nullopt;
}
std::string nameOf(SDL_Gamepad* pad) {
    const char* name = SDL_GetGamepadName(pad);
    return name ? name : "Gamepad";
}
}  // namespace

std::optional<Event> translate(const SDL_Event& e) {
    auto& list = slots();
    switch (e.type) {
    case SDL_EVENT_GAMEPAD_ADDED: {
        if (slotOf(e.gdevice.which)) return std::nullopt;
        auto* pad = SDL_OpenGamepad(e.gdevice.which);
        if (!pad) {
            SDL_LogWarn(SDL_LOG_CATEGORY_INPUT, "cannot open gamepad: %s", SDL_GetError());
            return std::nullopt;
        }
        const auto free = std::find(list.begin(), list.end(), nullptr);
        const auto slot = std::uint32_t(free - list.begin());
        if (free == list.end()) list.push_back(pad);
        else *free = pad;
        return GamepadEvent{slot, true, nameOf(pad)};
    }
    case SDL_EVENT_GAMEPAD_REMOVED:
        if (const auto slot = slotOf(e.gdevice.which)) {
            SDL_CloseGamepad(list[*slot]);
            list[*slot] = nullptr;
            return GamepadEvent{*slot, false, {}};
        }
        return std::nullopt;
    case SDL_EVENT_GAMEPAD_AXIS_MOTION:
        if (const auto slot = slotOf(e.gaxis.which); slot && e.gaxis.axis < SDL_GAMEPAD_AXIS_COUNT)
            return GamepadAxisEvent{*slot, GamepadAxis(e.gaxis.axis), std::max(-1.0f, float(e.gaxis.value) / 32767.0f)};
        return std::nullopt;
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
    case SDL_EVENT_GAMEPAD_BUTTON_UP:
        if (const auto slot = slotOf(e.gbutton.which); slot && e.gbutton.button < SDL_GAMEPAD_BUTTON_COUNT)
            return GamepadButtonEvent{*slot, GamepadButton(e.gbutton.button), e.gbutton.down};
        return std::nullopt;
    default: return std::nullopt;
    }
}

std::vector<Event> connected() {
    std::vector<Event> out;
    const auto& list = slots();
    for (std::size_t i = 0; i < list.size(); ++i)
        if (list[i]) out.push_back(GamepadEvent{std::uint32_t(i), true, nameOf(list[i])});
    return out;
}

void close() {
    for (auto* pad : slots())
        if (pad) SDL_CloseGamepad(pad);
    slots().clear();
}
}  // namespace gamepads

bool rumble(std::uint32_t slot, const Rumble& r) {
    const auto& list = gamepads::slots();
    if (slot >= list.size() || !list[slot]) return false;
    const auto motor = [](float v) { return Uint16(std::lround(std::clamp(v, 0.0f, 1.0f) * 65535.0f)); };
    const auto ms = Uint32(std::min(double(r.seconds) * 1000.0, 4294967295.0));
    const bool body = SDL_RumbleGamepad(list[slot], motor(r.low), motor(r.high), ms);
    // Few controllers have trigger motors; missing ones only matter when they were asked for.
    const bool triggers = SDL_RumbleGamepadTriggers(list[slot], motor(r.leftTrigger), motor(r.rightTrigger), ms);
    return body || (triggers && (r.leftTrigger > 0 || r.rightTrigger > 0));
}
}
