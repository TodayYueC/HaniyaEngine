#pragma once
// JSON forms of input, window requests and sounds for the v2 observation command.
#include "Fields.hpp"
#include "V2Input.hpp"
#include <haniya/systems/Audio.hpp>
#include <nlohmann/json.hpp>
#include <stdexcept>

namespace haniya::v2input {
using Json = nlohmann::json;

// "gamepads": [{ "name", "axes": [leftX, leftY, rightX, rightY, leftTrigger, rightTrigger], "buttons": [0, 11] } | null].
// The list replaces every slot; null or a missing entry is a controller that is not connected.
inline void gamepads(const Json& list, script::InputState& in) {
    const auto slots = std::max(in.gamepads.size(), list.size());
    in.gamepads.resize(slots);
    for (std::size_t slot = 0; slot < slots; ++slot) {
        const bool present = slot < list.size() && !list.at(slot).is_null();
        auto& pad = in.gamepads[slot];
        if (!present || !pad.connected) applyGamepad(in, {std::uint32_t(slot), present, "Gamepad"});
        if (!present) continue;
        const auto& item = list.at(slot);
        onlyFields(item, "input.gamepads", {"name", "axes", "buttons"});
        pad.name = item.value("name", pad.name);
        if (item.contains("axes")) {
            const auto axes = item.at("axes").get<std::vector<float>>();
            if (axes.size() > pad.axes.size()) throw std::invalid_argument("a gamepad has 6 axes");
            std::copy(axes.begin(), axes.end(), pad.axes.begin());
        }
        if (item.contains("buttons")) {
            std::uint32_t down = 0;
            for (const auto& b : item.at("buttons")) {
                const auto button = b.get<std::uint32_t>();
                if (button > std::uint32_t(platform::GamepadButton::Misc6)) throw std::invalid_argument("gamepad button must be 0..25");
                down |= 1u << button;
            }
            for (std::uint32_t b = 0; b < 32; ++b) applyGamepadButton(pad, b, (down >> b) & 1u);
        }
    }
}

// "touches": [{ "id", "x", "y", "pressure" }] lists the fingers down now; a finger that is gone has ended.
inline void touches(const Json& list, script::InputState& in) {
    using Phase = script::TouchState::Phase;
    std::vector<std::uint64_t> down;
    for (const auto& item : list) {
        onlyFields(item, "input.touches", {"id", "x", "y", "pressure"});
        platform::TouchEvent e{item.at("id").get<std::uint64_t>(), platform::TouchPhase::Moved, item.at("x").get<float>(),
                               item.at("y").get<float>(), 0, 0, item.value("pressure", 1.0f)};
        down.push_back(e.id);
        for (const auto& t : in.touches)
            if (t.id == e.id && t.phase != Phase::Ended) { e.dx = e.x - t.x; e.dy = e.y - t.y; }
        applyTouch(in, e);
    }
    const auto known = in.touches;
    for (const auto& t : known)
        if (t.phase != Phase::Ended && std::find(down.begin(), down.end(), t.id) == down.end())
            applyTouch(in, {t.id, platform::TouchPhase::Ended, t.x, t.y, 0, 0, 0});
}

inline void apply(const Json& op, script::InputState& in, bool& hasMouse) {
    if (op.contains("focus") && !op.at("focus").get<bool>()) {
        in.clearOnFocusLost();
    } else {
        if (op.contains("focus")) in.focused = op.at("focus").get<bool>();
        if (op.contains("keysDown")) {
            std::array<std::uint8_t, script::InputState::keyCount> next{};
            for (const auto& k : op.at("keysDown")) {
                const auto named = k.is_string() ? script::keyNamed(k.get<std::string>()) : std::nullopt;
                if (!named && !k.is_number_integer()) throw std::invalid_argument("keysDown expects scancodes or names such as \"KeyW\", not " + k.dump());
                const auto code = named ? std::int64_t(*named) : k.get<std::int64_t>();
                if (code < 0 || code >= static_cast<std::int64_t>(script::InputState::keyCount))
                    throw std::invalid_argument("scancode out of range");
                next[static_cast<std::size_t>(code)] = 1;
            }
            for (std::size_t i = 0; i < script::InputState::keyCount; ++i) {
                if (!in.keysDown[i] && next[i]) in.keysPressed[i] = 1;
                if (in.keysDown[i] && !next[i]) in.keysReleased[i] = 1;
            }
            in.keysDown = next;
        }
        if (op.contains("mouse")) {
            const float mx = op.at("mouse").at(0).get<float>();
            const float my = op.at("mouse").at(1).get<float>();
            if (hasMouse) { in.mouseDx += mx - in.mouseX; in.mouseDy += my - in.mouseY; }
            in.mouseX = mx;
            in.mouseY = my;
            hasMouse = true;
        }
        if (op.contains("mouseDown")) {
            std::array<std::uint8_t, script::InputState::mouseButtonCount> next{};
            for (const auto& b : op.at("mouseDown")) {
                const auto names = script::mouseButtonNames();
                const auto btn = b.is_string() ? (std::ranges::find(names, b.get<std::string>()) - names.begin()) % std::ptrdiff_t(names.size()) + 1
                               : b.is_number_integer() ? b.get<std::int64_t>() : 0;
                if (btn < 1 || btn >= static_cast<std::int64_t>(script::InputState::mouseButtonCount))
                    throw std::invalid_argument(std::string("mouseDown: ") + script::mouseButtonHelp);
                next[static_cast<std::size_t>(btn)] = 1;
            }
            for (std::size_t i = 0; i < script::InputState::mouseButtonCount; ++i) {
                if (!in.mouseDown[i] && next[i]) in.mousePressed[i] = 1;
                if (in.mouseDown[i] && !next[i]) in.mouseReleased[i] = 1;
            }
            in.mouseDown = next;
        }
        if (op.contains("wheel")) {
            in.wheelX += op.at("wheel").at(0).get<float>();
            in.wheelY += op.at("wheel").at(1).get<float>();
        }
        if (op.contains("text")) {
            in.text += op.at("text").get<std::string>();
            in.composition.reset();
        }
        if (op.contains("composition")) {
            const auto& c = op.at("composition");
            in.composition.reset();
            if (!c.is_null()) in.composition = script::Composition{c.at("text").get<std::string>(), c.value("cursor", 0u), c.value("length", 0u)};
        }
        if (op.contains("language")) in.system.language = op.at("language").get<std::string>();
        if (op.contains("gamepads")) gamepads(op.at("gamepads"), in);
        if (op.contains("touches")) touches(op.at("touches"), in);
    }
}

inline void merge(Json& window, const script::WindowRequest& r) {
    const auto put = [&](const char* key, const auto& value) { if (value) window[key] = *value; };
    put("mouseLocked", r.mouseLocked);
    put("cursor", r.cursor);
    put("fullscreen", r.fullscreen);
    put("vsync", r.vsync);
    put("maxFps", r.maxFps);
    put("title", r.title);
    put("width", r.width);
    put("height", r.height);
    if (r.textInput) {
        window["textInput"] = nullptr;
        if (const auto& a = *r.textInput)
            window["textInput"] = {{"x", a->x}, {"y", a->y}, {"width", a->width}, {"height", a->height}, {"cursor", a->cursor}};
    }
    put("clipboard", r.clipboard);
    if (r.quit) window["quit"] = true;
}

// Ids are strings because they are 64-bit.
inline Json soundsJson(const std::vector<systems::AudioCue>& cues, const std::vector<systems::SoundControl>& controls) {
    Json out = {{"cues", Json::array()}, {"controls", Json::array()}};
    for (const auto& c : cues) {
        Json item = {{"tick", c.tick.value}, {"cue", c.cue}, {"gain", c.gain}, {"pan", c.pan}, {"rate", c.rate},
                     {"loop", c.loop}, {"bus", c.bus.empty() ? "master" : c.bus}, {"priority", c.priority},
                     {"fadeIn", c.fadeIn}, {"startAt", c.startAt}, {"sounds", Json::array()}};
        for (const auto id : c.ids) item["sounds"].push_back(std::to_string(id));
        out["cues"].push_back(std::move(item));
    }
    for (const auto& c : controls) {
        Json item = {{"op", systems::controlName(c.kind)}, {"fade", c.fade}};
        if (c.kind == systems::SoundControl::Kind::Bus) item["bus"] = c.bus;
        else item["sound"] = std::to_string(c.id);
        const auto put = [&](const char* key, const auto& value) { if (value) item[key] = *value; };
        put("gain", c.gain);
        put("pan", c.pan);
        put("rate", c.rate);
        put("loop", c.loop);
        put("paused", c.paused);
        out["controls"].push_back(std::move(item));
    }
    return out;
}
}  // namespace haniya::v2input
