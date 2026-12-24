// Copies plain values from one script heap to another: numbers, text, lists, objects, Map, Set, typed arrays and buffers.
// Memory of buffers is never copied by the receiver.
#include "Internal.hpp"
#include "Native/Describe.h"
#include <cstring>
#include <utility>

namespace haniya::script {
namespace {
enum class Tag : std::uint8_t { Undefined, Null, False, True, Number, Unsigned, Signed, Text, List, Object, Map, Set, Buffer, View, Seen };
constexpr int deepest = 2000;  // Levels of nesting, which take native stack.

struct Packer {
    JSContext* ctx;
    std::string_view what;
    Parcel out{};
    std::unordered_map<void*, std::uint32_t> seen{};  // Objects by the order they came up in.
    std::vector<JSValue> held{};
    JSValue plain = JS_GetClassProto(ctx, 1);  // Of ordinary objects.
    std::vector<JSValue>& moving = static_cast<Instance*>(JS_GetContextOpaque(ctx))->moving;
    std::string path{};

    ~Packer() {
        JS_FreeValue(ctx, plain);
        for (JSValue v : held) JS_FreeValue(ctx, v);
        for (JSValue v : std::exchange(moving, {})) JS_FreeValue(ctx, v);
    }
    template<class T> void put(const T& value) {
        const auto* bytes = reinterpret_cast<const std::uint8_t*>(&value);
        out.shape.insert(out.shape.end(), bytes, bytes + sizeof value);
    }
    void put(Tag tag) { out.shape.push_back(std::uint8_t(tag)); }
    Status text(JSValueConst v) {
        std::size_t size = 0;
        const char* s = JS_ToCStringLen(ctx, &size, v);
        if (!s) return thrown();
        put(std::uint64_t(size));
        out.shape.insert(out.shape.end(), s, s + size);
        JS_FreeCString(ctx, s);
        return {};
    }
    Error wrong(const std::string& why) const { return Error{ErrorCode::InvalidValue, std::string(what) + path, why}; }
    Error thrown() const {
        JSValue error = JS_GetException(ctx);
        const char* s = JS_ToCString(ctx, error);
        auto problem = wrong(s ? s : "cannot be read");
        JS_FreeCString(ctx, s);
        JS_FreeValue(ctx, error);
        return problem;
    }
    // At one level further down, where `name` is in it.
    Status below(const std::string& name, JSValue value, int depth) {
        const auto size = path.size();
        path += name;
        Status err = JS_IsException(value) ? Status{thrown()} : write(value, depth + 1);
        JS_FreeValue(ctx, value);
        path.resize(size);
        return err;
    }

    Status buffer(JSValueConst v) {
        if (const auto it = seen.find(JS_VALUE_GET_PTR(v)); it != seen.end()) return put(it->second), Status{};
        const auto same = [&](JSValue m) { return JS_VALUE_GET_PTR(m) == JS_VALUE_GET_PTR(v); };
        if (std::any_of(moving.begin(), moving.end(), same)) {
            out.blocks.push_back(Block::take(ctx, v));
        } else {
            std::size_t size = 0;
            const auto* data = JS_GetArrayBuffer(ctx, &size, v);
            JSValue copy = data || !JS_HasException(ctx) ? JS_NewArrayBufferCopy(ctx, data, size) : JS_EXCEPTION;
            if (JS_IsException(copy)) return thrown();
            out.blocks.push_back(Block::take(ctx, copy));
            JS_FreeValue(ctx, copy);
        }
        held.push_back(JS_DupValue(ctx, v));
        const auto index = std::uint32_t(out.blocks.size() - 1);
        seen.emplace(JS_VALUE_GET_PTR(v), index);
        return put(index), Status{};
    }

