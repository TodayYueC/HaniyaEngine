// ctx.input, ctx.setWindow and ctx.rumble.
#include "Internal.hpp"
#include <cmath>
#include <iterator>

namespace haniya::script {
namespace {

// Bit positions match platform::GamepadButton.
constexpr const char* buttonNames[] = {
    "south", "east", "west", "north", "back", "guide", "start", "leftStick", "rightStick", "leftShoulder", "rightShoulder",
    "up", "down", "left", "right", "misc1", "rightPaddle1", "leftPaddle1", "rightPaddle2", "leftPaddle2", "touchpad",
    "misc2", "misc3", "misc4", "misc5", "misc6"};
constexpr const char* axisNames[] = {"leftX", "leftY", "rightX", "rightY", "leftTrigger", "rightTrigger"};
constexpr const char* cursorNames[] = {"default", "pointer", "text", "crosshair", "move", "wait", "progress",
                                       "notAllowed", "resizeX", "resizeY", "resizeNwse", "resizeNesw", "hidden"};

template<std::size_t N> int indexOf(const char* const (&names)[N], std::string_view name) {
    for (std::size_t i = 0; i < N; ++i)
        if (name == names[i]) return int(i);
    return -1;
}
template<std::size_t N> std::string listed(const char* const (&names)[N]) {
    std::string out;
    for (const char* n : names) (out += out.empty() ? "" : ", ") += n;
    return out;
}

JSValue jsInputKey(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv, int magic) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    std::int32_t code = -1;
    if (!inst || argc < 1 || JS_ToInt32(ctx, &code, argv[0]) != 0 || code < 0 || code >= static_cast<int>(InputState::keyCount))
        return JS_FALSE;
    const auto& in = inst->host->input;
    const auto v = magic == 0 ? in.keysDown[code] : magic == 1 ? in.keysPressed[code] : in.keysReleased[code];
    return JS_NewBool(ctx, v != 0);
}

JSValue jsInputMouse(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv, int magic) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    std::int32_t btn = -1;
    if (!inst || argc < 1 || JS_ToInt32(ctx, &btn, argv[0]) != 0 || btn < 0 || btn >= static_cast<int>(InputState::mouseButtonCount))
        return JS_FALSE;
    const auto& in = inst->host->input;
    const auto v = magic == 0 ? in.mouseDown[btn] : magic == 1 ? in.mousePressed[btn] : in.mouseReleased[btn];
    return JS_NewBool(ctx, v != 0);
}

// The slot travels as function data, so methods keep working when taken off the object.
const GamepadState* padOf(JSContext* ctx, JSValueConst data) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    std::uint32_t slot = 0;
    JS_ToUint32(ctx, &slot, data);
    return inst && slot < inst->host->input.gamepads.size() ? &inst->host->input.gamepads[slot] : nullptr;
}

JSValue jsPadButton(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv, int magic, JSValueConst* data) {
    const auto* pad = padOf(ctx, data[0]);
    const std::string name = argc > 0 ? jsReadString(ctx, argv[0]) : std::string{};
    const int bit = indexOf(buttonNames, name);
    if (bit < 0)
        return throwError(ctx, Error{ErrorCode::InvalidValue, "gamepad", "unknown button '" + name + "'; use " + listed(buttonNames)});
    if (!pad) return JS_FALSE;
    const auto mask = magic == 0 ? pad->down : magic == 1 ? pad->pressed : pad->released;
    return JS_NewBool(ctx, (mask >> bit) & 1u);
}

JSValue jsPadAxis(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv, int, JSValueConst* data) {
    const auto* pad = padOf(ctx, data[0]);
    const std::string name = argc > 0 ? jsReadString(ctx, argv[0]) : std::string{};
    const int axis = indexOf(axisNames, name);
    if (axis < 0)
        return throwError(ctx, Error{ErrorCode::InvalidValue, "gamepad", "unknown axis '" + name + "'; use " + listed(axisNames)});
    return JS_NewFloat64(ctx, pad ? pad->axes[std::size_t(axis)] : 0.0f);
}

JSValue jsPadStick(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv, int, JSValueConst* data) {
    const auto* pad = padOf(ctx, data[0]);
    const std::string side = argc > 0 ? jsReadString(ctx, argv[0]) : std::string{};
    if (side != "left" && side != "right")
        return throwError(ctx, Error{ErrorCode::InvalidValue, "gamepad.stick", "expected 'left' or 'right'"});
    double dead = 0.15;
    if (argc > 1 && !JS_IsUndefined(argv[1]) && (!jsReadNumber(ctx, argv[1], dead) || dead < 0 || dead >= 1))
        return throwError(ctx, Error{ErrorCode::OutOfRange, "gamepad.stick", "dead zone must be at least 0 and below 1"});
    const std::size_t first = side == "left" ? 0 : 2;
    double x = pad ? pad->axes[first] : 0, y = pad ? pad->axes[first + 1] : 0;
    const double length = std::hypot(x, y);
    const double scale = length <= dead ? 0 : std::min(1.0, (length - dead) / (1 - dead)) / length;
    JSValue out = JS_NewArray(ctx);
    JS_SetPropertyUint32(ctx, out, 0, JS_NewFloat64(ctx, x * scale));
    JS_SetPropertyUint32(ctx, out, 1, JS_NewFloat64(ctx, y * scale));
    return out;
}

