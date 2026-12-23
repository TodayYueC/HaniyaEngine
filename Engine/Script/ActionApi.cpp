// ctx.action*, ctx.rebind, and the declarations of keys, controls and actions.
#include "Internal.hpp"
#include <ostream>

namespace haniya::script {
namespace {

Result<ActionBinding> readBinding(JSContext* ctx, JSValueConst v, const std::string& path) {
    ActionBinding b;
    if (JS_IsString(v)) {
        b.input = jsReadString(ctx, v);
    } else {
        const auto number = [&](const std::string& key, JSValueConst value, float& dst) -> Status {
            double d = 0;
            if (!jsReadNumber(ctx, value, d)) return Error{ErrorCode::InvalidValue, path + "." + key, "expected a finite number"};
            dst = float(d);
            return {};
        };
        if (auto err = forEachJsOwnProp(ctx, v, path, [&](const std::string& key, JSValueConst value) -> Status {
                if (JS_IsUndefined(value)) return {};
                if (key == "input") b.input = jsReadString(ctx, value);
                else if (key == "scale") return number(key, value, b.scale);
                else if (key == "deadZone") return number(key, value, b.deadZone);
                else if (key == "radius") return number(key, value, b.radius);
                else if (key == "gamepad") {
                    double d = 0;
                    if (!jsReadNumber(ctx, value, d) || d < 0 || d != double(std::uint32_t(d))) return Error{ErrorCode::InvalidValue, path + ".gamepad", "expected a gamepad's index"};
                    b.gamepad = std::uint32_t(d);
                } else if (key == "area") {
                    if (!jsReadFloatArray(ctx, value, b.area.data(), 4)) return Error{ErrorCode::InvalidValue, path + ".area", "expected [left, top, right, bottom]"};
                } else return Error{ErrorCode::InvalidValue, path + "." + key, "unknown field; use input, scale, deadZone, gamepad, area or radius"};
                return {};
            }))
            return *err;
    }
    if (auto err = checkBinding(b)) return Error{err->code, path + ": " + err->path, err->message};
    return b;
}

JSValue bindingToJs(JSContext* ctx, const ActionBinding& b) {
    ActionBinding plain;
    plain.input = b.input;
    JSValue input = JS_NewStringLen(ctx, b.input.data(), b.input.size());
    if (b == plain) return input;
    JSValue o = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, o, "input", input);
    if (b.scale != plain.scale) JS_SetPropertyStr(ctx, o, "scale", JS_NewFloat64(ctx, b.scale));
    if (b.deadZone != plain.deadZone) JS_SetPropertyStr(ctx, o, "deadZone", JS_NewFloat64(ctx, b.deadZone));
    if (b.radius != plain.radius) JS_SetPropertyStr(ctx, o, "radius", JS_NewFloat64(ctx, b.radius));
    if (b.gamepad) JS_SetPropertyStr(ctx, o, "gamepad", JS_NewUint32(ctx, *b.gamepad));
    if (b.area != plain.area) {
        JSValue area = JS_NewArray(ctx);
        for (std::uint32_t i = 0; i < 4; ++i) JS_SetPropertyUint32(ctx, area, i, JS_NewFloat64(ctx, b.area[i]));
        JS_SetPropertyStr(ctx, o, "area", area);
    }
    return o;
}

enum class Ask { Value, Pressed, Released };
JSValue jsAction(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv, int magic) {
    static constexpr const char* names[] = {"action", "actionPressed", "actionReleased"};
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    if (!inst || !inst->stepCtx) return throwError(ctx, Error{ErrorCode::Locked, names[magic], "outside step"});
    if (argc < 1 || !JS_IsString(argv[0])) return throwError(ctx, Error{ErrorCode::InvalidValue, names[magic], "expected action name string"});
    const auto name = jsReadString(ctx, argv[0]);
    const auto& actions = inst->stepCtx->actions();
    switch (Ask(magic)) {
    case Ask::Value: return JS_NewFloat64(ctx, actions.value(name));
    case Ask::Pressed: return JS_NewBool(ctx, actions.pressed(name));
    case Ask::Released: return JS_NewBool(ctx, actions.released(name));
    }
    return JS_UNDEFINED;
}

JSValue jsActionBindings(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    if (!inst || !inst->host->services.actionBindings) return throwError(ctx, Error{ErrorCode::Unsupported, "actionBindings", "no action map here"});
    if (argc < 1 || !JS_IsString(argv[0])) return throwError(ctx, Error{ErrorCode::InvalidValue, "actionBindings", "expected action name string"});
    auto found = inst->host->services.actionBindings(jsReadString(ctx, argv[0]));
    if (auto* err = std::get_if<Error>(&found)) return throwError(ctx, *err);
    JSValue out = JS_NewArray(ctx);
    std::uint32_t count = 0;
    for (const auto& b : std::get<0>(found)) JS_SetPropertyUint32(ctx, out, count++, bindingToJs(ctx, b));
    return out;
}

JSValue jsRebind(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    if (!inst || !inst->stepCtx) return throwError(ctx, Error{ErrorCode::Locked, "rebind", "outside step"});
    if (!inst->host->services.rebind) return throwError(ctx, Error{ErrorCode::Unsupported, "rebind", "no action map here"});
    if (argc < 2 || !JS_IsString(argv[0]) || !(JS_IsArray(argv[1]) || JS_IsNull(argv[1])))
        return throwError(ctx, Error{ErrorCode::InvalidValue, "rebind", "expected (action, list of bindings or null for the project's own)"});
    const auto name = jsReadString(ctx, argv[0]);
    std::optional<std::vector<ActionBinding>> bindings;
    if (JS_IsArray(argv[1])) {
        bindings.emplace();
        std::int64_t count = 0;
        JS_GetLength(ctx, argv[1], &count);
        for (std::int64_t i = 0; i < count; ++i) {
            JSValue item = JS_GetPropertyUint32(ctx, argv[1], std::uint32_t(i));
            auto b = readBinding(ctx, item, "rebind." + name + "[" + std::to_string(i) + "]");
            JS_FreeValue(ctx, item);
            if (auto* err = std::get_if<Error>(&b)) return throwError(ctx, *err);
            bindings->push_back(std::get<0>(std::move(b)));
        }
    }
    if (auto err = inst->host->services.rebind(name, std::move(bindings))) return throwError(ctx, *err);
    return JS_UNDEFINED;
}

std::string quoted(std::string_view text) {
    std::string out = "\"";
    for (const char c : text) {
        if (c == '"' || c == '\\') out += '\\';
        out += c;
    }
    return out + '"';
}
template<class List, class Name> std::string unionOf(const List& list, Name&& name) {
    std::string out;
    for (const auto& item : list) out += (out.empty() ? "" : " | ") + quoted(name(item));
    return out;
}

}  // namespace

