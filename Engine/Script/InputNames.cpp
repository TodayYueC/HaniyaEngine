// Names of keys, buttons, axes and the controls that action bindings use.
#include <haniya/script/Input.hpp>
#include <charconv>
#include <cmath>

namespace haniya::script {
namespace {
using base::Error;
using base::ErrorCode;

// USB HID usages, which scancodes follow, with the names of KeyboardEvent.code.
constexpr KeyCode keys[] = {
    {4, "KeyA"}, {5, "KeyB"}, {6, "KeyC"}, {7, "KeyD"}, {8, "KeyE"}, {9, "KeyF"}, {10, "KeyG"}, {11, "KeyH"}, {12, "KeyI"},
    {13, "KeyJ"}, {14, "KeyK"}, {15, "KeyL"}, {16, "KeyM"}, {17, "KeyN"}, {18, "KeyO"}, {19, "KeyP"}, {20, "KeyQ"},
    {21, "KeyR"}, {22, "KeyS"}, {23, "KeyT"}, {24, "KeyU"}, {25, "KeyV"}, {26, "KeyW"}, {27, "KeyX"}, {28, "KeyY"},
    {29, "KeyZ"}, {30, "Digit1"}, {31, "Digit2"}, {32, "Digit3"}, {33, "Digit4"}, {34, "Digit5"}, {35, "Digit6"},
    {36, "Digit7"}, {37, "Digit8"}, {38, "Digit9"}, {39, "Digit0"}, {40, "Enter"}, {41, "Escape"}, {42, "Backspace"},
    {43, "Tab"}, {44, "Space"}, {45, "Minus"}, {46, "Equal"}, {47, "BracketLeft"}, {48, "BracketRight"}, {49, "Backslash"},
    {51, "Semicolon"}, {52, "Quote"}, {53, "Backquote"}, {54, "Comma"}, {55, "Period"}, {56, "Slash"}, {57, "CapsLock"},
    {58, "F1"}, {59, "F2"}, {60, "F3"}, {61, "F4"}, {62, "F5"}, {63, "F6"}, {64, "F7"}, {65, "F8"}, {66, "F9"}, {67, "F10"},
    {68, "F11"}, {69, "F12"}, {70, "PrintScreen"}, {71, "ScrollLock"}, {72, "Pause"}, {73, "Insert"}, {74, "Home"},
    {75, "PageUp"}, {76, "Delete"}, {77, "End"}, {78, "PageDown"}, {79, "ArrowRight"}, {80, "ArrowLeft"}, {81, "ArrowDown"},
    {82, "ArrowUp"}, {83, "NumLock"}, {84, "NumpadDivide"}, {85, "NumpadMultiply"}, {86, "NumpadSubtract"},
    {87, "NumpadAdd"}, {88, "NumpadEnter"}, {89, "Numpad1"}, {90, "Numpad2"}, {91, "Numpad3"}, {92, "Numpad4"},
    {93, "Numpad5"}, {94, "Numpad6"}, {95, "Numpad7"}, {96, "Numpad8"}, {97, "Numpad9"}, {98, "Numpad0"},
    {99, "NumpadDecimal"}, {100, "IntlBackslash"}, {101, "ContextMenu"}, {103, "NumpadEqual"}, {104, "F13"}, {105, "F14"},
    {106, "F15"}, {107, "F16"}, {108, "F17"}, {109, "F18"}, {110, "F19"}, {111, "F20"}, {112, "F21"}, {113, "F22"},
    {114, "F23"}, {115, "F24"}, {135, "IntlRo"}, {137, "IntlYen"}, {224, "ControlLeft"}, {225, "ShiftLeft"},
    {226, "AltLeft"}, {227, "MetaLeft"}, {228, "ControlRight"}, {229, "ShiftRight"}, {230, "AltRight"}, {231, "MetaRight"},
};
// Bit positions match platform::GamepadButton.
constexpr const char* buttons[] = {
    "south", "east", "west", "north", "back", "guide", "start", "leftStick", "rightStick", "leftShoulder", "rightShoulder",
    "up", "down", "left", "right", "misc1", "rightPaddle1", "leftPaddle1", "rightPaddle2", "leftPaddle2", "touchpad",
    "misc2", "misc3", "misc4", "misc5", "misc6"};
constexpr const char* axes[] = {"leftX", "leftY", "rightX", "rightY", "leftTrigger", "rightTrigger"};
constexpr const char* mice[] = {"left", "middle", "right", "x1", "x2"};

struct Named { const char* name; Control control; };
constexpr Named others[] = {
    {"mouse:x", {Control::Kind::MouseMove, 0}}, {"mouse:y", {Control::Kind::MouseMove, 1}},
    {"wheel:x", {Control::Kind::Wheel, 0}}, {"wheel:y", {Control::Kind::Wheel, 1}},
    {"touch:press", {Control::Kind::TouchPress, 0}},
    {"touch:x", {Control::Kind::TouchMove, 0}}, {"touch:y", {Control::Kind::TouchMove, 1}},
    {"touch:stickX", {Control::Kind::TouchStick, 0}}, {"touch:stickY", {Control::Kind::TouchStick, 1}}};

std::optional<std::uint32_t> indexIn(std::span<const char* const> names, std::string_view name) {
    const auto it = std::find(names.begin(), names.end(), name);
    if (it == names.end()) return std::nullopt;
    return std::uint32_t(it - names.begin());
}
}  // namespace

std::span<const KeyCode> namedKeys() { return keys; }
std::span<const char* const> gamepadButtonNames() { return buttons; }
std::span<const char* const> gamepadAxisNames() { return axes; }
std::span<const char* const> mouseButtonNames() { return mice; }

std::string keyName(std::uint32_t scancode) {
    for (const auto& k : keys)
        if (k.scancode == scancode) return k.name;
    return "Scancode" + std::to_string(scancode);
}

std::optional<std::uint32_t> keyNamed(std::string_view name) {
    for (const auto& k : keys)
        if (name == k.name) return k.scancode;
    if (!name.starts_with("Scancode")) return std::nullopt;
    name.remove_prefix(8);
    std::uint32_t code = 0;
    const auto [end, ec] = std::from_chars(name.data(), name.data() + name.size(), code);
    if (ec != std::errc{} || end != name.data() + name.size() || code >= InputState::keyCount) return std::nullopt;
    return code;
}

std::vector<std::string> controlNames() {
    std::vector<std::string> out;
    for (const auto& k : keys) out.push_back(std::string("key:") + k.name);
    for (const char* n : mice) out.push_back(std::string("mouse:") + n);
    for (const char* n : buttons) out.push_back(std::string("pad:") + n);
    for (const char* n : axes) out.push_back(std::string("pad:") + n);
    for (const auto& o : others) out.emplace_back(o.name);
    return out;
}

base::Result<Control> controlNamed(std::string_view input) {
    using Kind = Control::Kind;
    for (const auto& o : others)
        if (input == o.name) return o.control;
    const auto colon = input.find(':');
    const auto device = input.substr(0, colon), name = colon == input.npos ? std::string_view{} : input.substr(colon + 1);
    if (device == "key") {
        if (const auto code = keyNamed(name)) return Control{Kind::Key, *code};
        return Error{ErrorCode::InvalidValue, std::string(input), "unknown key; names are those of KeyboardEvent.code, such as KeyW, Digit1, ArrowUp or ShiftLeft"};
    }
    if (device == "mouse")
        if (const auto at = indexIn(mice, name)) return Control{Kind::MouseButton, *at + 1};
    if (device == "pad") {
        if (const auto at = indexIn(buttons, name)) return Control{Kind::PadButton, *at};
        if (const auto at = indexIn(axes, name)) return Control{Kind::PadAxis, *at};
        std::string known;
        for (const char* n : axes) known += std::string(known.empty() ? "" : ", ") + n;
        for (const char* n : buttons) known += std::string(", ") + n;
        return Error{ErrorCode::InvalidValue, std::string(input), "a gamepad has " + known + "; south is A on an Xbox and the cross on a PlayStation controller"};
    }
    return Error{ErrorCode::InvalidValue, std::string(input),
                 "unknown input; use key:<code>, mouse:left|middle|right|x1|x2|x|y, wheel:x|y, pad:south and the other buttons and axes, or touch:press|x|y|stickX|stickY"};
}

std::optional<Error> checkBinding(const ActionBinding& b) {
    auto control = controlNamed(b.input);
    if (auto* error = std::get_if<Error>(&control)) return *error;
    if (!std::isfinite(b.scale) || b.scale == 0) return Error{ErrorCode::InvalidValue, b.input + ".scale", "expected a number other than 0"};
    if (!(b.deadZone >= 0 && b.deadZone < 1)) return Error{ErrorCode::OutOfRange, b.input + ".deadZone", "must be at least 0 and below 1"};
    if (!(b.radius > 0) || !std::isfinite(b.radius)) return Error{ErrorCode::OutOfRange, b.input + ".radius", "must be above 0"};
    if (!(b.area[0] < b.area[2] && b.area[1] < b.area[3])) return Error{ErrorCode::InvalidValue, b.input + ".area", "expected [left, top, right, bottom] with left < right and top < bottom"};
    return std::nullopt;
}

std::array<double, 2> stickOf(double x, double y, double deadZone) {
    const double length = std::hypot(x, y);
    const double scale = length <= deadZone ? 0 : std::min(1.0, (length - deadZone) / (1 - deadZone)) / length;
    return {x * scale, y * scale};
}
}  // namespace haniya::script
