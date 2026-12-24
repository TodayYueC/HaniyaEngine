#include "BuildShared.hpp"
#include <algorithm>

namespace haniya::script {
namespace {
constexpr char rootsCode[] = R"js(import * as engine from "@haniya/engine";
globalThis.__haniya_roots = [
  ["", globalThis], ["", engine],
  ["the prototype of array iterators", Object.getPrototypeOf([][Symbol.iterator]())],
  ["the prototype of string iterators", Object.getPrototypeOf(""[Symbol.iterator]())],
  ["the prototype of Map iterators", Object.getPrototypeOf(new Map().entries())],
  ["the prototype of Set iterators", Object.getPrototypeOf(new Set().values())],
  ["the prototype of RegExp iterators", Object.getPrototypeOf("".matchAll(/x/g))],
  ["the prototype of generator functions", Object.getPrototypeOf(function* () {})],
  ["the prototype of async functions", Object.getPrototypeOf(async () => {})],
  ["the prototype of async generator functions", Object.getPrototypeOf(async function* () {})],
];
)js";

void release(JSContext* ctx, const JSPropertyDescriptor& d) {
    JS_FreeValue(ctx, d.value);
    JS_FreeValue(ctx, d.getter);
    JS_FreeValue(ctx, d.setter);
}
}  // namespace

SharedObjects::~SharedObjects() {
    for (auto& o : objects_) {
        for (auto& p : o.properties) {
            release(ctx_, p.was);
            JS_FreeAtom(ctx_, p.key);
        }
        JS_FreeValue(ctx_, o.value);
        JS_FreeValue(ctx_, o.prototype);
    }
}

Status SharedObjects::remember(Instance& inst) {
    constexpr const char* file = "@haniya/engine/Shared.js";
    JSValue made = JS_Eval(ctx_, rootsCode, sizeof rootsCode - 1, file, JS_EVAL_TYPE_MODULE);
    if (JS_IsException(made)) return formatException(ctx_, inst, file);
    JS_FreeValue(ctx_, made);
    JSValue global = JS_GetGlobalObject(ctx_);
    JSValue roots = JS_GetPropertyStr(ctx_, global, "__haniya_roots");
    const JSAtom own = JS_NewAtom(ctx_, "__haniya_roots");
    JS_DeleteProperty(ctx_, global, own, 0);
    JS_FreeAtom(ctx_, own);
    JS_FreeValue(ctx_, global);
    for (std::uint32_t i = 0;; ++i) {
        JSValue root = JS_GetPropertyUint32(ctx_, roots, i);
        if (!JS_IsObject(root)) break;
        JSValue object = JS_GetPropertyUint32(ctx_, root, 1);
        add(object, jsReadStringProp(ctx_, root, "0"));
        JS_FreeValue(ctx_, object);
        JS_FreeValue(ctx_, root);
    }
    JS_FreeValue(ctx_, roots);
    walk();
    return {};
}

const std::string* SharedObjects::name(JSValueConst value) const {
    const auto it = JS_IsObject(value) ? index_.find(JS_VALUE_GET_PTR(value)) : index_.end();
    return it == index_.end() ? nullptr : &objects_[it->second].name;
}

void SharedObjects::add(JSValueConst value, const std::string& name) {
    if (!JS_IsObject(value) || !index_.emplace(JS_VALUE_GET_PTR(value), objects_.size()).second) return;
    objects_.push_back({JS_DupValue(ctx_, value), JS_GetPrototype(ctx_, value), JS_IsExtensible(ctx_, value) > 0, name, {}});
}