    Status write(JSValueConst v, int depth) {
        if (JS_IsUndefined(v)) return put(Tag::Undefined), Status{};
        if (JS_IsNull(v)) return put(Tag::Null), Status{};
        if (JS_IsBool(v)) return put(JS_ToBool(ctx, v) ? Tag::True : Tag::False), Status{};
        if (JS_IsNumber(v)) {
            double d = 0;
            JS_ToFloat64(ctx, &d, v);
            put(Tag::Number);
            put(d);
            return {};
        }
        if (JS_IsBigInt(v)) {
            std::uint64_t u = 0;
            if (hnUnsigned64(v, &u)) return put(Tag::Unsigned), put(u), Status{};
            std::int64_t i = 0;
            JS_ToBigInt64(ctx, &i, v);
            JSValue back = JS_NewBigInt64(ctx, i);
            const bool exact = JS_IsStrictEqual(ctx, v, back);
            JS_FreeValue(ctx, back);
            if (!exact) return wrong("a bigint must fit into 64 bits");
            return put(Tag::Signed), put(i), Status{};
        }
        if (JS_IsString(v)) return put(Tag::Text), text(v);
        if (!JS_IsObject(v)) return wrong("a symbol cannot be sent");
        if (depth > deepest) return path.resize(std::min<std::size_t>(path.size(), 40)), wrong("is nested more than " + std::to_string(deepest) + " levels deep");

        if (const int type = JS_GetTypedArrayType(v); type >= 0) {
            std::size_t offset = 0, bytes = 0, each = 0;
            JSValue memory = JS_GetTypedArrayBuffer(ctx, v, &offset, &bytes, &each);
            if (JS_IsException(memory)) return thrown();
            put(Tag::View);
            put(std::uint8_t(type));
            put(std::uint64_t(offset));
            put(std::uint64_t(bytes / each));
            auto err = buffer(memory);
            JS_FreeValue(ctx, memory);
            return err;
        }
        if (JS_IsArrayBuffer(v)) return put(Tag::Buffer), buffer(v);
        if (const auto it = seen.find(JS_VALUE_GET_PTR(v)); it != seen.end()) return put(Tag::Seen), put(it->second), Status{};
        const auto number = std::uint32_t(objects_++);
        seen.emplace(JS_VALUE_GET_PTR(v), number);
        held.push_back(JS_DupValue(ctx, v));

        if (JS_IsArray(v)) return list(v, Tag::List, "[", depth);
        if (JS_IsMap(v) || JS_IsSet(v)) {  // As the list of what is in it.
            JSValue global = JS_GetGlobalObject(ctx), array = JS_GetPropertyStr(ctx, global, "Array"), from = JS_GetPropertyStr(ctx, array, "from");
            JSValueConst arg = v;
            JSValue items = JS_Call(ctx, from, array, 1, &arg);
            for (JSValue each : {global, array, from}) JS_FreeValue(ctx, each);
            if (JS_IsException(items)) return thrown();
            held.push_back(items);
            return list(items, JS_IsMap(v) ? Tag::Map : Tag::Set, JS_IsMap(v) ? "<entry " : "<value ", depth);
        }
        if (JS_IsFunction(ctx, v)) return wrong("is a function; name a task and send values only");
        JSValue proto = JS_GetPrototype(ctx, v);
        const bool simple = JS_IsNull(proto) || (JS_IsObject(proto) && JS_VALUE_GET_PTR(proto) == JS_VALUE_GET_PTR(plain));
        std::string kind;
        if (!simple) {
            JSValue made = JS_GetPropertyStr(ctx, v, "constructor");
            kind = JS_IsObject(made) ? jsReadStringProp(ctx, made, "name") : "";
            JS_FreeValue(ctx, made);
        }
        JS_FreeValue(ctx, proto);
        if (!simple) return wrong("is a " + (kind.empty() ? "object with methods" : kind) + ", which would lose its methods; send plain values and make a new one there");

        JSPropertyEnum* props = nullptr;
        std::uint32_t count = 0;
        if (JS_GetOwnPropertyNames(ctx, &props, &count, v, JS_GPN_STRING_MASK | JS_GPN_ENUM_ONLY) != 0) return thrown();
        put(Tag::Object);
        put(std::uint64_t(count));
        Status err;
        for (std::uint32_t i = 0; i < count && !err; ++i) {
            JSValue name = JS_AtomToString(ctx, props[i].atom);
            err = text(name);
            if (!err) err = below("." + jsReadString(ctx, name), JS_GetProperty(ctx, v, props[i].atom), depth);
            JS_FreeValue(ctx, name);
        }
        JS_FreePropertyEnum(ctx, props, count);
        return err;
    }

    Status list(JSValueConst v, Tag tag, const char* open, int depth) {
        std::int64_t count = 0;
        if (JS_GetLength(ctx, v, &count) != 0) return thrown();
        put(tag);
        put(std::uint64_t(count));
        for (std::int64_t i = 0; i < count; ++i)
            if (auto err = below(open + std::to_string(i) + (*open == '[' ? "]" : ">"), JS_GetPropertyInt64(ctx, v, i), depth)) return err;
        return {};
    }
    std::size_t objects_{};
};

// Trusts what Packer wrote.
struct Unpacker {
    JSContext* ctx;
    Parcel in;
    std::size_t at{};
    std::vector<JSValue> objects{}, buffers = std::vector<JSValue>(in.blocks.size(), JS_UNDEFINED);  // Objects are held by what they are in.

