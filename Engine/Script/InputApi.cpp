// ctx.input, and what scripts ask of the window, the system and gamepads.
#include "Internal.hpp"
#include <cmath>
#include <iterator>

namespace haniya::script {
namespace {

constexpr const char* cursorNames[] = {"default", "pointer", "text", "crosshair", "move", "wait", "progress",
                                       "notAllowed", "resizeX", "resizeY", "resizeNwse", "resizeNesw", "hidden"};

int indexOf(std::span<const char* const> names, std::string_view name) {
    const auto it = std::find(names.begin(), names.end(), name);
    return it == names.end() ? -1 : int(it - names.begin());
}
std::string listed(std::span<const char* const> names) {
    std::string out;
    for (const char* n : names) (out += out.empty() ? "" : ", ") += n;
    return out;
}

JSValue jsInputKey(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv, int magic) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    std::int32_t code = -1;
    if (argc > 0 && JS_IsString(argv[0])) {
        const auto name = jsReadString(ctx, argv[0]);
        const auto known = keyNamed(name);
        if (!known) return throwError(ctx, Error{ErrorCode::InvalidValue, "input", "unknown key '" + name + "'; names are those of KeyboardEvent.code, such as KeyW, Digit1, ArrowUp or ShiftLeft"});
        code = std::int32_t(*known);
    } else if (argc < 1 || JS_ToInt32(ctx, &code, argv[0]) != 0) {
        code = -1;
    }
    if (!inst || code < 0 || code >= static_cast<int>(InputState::keyCount)) return JS_FALSE;
    const auto& in = inst->host->input;
    const auto v = magic == 0 ? in.keysDown[code] : magic == 1 ? in.keysPressed[code] : in.keysReleased[code];
    return JS_NewBool(ctx, v != 0);
}

// Null when a pass can use what the extension records, otherwise why not.
JSValue jsNativeProblem(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    const auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    const auto name = argc && JS_IsString(argv[0]) ? jsReadString(ctx, argv[0]) : std::string{};
    if (auto unknown = knownNative(*inst, name, "input.nativeProblem")) return throwError(ctx, *unknown);
    const auto& here = inst->host->input.system.native;
    const auto it = here.find(name);
    const std::string problem = it == here.end() ? "this run draws no pictures" : it->second;
    return problem.empty() ? JS_NULL : JS_NewStringLen(ctx, problem.data(), problem.size());
}

JSValue jsInputMouse(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv, int magic) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    std::int64_t btn = 0;
    if (argc && JS_IsString(argv[0])) {
        const auto control = controlNamed("mouse:" + jsReadString(ctx, argv[0]));
        if (const auto* c = std::get_if<Control>(&control); c && c->kind == Control::Kind::MouseButton) btn = c->index;
    } else if (argc && JS_IsNumber(argv[0]) && JS_ToInt64(ctx, &btn, argv[0]) != 0)
        return JS_EXCEPTION;
    if (btn < 1 || btn >= std::int64_t(InputState::mouseButtonCount))
        return throwError(ctx, Error{ErrorCode::InvalidValue, "input.mouse", mouseButtonHelp});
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
    const int bit = indexOf(gamepadButtonNames(), name);
    if (bit < 0)
        return throwError(ctx, Error{ErrorCode::InvalidValue, "gamepad", "unknown button '" + name + "'; use " + listed(gamepadButtonNames())});
    if (!pad) return JS_FALSE;
    const auto mask = magic == 0 ? pad->down : magic == 1 ? pad->pressed : pad->released;
    return JS_NewBool(ctx, (mask >> bit) & 1u);
}

