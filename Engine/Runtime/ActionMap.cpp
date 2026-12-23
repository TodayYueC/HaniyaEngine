#include "ActionMap.hpp"
#include <nlohmann/json.hpp>
#include <cmath>
#include <set>

namespace haniya::runtime {
using base::Error;
using base::ErrorCode;
using script::ActionBinding;
using script::Control;
using script::InputState;
using Json = nlohmann::json;

std::vector<std::string> ActionMap::names() const {
    std::vector<std::string> out;
    for (const auto& [name, bindings] : defaults_) out.push_back(name);
    return out;
}

base::Result<ActionMap::Bindings> ActionMap::bindings(std::string_view action) const {
    const std::string name(action);
    if (const auto it = changed_.find(name); it != changed_.end()) return it->second;
    if (const auto it = defaults_.find(name); it != defaults_.end()) return it->second;
    std::string known;
    for (const auto& [n, b] : defaults_) (known += known.empty() ? "" : ", ") += n;
    return Error{ErrorCode::MissingInput, name, "no such action; \"actions\" in project.haniya has " + (known.empty() ? "none" : known)};
}

std::optional<Error> ActionMap::rebind(const std::string& action, std::optional<Bindings> bindings) {
    if (auto known = this->bindings(action); auto* error = std::get_if<Error>(&known)) return *error;
    if (bindings)
        for (const auto& b : *bindings)
            if (auto error = script::checkBinding(b)) return Error{error->code, action + "." + error->path, error->message};
    if (bindings && *bindings != defaults_[action]) changed_[action] = std::move(*bindings);
    else changed_.erase(action);
    return std::nullopt;
}

std::vector<Error> ActionMap::restore(Map changed) {
    std::vector<Error> out;
    for (auto& [name, bindings] : changed)
        if (auto error = rebind(name, std::move(bindings))) out.push_back(std::move(*error));
    return out;
}

void ActionMap::followTouches(const InputState& input) {
    std::set<std::uint64_t> present;
    for (const auto& t : input.touches) {
        present.insert(t.id);
        if (t.phase == script::TouchState::Phase::Began) touches_[t.id] = {t.x - t.dx, t.y - t.dy};
        else touches_.try_emplace(t.id, Origin{t.x - t.dx, t.y - t.dy});
    }
    std::erase_if(touches_, [&](const auto& t) { return !present.contains(t.first); });
}

double ActionMap::read(const ActionBinding& b, const InputState& in, double& moved) const {
    using Kind = Control::Kind;
    const auto control = std::get<Control>(script::controlNamed(b.input));  // Checked when it was bound.
    const auto i = control.index;
    const auto pads = [&](auto&& value) {
        double strongest = 0;
        for (std::size_t slot = 0; slot < in.gamepads.size(); ++slot) {
            if (!in.gamepads[slot].connected || (b.gamepad && *b.gamepad != slot)) continue;
            const double v = value(in.gamepads[slot]);
            if (std::abs(v) > std::abs(strongest)) strongest = v;
        }
        return strongest;
    };
    const double width = std::max(1u, in.logicalWidth), height = std::max(1u, in.logicalHeight);
    // Fingers that came down inside the area keep belonging to it.
    const auto touches = [&](auto&& value) {
        double sum = 0;
        for (const auto& t : in.touches) {
            const auto& from = touches_.at(t.id);
            if (from.x >= b.area[0] * width && from.x < b.area[2] * width && from.y >= b.area[1] * height && from.y < b.area[3] * height)
                sum += value(t, from);
        }
        return sum;
    };
    switch (control.kind) {
    // A key that went down and up again between two steps still counts once.
    case Kind::Key: return in.keysDown[i] || in.keysPressed[i];
    case Kind::MouseButton: return in.mouseDown[i] || in.mousePressed[i];
    case Kind::MouseMove: moved += (i ? in.mouseDy : in.mouseDx) * b.scale; return 0;
    case Kind::Wheel: moved += (i ? in.wheelY : in.wheelX) * b.scale; return 0;
    case Kind::PadButton: return pads([&](const auto& pad) { return double(((pad.down | pad.pressed) >> i) & 1u); });
    case Kind::PadAxis:
        return pads([&](const auto& pad) {
            if (i < 4) return script::stickOf(pad.axes[i & 2u], pad.axes[(i & 2u) + 1], b.deadZone)[i & 1u];
            return pad.axes[i] <= b.deadZone ? 0.0 : (double(pad.axes[i]) - b.deadZone) / (1.0 - b.deadZone);
        });
    case Kind::TouchPress:
        return touches([](const auto& t, const Origin&) { return t.phase == script::TouchState::Phase::Ended ? 0.0 : 1.0; }) > 0;
    case Kind::TouchMove: moved += touches([&](const auto& t, const Origin&) { return double(i ? t.dy : t.dx); }) * b.scale; return 0;
    case Kind::TouchStick: {
        const double radius = b.radius * std::min(width, height);
        return touches([&](const auto& t, const Origin& from) {
            if (t.phase == script::TouchState::Phase::Ended) return 0.0;
            return script::stickOf((t.x - from.x) / radius, (t.y - from.y) / radius, b.deadZone)[i];
        });
    }
    }
    return 0;
}

std::vector<std::pair<std::string, float>> ActionMap::update(const InputState& input) {
    followTouches(input);
    std::vector<std::pair<std::string, float>> out;
    for (const auto& [name, defaults] : defaults_) {
        const auto own = changed_.find(name);
        double held = 0, moved = 0;  // Positions stay within -1..1; movements add up freely.
        for (const auto& b : own == changed_.end() ? defaults : own->second) held += read(b, input, moved) * b.scale;
        const auto value = float(std::clamp(held, -1.0, 1.0) + moved);
        auto& last = values_[name];
        if (value == last) continue;
        last = value;
        out.emplace_back(name, value);
    }
    return out;
}

base::Result<ActionMap::Map> parseBindings(std::string_view text, const std::string& path) try {
    const auto doc = Json::parse(text);
    if (!doc.is_object()) return Error{ErrorCode::InvalidValue, path, "expected an object of action names and lists of inputs"};
    ActionMap::Map out;
    for (const auto& [name, list] : doc.items()) {
        const auto at = path + "." + name;
        if (name.empty() || !list.is_array()) return Error{ErrorCode::InvalidValue, at, "expected a name and a list such as [\"key:Space\", \"pad:south\"]"};
        auto& bindings = out[name];
        for (const auto& item : list) {
            ActionBinding b;
            if (item.is_string()) {
                b.input = item.get<std::string>();
            } else {
                if (!item.is_object() || !item.contains("input")) return Error{ErrorCode::InvalidValue, at, "expected \"device:control\" or { \"input\": \"device:control\", ... }"};
                for (const auto& [key, value] : item.items()) {
                    if (key == "input") b.input = value.get<std::string>();
                    else if (key == "scale") b.scale = value.get<float>();
                    else if (key == "deadZone") b.deadZone = value.get<float>();
                    else if (key == "gamepad") b.gamepad = value.get<std::uint32_t>();
                    else if (key == "area") b.area = value.get<std::array<float, 4>>();
                    else if (key == "radius") b.radius = value.get<float>();
                    else return Error{ErrorCode::InvalidValue, at + "." + key, "unknown field; use input, scale, deadZone, gamepad, area or radius"};
                }
            }
            if (auto error = script::checkBinding(b)) return Error{error->code, at + "." + error->path, error->message};
            bindings.push_back(std::move(b));
        }
    }
    return out;
} catch (const Json::exception& e) {
    return Error{ErrorCode::Corrupt, path, e.what()};
}

std::string encodeBindings(const ActionMap::Map& map) {
    Json doc = Json::object();
    const ActionBinding plain;
    for (const auto& [name, bindings] : map) {
        auto& list = doc[name] = Json::array();
        for (const auto& b : bindings) {
            Json item = {{"input", b.input}};
            if (b.scale != plain.scale) item["scale"] = b.scale;
            if (b.deadZone != plain.deadZone) item["deadZone"] = b.deadZone;
            if (b.gamepad) item["gamepad"] = *b.gamepad;
            if (b.area != plain.area) item["area"] = b.area;
            if (b.radius != plain.radius) item["radius"] = b.radius;
            list.push_back(item.size() == 1 ? Json(b.input) : std::move(item));
        }
    }
    return doc.dump();
}
}  // namespace haniya::runtime