    ~Unpacker() { for (JSValue v : buffers) JS_FreeValue(ctx, v); }
    template<class T> T get() {
        T value;
        std::memcpy(&value, in.shape.data() + at, sizeof value);
        at += sizeof value;
        return value;
    }
    std::string_view text() {
        const auto size = std::size_t(get<std::uint64_t>());
        const std::string_view out(reinterpret_cast<const char*>(in.shape.data() + at), size);
        at += size;
        return out;
    }
    JSValue buffer() {
        auto& made = buffers[get<std::uint32_t>()];
        if (JS_IsUndefined(made)) made = std::move(in.blocks[std::size_t(&made - buffers.data())]).adopt(ctx);
        return JS_DupValue(ctx, made);
    }
    JSValue read() {
        switch (const auto tag = Tag(get<std::uint8_t>())) {
        case Tag::Undefined: return JS_UNDEFINED;
        case Tag::Null: return JS_NULL;
        case Tag::False: return JS_FALSE;
        case Tag::True: return JS_TRUE;
        case Tag::Number: return JS_NewNumber(ctx, get<double>());
        case Tag::Unsigned: return JS_NewBigUint64(ctx, get<std::uint64_t>());
        case Tag::Signed: return JS_NewBigInt64(ctx, get<std::int64_t>());
        case Tag::Text: {
            const auto s = text();
            return JS_NewStringLen(ctx, s.data(), s.size());
        }
        case Tag::Seen: return JS_DupValue(ctx, objects[get<std::uint32_t>()]);
        case Tag::Buffer: return buffer();
        case Tag::View: {
            const auto type = JSTypedArrayEnum(get<std::uint8_t>());
            const auto offset = get<std::uint64_t>(), count = get<std::uint64_t>();
            JSValue args[]{buffer(), JS_NewInt64(ctx, std::int64_t(offset)), JS_NewInt64(ctx, std::int64_t(count))};
            JSValue out = JS_IsException(args[0]) ? JS_EXCEPTION : JS_NewTypedArray(ctx, 3, args, type);
            JS_FreeValue(ctx, args[0]);
            return out;
        }
        case Tag::Object: {
            JSValue out = JS_NewObject(ctx);
            objects.push_back(out);
            for (auto count = get<std::uint64_t>(); count; --count) {
                const auto name = text();
                const JSAtom atom = JS_NewAtomLen(ctx, name.data(), name.size());
                const int put = JS_DefinePropertyValue(ctx, out, atom, read(), JS_PROP_C_W_E);
                JS_FreeAtom(ctx, atom);
                if (put < 0) return JS_FreeValue(ctx, out), JS_EXCEPTION;
            }
            return out;
        }
        case Tag::List: return list(JS_NewArray(ctx));
        case Tag::Map:
        case Tag::Set: {
            JSValue global = JS_GetGlobalObject(ctx), type = JS_GetPropertyStr(ctx, global, tag == Tag::Map ? "Map" : "Set");
            JSValue out = JS_CallConstructor(ctx, type, 0, nullptr);
            objects.push_back(out);
            const JSAtom add = JS_NewAtom(ctx, tag == Tag::Map ? "set" : "add");
            bool failed = JS_IsException(out);
            for (auto count = get<std::uint64_t>(); count && !failed; --count) {
                JSValue item = read(), args[2]{item, JS_UNDEFINED};
                if (tag == Tag::Map && !JS_IsException(item)) {
                    args[0] = JS_GetPropertyUint32(ctx, item, 0);
                    args[1] = JS_GetPropertyUint32(ctx, item, 1);
                }
                JSValue done = JS_IsException(item) ? JS_EXCEPTION : JS_Invoke(ctx, out, add, tag == Tag::Map ? 2 : 1, args);
                failed = JS_IsException(done);
                JS_FreeValue(ctx, done);
                if (tag == Tag::Map && !JS_IsException(item)) JS_FreeValue(ctx, args[0]), JS_FreeValue(ctx, args[1]);
                JS_FreeValue(ctx, item);
            }
            JS_FreeAtom(ctx, add);
            JS_FreeValue(ctx, type);
            JS_FreeValue(ctx, global);
            if (failed) return JS_FreeValue(ctx, out), JS_EXCEPTION;
            return out;
        }
        }
        return JS_UNDEFINED;
    }
    JSValue list(JSValue out) {
        objects.push_back(out);
        const auto count = get<std::uint64_t>();
        for (std::uint64_t i = 0; i < count; ++i)
            if (JS_DefinePropertyValueUint32(ctx, out, std::uint32_t(i), read(), JS_PROP_C_W_E) < 0) return JS_FreeValue(ctx, out), JS_EXCEPTION;
        return out;
    }
};
}  // namespace

std::string Parcel::digest() const {
    base::Hasher h;
    const auto add = [&](std::span<const std::uint8_t> bytes) { h.text({reinterpret_cast<const char*>(bytes.data()), bytes.size()}); };
    add(shape);
    for (const auto& block : blocks) add(block.bytes());
    return base::hex(h.value());
}

Result<Parcel> pack(JSContext* ctx, JSValueConst value, std::string_view what) {
    Packer packer{ctx, what};
    if (auto err = packer.write(value, 0)) return *err;
    return std::move(packer.out);
}

JSValue unpack(JSContext* ctx, Parcel parcel) { return Unpacker{ctx, std::move(parcel)}.read(); }
}  // namespace haniya::script