JSValue jsPadAxis(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv, int, JSValueConst* data) {
    const auto* pad = padOf(ctx, data[0]);
    const std::string name = argc > 0 ? jsReadString(ctx, argv[0]) : std::string{};
    const int axis = indexOf(gamepadAxisNames(), name);
    if (axis < 0)
        return throwError(ctx, Error{ErrorCode::InvalidValue, "gamepad", "unknown axis '" + name + "'; use " + listed(gamepadAxisNames())});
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
    const double x = pad ? pad->axes[first] : 0, y = pad ? pad->axes[first + 1] : 0;
    const auto rest = stickOf(x, y, dead);
    JSValue out = JS_NewArray(ctx);
    JS_SetPropertyUint32(ctx, out, 0, JS_NewFloat64(ctx, rest[0]));
    JS_SetPropertyUint32(ctx, out, 1, JS_NewFloat64(ctx, rest[1]));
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
    const auto text = [](JSContext* c, JSValueConst v, JsName key, std::string& dst, std::string_view path) {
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

// ctx.setTextInput, ctx.quit and the clipboard use the window's channel too.
Status ask(Instance* inst, const char* op, const WindowRequest& request) {
    if (!inst || !inst->stepCtx) return Error{ErrorCode::Locked, op, "outside step"};
    if (!inst->host->services.setWindow) return Error{ErrorCode::Unsupported, op, "window service is not enabled"};
    return inst->host->services.setWindow(request);
}

JSValue jsSetTextInput(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    WindowRequest r;
    auto& area = r.textInput.emplace();
    Status e;
    if (argc < 1 || !JS_IsNull(argv[0])) {
        if (argc < 1 || !JS_IsObject(argv[0]))
            return throwError(ctx, Error{ErrorCode::InvalidValue, "setTextInput", "expected { x, y, width, height } of the text field, or null to stop"});
        area.emplace();
        const std::pair<JsName, float*> fields[] = {{JsName{"x"}, &area->x}, {JsName{"y"}, &area->y}, {JsName{"width"}, &area->width}, {JsName{"height"}, &area->height}, {JsName{"cursor"}, &area->cursor}};
        for (const auto& [name, value] : fields)
            if (!e) e = jsOptFloat(ctx, argv[0], name, *value, std::string("setTextInput.") + name.text);
        if (!e && (area->width < 0 || area->height < 0)) e = Error{ErrorCode::OutOfRange, "setTextInput", "width and height must not be negative"};
    }
    if (!e) e = ask(static_cast<Instance*>(JS_GetContextOpaque(ctx)), "setTextInput", r);
    return e ? throwError(ctx, *e) : JS_UNDEFINED;
}

JSValue jsSetClipboard(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    if (argc < 1 || !JS_IsString(argv[0])) return throwError(ctx, Error{ErrorCode::InvalidValue, "setClipboard", "expected text"});
    WindowRequest r;
    r.clipboard = jsReadString(ctx, argv[0]);
    const auto e = ask(static_cast<Instance*>(JS_GetContextOpaque(ctx)), "setClipboard", r);
    return e ? throwError(ctx, *e) : JS_UNDEFINED;
}

JSValue jsRequestClipboard(JSContext* ctx, JSValueConst, int, JSValueConst*) {
    WindowRequest r;
    r.requestClipboard = true;
    const auto e = ask(static_cast<Instance*>(JS_GetContextOpaque(ctx)), "requestClipboard", r);
    return e ? throwError(ctx, *e) : JS_UNDEFINED;
}

JSValue jsQuit(JSContext* ctx, JSValueConst, int, JSValueConst*) {
    WindowRequest r;
    r.quit = true;
    const auto e = ask(static_cast<Instance*>(JS_GetContextOpaque(ctx)), "quit", r);
    return e ? throwError(ctx, *e) : JS_UNDEFINED;
}

// The control the player just used, for "press a key" screens.
std::string lastInput(const InputState& in, bool& negative) {
    negative = false;
    for (std::size_t i = 0; i < in.keysPressed.size(); ++i)
        if (in.keysPressed[i]) return "key:" + keyName(std::uint32_t(i));
    for (std::size_t i = 0; i < mouseButtonNames().size(); ++i)
        if (in.mousePressed[i + 1]) return std::string("mouse:") + mouseButtonNames()[i];
    for (const auto& pad : in.gamepads) {
        for (std::size_t i = 0; i < gamepadButtonNames().size(); ++i)
            if ((pad.pressed >> i) & 1u) return std::string("pad:") + gamepadButtonNames()[i];
        for (std::size_t i = 0; i < pad.axes.size(); ++i) {
            if (std::abs(pad.axes[i]) < 0.6f) continue;
            negative = pad.axes[i] < 0;
            return std::string("pad:") + gamepadAxisNames()[i];
        }
    }
    return {};
}

JSValue displayList(JSContext* ctx, const SystemInfo& system) {
    JSValue list = JS_NewArray(ctx);
    std::uint32_t count = 0;
    for (const auto& d : system.displays) {
        JSValue o = JS_NewObject(ctx);
        JS_SetPropertyStr(ctx, o, "name", JS_NewStringLen(ctx, d.name.data(), d.name.size()));
        const std::pair<const char*, double> numbers[] = {{"x", d.x}, {"y", d.y}, {"width", d.width}, {"height", d.height}, {"refreshRate", d.refreshRate}, {"scale", d.scale}};
        for (const auto& [name, value] : numbers) JS_SetPropertyStr(ctx, o, name, JS_NewFloat64(ctx, value));
        JS_SetPropertyStr(ctx, o, "current", JS_NewBool(ctx, count == system.display));
        JS_SetPropertyUint32(ctx, list, count++, o);
    }
    return list;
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
    const std::pair<JsName, float*> motors[] = {
        {JsName{"low"}, &r.low}, {JsName{"high"}, &r.high}, {JsName{"leftTrigger"}, &r.leftTrigger}, {JsName{"rightTrigger"}, &r.rightTrigger}};
    for (const auto& [name, value] : motors) {
        const auto path = std::string("rumble.") + name.text;
        if (!e) e = jsOptFloat(ctx, argv[1], name, *value, path);
        if (!e && (*value < 0 || *value > 1)) e = Error{ErrorCode::OutOfRange, path, "must be within 0..1"};
    }
    if (!e) e = jsOptFloat(ctx, argv[1], "seconds", r.seconds, "rumble.seconds");
    if (!e && r.seconds < 0) e = Error{ErrorCode::OutOfRange, "rumble.seconds", "is required and must not be negative"};
    if (!e) e = inst->host->services.rumble(r);
    return e ? throwError(ctx, *e) : JS_UNDEFINED;
}

}  // namespace

JSValue makeInput(JSContext* ctx, const InputState& in) {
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
    boolean("closing", in.closing);
    number("mouseX", in.mouseX);
    number("mouseY", in.mouseY);
    number("mouseDx", in.mouseDx);
    number("mouseDy", in.mouseDy);
    number("wheelX", in.wheelX);
    number("wheelY", in.wheelY);
    boolean("mouseLocked", in.mouseLocked);
    boolean("fullscreen", in.fullscreen);
    const auto text = [&](const char* name, const std::string* v) {
        JS_SetPropertyStr(ctx, o, name, v ? JS_NewStringLen(ctx, v->data(), v->size()) : JS_NULL);
    };
    text("text", &in.text);
    boolean("textInput", in.textInput);
    JSValue composition = JS_NULL;
    if (in.composition) {
        composition = JS_NewObject(ctx);
        JS_SetPropertyStr(ctx, composition, "text", JS_NewStringLen(ctx, in.composition->text.data(), in.composition->text.size()));
        JS_SetPropertyStr(ctx, composition, "cursor", JS_NewUint32(ctx, in.composition->cursor));
        JS_SetPropertyStr(ctx, composition, "length", JS_NewUint32(ctx, in.composition->length));
    }
    JS_SetPropertyStr(ctx, o, "composition", composition);
    text("clipboard", in.clipboard ? &*in.clipboard : nullptr);
    text("bindingsError", in.bindingsError ? &*in.bindingsError : nullptr);
    text("language", &in.system.language);
    JS_SetPropertyStr(ctx, o, "displays", displayList(ctx, in.system));
    JSValue launch = JS_NewObject(ctx), arguments = JS_NewArray(ctx);
    for (std::size_t i = 0; i < in.system.arguments.size(); ++i)
        JS_SetPropertyUint32(ctx, arguments, std::uint32_t(i), JS_NewStringLen(ctx, in.system.arguments[i].data(), in.system.arguments[i].size()));
    JS_SetPropertyStr(ctx, launch, "server", JS_NewBool(ctx, in.system.server));
    JS_SetPropertyStr(ctx, launch, "arguments", arguments);
    JS_SetPropertyStr(ctx, o, "launch", launch);
    bool negative = false;
    const auto last = lastInput(in, negative);
    if (negative) {
        JSValue half = JS_NewObject(ctx);
        JS_SetPropertyStr(ctx, half, "input", JS_NewStringLen(ctx, last.data(), last.size()));
        JS_SetPropertyStr(ctx, half, "scale", JS_NewInt32(ctx, -1));
        JS_SetPropertyStr(ctx, o, "lastInput", half);
    } else {
        text("lastInput", last.empty() ? nullptr : &last);
    }
    JSValue msaa = JS_NewArray(ctx);
    for (std::size_t i = 0; i < in.system.sampleCounts.size(); ++i) JS_SetPropertyUint32(ctx, msaa, std::uint32_t(i), JS_NewUint32(ctx, in.system.sampleCounts[i]));
    JS_SetPropertyStr(ctx, o, "msaa", msaa);
    JS_SetPropertyStr(ctx, o, "gamepads", gamepadList(ctx, in));
    JS_SetPropertyStr(ctx, o, "touches", touchList(ctx, in));
    method("keyDown", jsInputKey, 0);
    method("keyPressed", jsInputKey, 1);
    method("keyReleased", jsInputKey, 2);
    method("mouseDown", jsInputMouse, 0);
    method("mousePressed", jsInputMouse, 1);
    method("mouseReleased", jsInputMouse, 2);
    JS_SetPropertyStr(ctx, o, "nativeProblem", JS_NewCFunction(ctx, jsNativeProblem, "nativeProblem", 1));
    return o;
}

void attachInput(JSContext* ctx, JSValue obj) {
    JS_SetPropertyStr(ctx, obj, "setWindow", JS_NewCFunction(ctx, jsSetWindow, "setWindow", 1));
    JS_SetPropertyStr(ctx, obj, "setTextInput", JS_NewCFunction(ctx, jsSetTextInput, "setTextInput", 1));
    JS_SetPropertyStr(ctx, obj, "setClipboard", JS_NewCFunction(ctx, jsSetClipboard, "setClipboard", 1));
    JS_SetPropertyStr(ctx, obj, "requestClipboard", JS_NewCFunction(ctx, jsRequestClipboard, "requestClipboard", 0));
    JS_SetPropertyStr(ctx, obj, "quit", JS_NewCFunction(ctx, jsQuit, "quit", 0));
    JS_SetPropertyStr(ctx, obj, "rumble", JS_NewCFunction(ctx, jsRumble, "rumble", 2));
}

}  // namespace haniya::script