JSValue gamepadList(JSContext* ctx, const InputState& in) {
    JSValue list = JS_NewArray(ctx);
    std::uint32_t count = 0;
    for (std::size_t slot = 0; slot < in.gamepads.size(); ++slot) {
        const auto& pad = in.gamepads[slot];
        if (!pad.connected) continue;
        JSValue o = JS_NewObject(ctx);
        JSValue index = JS_NewUint32(ctx, std::uint32_t(slot));
        JS_SetPropertyStr(ctx, o, "index", JS_DupValue(ctx, index));
        JS_SetPropertyStr(ctx, o, "name", JS_NewStringLen(ctx, pad.name.data(), pad.name.size()));
        const auto method = [&](const char* name, JSCFunctionData* fn, int magic) {
            JS_SetPropertyStr(ctx, o, name, JS_NewCFunctionData(ctx, fn, 1, magic, 1, &index));
        };
        method("down", jsPadButton, 0);
        method("pressed", jsPadButton, 1);
        method("released", jsPadButton, 2);
        method("axis", jsPadAxis, 0);
        method("stick", jsPadStick, 0);
        JS_SetPropertyUint32(ctx, list, count++, o);
    }
    return list;
}

JSValue touchList(JSContext* ctx, const InputState& in) {
    static constexpr const char* phases[] = {"began", "moved", "held", "ended"};
    JSValue list = JS_NewArray(ctx);
    for (std::size_t i = 0; i < in.touches.size(); ++i) {
        const auto& t = in.touches[i];
        JSValue o = JS_NewObject(ctx);
        JS_SetPropertyStr(ctx, o, "id", JS_NewFloat64(ctx, double(t.id)));
        JS_SetPropertyStr(ctx, o, "x", JS_NewFloat64(ctx, t.x));
        JS_SetPropertyStr(ctx, o, "y", JS_NewFloat64(ctx, t.y));
        JS_SetPropertyStr(ctx, o, "dx", JS_NewFloat64(ctx, t.dx));
        JS_SetPropertyStr(ctx, o, "dy", JS_NewFloat64(ctx, t.dy));
        JS_SetPropertyStr(ctx, o, "pressure", JS_NewFloat64(ctx, t.pressure));
        JS_SetPropertyStr(ctx, o, "phase", JS_NewString(ctx, phases[std::size_t(t.phase)]));
        JS_SetPropertyUint32(ctx, list, std::uint32_t(i), o);
    }
    return list;
}

JSValue jsSetWindow(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    if (!inst || !inst->stepCtx) return throwError(ctx, Error{ErrorCode::Locked, "setWindow", "outside step"});
    if (!inst->host->services.setWindow)
        return throwError(ctx, Error{ErrorCode::Unsupported, "setWindow", "window service is not enabled"});
    if (argc < 1 || !JS_IsObject(argv[0]))
        return throwError(ctx, Error{ErrorCode::InvalidValue, "setWindow", "expected options object"});
    WindowRequest r;
    const auto o = argv[0];
    const auto text = [](JSContext* c, JSValueConst v, const char* key, std::string& dst, std::string_view path) {
        return jsOptString(c, v, key, dst, path);
    };
    auto e = jsOptional<bool>(ctx, o, "mouseLocked", r.mouseLocked, "setWindow.mouseLocked", jsOptBool);
    if (!e) e = jsOptional<bool>(ctx, o, "fullscreen", r.fullscreen, "setWindow.fullscreen", jsOptBool);
    if (!e) e = jsOptional<bool>(ctx, o, "vsync", r.vsync, "setWindow.vsync", jsOptBool);
    if (!e) e = jsOptional<std::string>(ctx, o, "cursor", r.cursor, "setWindow.cursor", text);
    if (!e) e = jsOptional<float>(ctx, o, "maxFps", r.maxFps, "setWindow.maxFps", jsOptFloat);
    if (!e) e = jsOptional<std::string>(ctx, o, "title", r.title, "setWindow.title", text);
    if (!e) e = jsOptional<std::uint32_t>(ctx, o, "width", r.width, "setWindow.width", jsOptUint32);
    if (!e) e = jsOptional<std::uint32_t>(ctx, o, "height", r.height, "setWindow.height", jsOptUint32);
    if (!e && r.cursor && indexOf(cursorNames, *r.cursor) < 0)
        e = Error{ErrorCode::InvalidValue, "setWindow.cursor", "unknown cursor '" + *r.cursor + "'; use " + listed(cursorNames)};
    if (!e && r.maxFps && *r.maxFps < 0) e = Error{ErrorCode::OutOfRange, "setWindow.maxFps", "must be 0 (no limit) or more"};
    if (!e && r.width.has_value() != r.height.has_value())
        e = Error{ErrorCode::InvalidValue, "setWindow", "width and height go together"};
    if (!e && r.width && (!*r.width || !*r.height)) e = Error{ErrorCode::OutOfRange, "setWindow", "width and height must be at least 1"};
    if (!e) e = inst->host->services.setWindow(r);
    return e ? throwError(ctx, *e) : JS_UNDEFINED;
}