void attachActions(JSContext* ctx, JSValue obj) {
    const auto ask = [&](const char* name, Ask magic) {
        JS_SetPropertyStr(ctx, obj, name, JS_NewCFunctionMagic(ctx, jsAction, name, 1, JS_CFUNC_generic_magic, int(magic)));
    };
    ask("action", Ask::Value);
    ask("actionPressed", Ask::Pressed);
    ask("actionReleased", Ask::Released);
    JS_SetPropertyStr(ctx, obj, "actionBindings", JS_NewCFunction(ctx, jsActionBindings, "actionBindings", 1));
    JS_SetPropertyStr(ctx, obj, "rebind", JS_NewCFunction(ctx, jsRebind, "rebind", 2));
}

void registerInputExports(JSContext* ctx, JSModuleDef* mod) { JS_AddModuleExport(ctx, mod, "Key"); }
void attachInputModule(JSContext* ctx, JSModuleDef* mod) {
    JSValue keys = JS_NewObject(ctx);
    for (const auto& k : namedKeys()) JS_SetPropertyStr(ctx, keys, k.name, JS_NewUint32(ctx, k.scancode));
    JS_SetModuleExport(ctx, mod, "Key", keys);
}

void emitInputDts(std::ostream& out, const std::vector<std::string>& actions) {
    const auto self = [](const auto& n) { return std::string_view(n); };
    out << "  /** Keys by position, named as in KeyboardEvent.code: KeyA is where A is on a US keyboard. */\n";
    out << "  export type KeyName = " << unionOf(namedKeys(), [](const KeyCode& k) { return std::string_view(k.name); }) << " | `Scancode${number}`;\n";
    out << "  /** Scancodes for keyDown, keyPressed and keyReleased, which take names as well. */\n";
    out << "  export const Key: Readonly<Record<Exclude<KeyName, `Scancode${number}`>, number>>;\n";
    out << "  export type GamepadAxis = " << unionOf(gamepadAxisNames(), self) << ";\n";
    out << "  export type GamepadButton = " << unionOf(gamepadButtonNames(), self) << ";\n";
    out << "  export type ControlName = `key:${KeyName}` | `mouse:${" << unionOf(mouseButtonNames(), self) << " | \"x\" | \"y\"}` | \"wheel:x\" | \"wheel:y\"\n"
        << "    | `pad:${GamepadButton | GamepadAxis}` | \"touch:press\" | \"touch:x\" | \"touch:y\" | \"touch:stickX\" | \"touch:stickY\";\n";
    out << R"(  /** What drives an action. Keys, buttons and touches count 1 while held; sticks give -1..1 (y down) and triggers 0..1; the
      sum of these stays within -1..1. mouse:x|y, wheel:x|y and touch:x|y add how far they moved in this step. */
  export type ActionBinding = ControlName | {
    input: ControlName;
    /** Multiplies the value: -1 for the other direction, or the sensitivity of a mouse. */
    scale?: number;
    /** Of sticks and triggers, 0.15 by default. */
    deadZone?: number;
    /** Only this gamepad; every connected one otherwise. */
    gamepad?: number;
    /** Touches that begin in this part of the window: [left, top, right, bottom], each 0..1. */
    area?: [number, number, number, number];
    /** How far a finger pushes a touch stick to its end, as a part of the shorter side of the window (0.15). */
    radius?: number;
  };
)";
    out << "  /** The names under \"actions\" in project.haniya. */\n  export type ActionName = "
        << (actions.empty() ? std::string("string") : unionOf(actions, self)) << ";\n";
}

}  // namespace haniya::script