// Objects found on the way go to the end of the list, so the nearest name wins. Prototypes come last,
// because most have a better name.
void SharedObjects::walk() {
    for (std::size_t i = 0, prototypes = 0; i < objects_.size() || prototypes < objects_.size(); ++i) {
        if (i == objects_.size()) {
            for (const auto end = i; prototypes < end; ++prototypes) add(objects_[prototypes].prototype, "the prototype of " + objects_[prototypes].name);
            if (i == objects_.size()) break;
        }
        const auto value = objects_[i].value;
        const auto name = objects_[i].name;
        JSPropertyEnum* keys = nullptr;
        std::uint32_t count = 0;
        if (JS_GetOwnPropertyNames(ctx_, &keys, &count, value, JS_GPN_STRING_MASK | JS_GPN_SYMBOL_MASK) < 0) continue;
        std::vector<Property> all;
        for (std::uint32_t k = 0; k < count; ++k) {
            Property p{keys[k].atom, {}};
            if (JS_GetOwnProperty(ctx_, &p.was, value, p.key) <= 0) continue;
            JS_DupAtom(ctx_, p.key);
            const auto inner = nameOf(name, p.key);
            for (const auto& v : {p.was.value, p.was.getter, p.was.setter}) add(v, inner);
            all.push_back(p);
        }
        JS_FreePropertyEnum(ctx_, keys, count);
        objects_[i].properties = std::move(all);
    }
}

bool SharedObjects::same(JSValueConst a, JSValueConst b) const {
    if (JS_VALUE_GET_TAG(a) == JS_VALUE_GET_TAG(b) && JS_IsObject(a)) return JS_VALUE_GET_PTR(a) == JS_VALUE_GET_PTR(b);
    return JS_IsSameValue(ctx_, a, b);
}

std::string SharedObjects::nameOf(const std::string& object, JSAtom key) const {
    JSValue value = JS_AtomToValue(ctx_, key);
    const bool symbol = JS_IsSymbol(value);
    JS_FreeValue(ctx_, value);
    const char* text = JS_AtomToCString(ctx_, key);
    const std::string own = text ? text : "?";
    JS_FreeCString(ctx_, text);
    return symbol ? object + "[" + own + "]" : object.empty() ? own : object + "." + own;
}

void SharedObjects::changes(const std::function<void(const Change&)>& each) const {
    using Kind = Change::Kind;
    for (const auto& o : objects_) {
        const auto name = o.name.empty() ? std::string("globalThis") : o.name;
        JSValue prototype = JS_GetPrototype(ctx_, o.value);
        if (!same(prototype, o.prototype)) each({Kind::Prototype, "the prototype of " + name, {}, nullptr, prototype});
        JS_FreeValue(ctx_, prototype);
        if (o.extensible && JS_IsExtensible(ctx_, o.value) <= 0) each({Kind::Closed, name, {}});
        JSPropertyEnum* keys = nullptr;
        std::uint32_t count = 0;
        if (JS_GetOwnPropertyNames(ctx_, &keys, &count, o.value, JS_GPN_STRING_MASK | JS_GPN_SYMBOL_MASK) < 0) {
            JS_FreeValue(ctx_, JS_GetException(ctx_));
            continue;
        }
        std::size_t next = 0;  // Untouched objects keep the order of their properties.
        std::vector<bool> met(o.properties.size());
        for (std::uint32_t k = 0; k < count; ++k) {
            const auto key = keys[k].atom;
            auto at = next;
            if (at >= met.size() || o.properties[at].key != key)
                at = std::size_t(std::find_if(o.properties.begin(), o.properties.end(), [&](const Property& p) { return p.key == key; }) - o.properties.begin());
            JSPropertyDescriptor now{};
            if (JS_GetOwnProperty(ctx_, &now, o.value, key) <= 0) continue;
            if (at == met.size()) {
                each({Kind::Added, nameOf(o.name, key), nameOf({}, key), &now});
            } else {
                const auto& was = o.properties[at].was;
                met[at] = true;
                next = at + 1;
                if (now.flags != was.flags || !same(now.value, was.value) || !same(now.getter, was.getter) || !same(now.setter, was.setter))
                    each({Kind::Changed, nameOf(o.name, key), {}, &now});
            }
            release(ctx_, now);
        }
        JS_FreePropertyEnum(ctx_, keys, count);
        for (std::size_t p = 0; p < met.size(); ++p) if (!met[p]) each({Kind::Removed, nameOf(o.name, o.properties[p].key), {}});
    }
}
}