JSValue jsRumble(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    if (!inst || !inst->stepCtx) return throwError(ctx, Error{ErrorCode::Locked, "rumble", "outside step"});
    if (!inst->host->services.rumble)
        return throwError(ctx, Error{ErrorCode::Unsupported, "rumble", "gamepad service is not enabled"});
    RumbleRequest r;
    double slot = -1;
    if (argc < 2 || !jsReadNumber(ctx, argv[0], slot) || slot < 0 || slot != std::floor(slot) || slot > 4294967295.0 || !JS_IsObject(argv[1]))
        return throwError(ctx, Error{ErrorCode::InvalidValue, "rumble", "expected (gamepad index, { low, high, seconds })"});
    r.gamepad = std::uint32_t(slot);
    r.seconds = -1;
    Status e;
    const std::pair<const char*, float*> motors[] = {
        {"low", &r.low}, {"high", &r.high}, {"leftTrigger", &r.leftTrigger}, {"rightTrigger", &r.rightTrigger}};
    for (const auto& [name, value] : motors) {
        const auto path = std::string("rumble.") + name;
        if (!e) e = jsOptFloat(ctx, argv[1], name, *value, path);
        if (!e && (*value < 0 || *value > 1)) e = Error{ErrorCode::OutOfRange, path, "must be within 0..1"};
    }
    if (!e) e = jsOptFloat(ctx, argv[1], "seconds", r.seconds, "rumble.seconds");
    if (!e && r.seconds < 0) e = Error{ErrorCode::OutOfRange, "rumble.seconds", "is required and must not be negative"};
    if (!e) e = inst->host->services.rumble(r);
    return e ? throwError(ctx, *e) : JS_UNDEFINED;
}

}  // namespace

void attachInput(JSContext* ctx, JSValue obj, Instance& inst) {
    const auto& in = inst.host->input;
    JSValue o = JS_NewObject(ctx);
    const auto number = [&](const char* name, double v) { JS_SetPropertyStr(ctx, o, name, JS_NewFloat64(ctx, v)); };
    const auto boolean = [&](const char* name, bool v) { JS_SetPropertyStr(ctx, o, name, JS_NewBool(ctx, v)); };
    const auto method = [&](const char* name, JSCFunctionMagic* fn, int magic) {
        JS_SetPropertyStr(ctx, o, name, JS_NewCFunctionMagic(ctx, fn, name, 1, JS_CFUNC_generic_magic, magic));
    };
    number("width", in.width);
    number("height", in.height);
    number("logicalWidth", in.logicalWidth);
    number("logicalHeight", in.logicalHeight);
    number("dpiScale", in.dpiScale);
    boolean("focused", in.focused);
    number("mouseX", in.mouseX);
    number("mouseY", in.mouseY);
    number("mouseDx", in.mouseDx);
    number("mouseDy", in.mouseDy);
    number("wheelX", in.wheelX);
    number("wheelY", in.wheelY);
    boolean("mouseLocked", in.mouseLocked);
    boolean("fullscreen", in.fullscreen);
    JS_SetPropertyStr(ctx, o, "text", JS_NewStringLen(ctx, in.text.data(), in.text.size()));
    JS_SetPropertyStr(ctx, o, "gamepads", gamepadList(ctx, in));
    JS_SetPropertyStr(ctx, o, "touches", touchList(ctx, in));
    method("keyDown", jsInputKey, 0);
    method("keyPressed", jsInputKey, 1);
    method("keyReleased", jsInputKey, 2);
    method("mouseDown", jsInputMouse, 0);
    method("mousePressed", jsInputMouse, 1);
    method("mouseReleased", jsInputMouse, 2);
    JS_SetPropertyStr(ctx, obj, "input", o);
    JS_SetPropertyStr(ctx, obj, "setWindow", JS_NewCFunction(ctx, jsSetWindow, "setWindow", 1));
    JS_SetPropertyStr(ctx, obj, "rumble", JS_NewCFunction(ctx, jsRumble, "rumble", 2));
}

}  // namespace haniya::script
