// Turns the parameter object of gen.* and geometry.* into a content node.
#include "Internal.hpp"
#include <cmath>
#include <cstring>

namespace haniya::script {
namespace {

// A ring is x, y pairs in one flat array or TypedArray, or a list of [x, y] points.
Status parseRing(JSContext* ctx, JSValueConst val, content::Contour& out, const std::string& path) {
    std::vector<double> flat;
    std::int64_t len = 0;
    if (JS_IsArray(val)) JS_GetLength(ctx, val, &len);
    JSValue first = len ? JS_GetPropertyUint32(ctx, val, 0) : JS_UNDEFINED;
    const bool points = JS_IsArray(first);
    JS_FreeValue(ctx, first);
    if (points) {
        out.reserve(static_cast<std::size_t>(len));
        for (std::int64_t i = 0; i < len; ++i) {
            JSValue p = JS_GetPropertyUint32(ctx, val, static_cast<std::uint32_t>(i));
            float xy[2]{};
            const bool ok = JS_IsArray(p) && jsReadFloatArray(ctx, p, xy, 2);
            JS_FreeValue(ctx, p);
            if (!ok) return Error{ErrorCode::InvalidValue, path, "expected [x, y] with finite numbers at " + std::to_string(i)};
            out.push_back({xy[0], xy[1]});
        }
        return {};
    }
    if (!jsReadNumbers(ctx, val, flat))
        return Error{ErrorCode::InvalidValue, path, "each ring must be a flat [x0, y0, ...] array or a list of [x, y] points, all finite"};
    if (flat.size() % 2 != 0) return Error{ErrorCode::InvalidValue, path, "each ring must have an even number of coordinates"};
    out.reserve(flat.size() / 2);
    for (std::size_t i = 0; i < flat.size(); i += 2) out.push_back({static_cast<float>(flat[i]), static_cast<float>(flat[i + 1])});
    return {};
}

Status parseRings(JSContext* ctx, JSValueConst val, std::vector<content::Contour>& out, const std::string& path) {
    if (!JS_IsArray(val)) return Error{ErrorCode::InvalidValue, path, "rings must be an array of rings"};
    std::int64_t count = 0;
    JS_GetLength(ctx, val, &count);
    out.assign(static_cast<std::size_t>(count), {});
    for (std::int64_t r = 0; r < count; ++r) {
        JSValue ring = JS_GetPropertyUint32(ctx, val, static_cast<std::uint32_t>(r));
        auto err = parseRing(ctx, ring, out[static_cast<std::size_t>(r)], path + "[" + std::to_string(r) + "]");
        JS_FreeValue(ctx, ring);
        if (err) return err;
    }
    return {};
}

Status parseBlob(JSContext* ctx, JSValueConst val, content::Element element, std::vector<std::uint8_t>& out, const std::string& path) {
    const int type = JS_GetTypedArrayType(val);
    const bool exact = element == content::Element::Bytes || (element == content::Element::Float32 && type == JS_TYPED_ARRAY_FLOAT32) ||
                       (element == content::Element::Uint32 && type == JS_TYPED_ARRAY_UINT32);
    if (exact) {
        if (jsReadByteView(ctx, val, out)) return {};
        return Error{ErrorCode::InvalidValue, path, "expected a TypedArray that is still attached"};
    }
    std::vector<double> numbers;
    if (!jsReadNumbers(ctx, val, numbers)) return Error{ErrorCode::InvalidValue, path, "expected finite numbers"};
    out.resize(numbers.size() * 4);
    for (std::size_t i = 0; i < numbers.size(); ++i) {
        if (element == content::Element::Float32) {
            const auto v = static_cast<float>(numbers[i]);
            std::memcpy(out.data() + i * 4, &v, 4);
            continue;
        }
        if (numbers[i] < 0 || numbers[i] > 4294967295.0 || numbers[i] != std::floor(numbers[i]))
            return Error{ErrorCode::OutOfRange, path + "[" + std::to_string(i) + "]", "expected an unsigned 32-bit integer"};
        const auto v = static_cast<std::uint32_t>(numbers[i]);
        std::memcpy(out.data() + i * 4, &v, 4);
    }
    return {};
}

// { first, count, slot } objects, as createMesh takes them, become flat triples.
Status parseRanges(JSContext* ctx, JSValueConst val, std::vector<double>& out, const std::string& path) {
    std::int64_t len = 0;
    JS_GetLength(ctx, val, &len);
    for (std::int64_t i = 0; i < len; ++i) {
        JSValue item = JS_GetPropertyUint32(ctx, val, static_cast<std::uint32_t>(i));
        const auto where = path + "[" + std::to_string(i) + "]";
        std::uint32_t first = 0, count = 0, slot = 0;
        Status err;
        if (!JS_IsObject(item)) err = Error{ErrorCode::InvalidValue, where, "expected { first, count, slot }"};
        if (!err) err = jsOptUint32(ctx, item, "first", first, where + ".first");
        if (!err) err = jsOptUint32(ctx, item, "count", count, where + ".count");
        if (!err) err = jsOptUint32(ctx, item, "slot", slot, where + ".slot");
        JS_FreeValue(ctx, item);
        if (err) return err;
        out.insert(out.end(), {double(first), double(count), double(slot)});
    }
    return {};
}

}  // namespace

Status readOperatorParams(JSContext* ctx, JSValueConst obj, const std::string& op, const content::Operator& desc, content::Node& node) {
    return forEachJsOwnProp(ctx, obj, op, [&](const std::string& k, JSValueConst v) -> Status {
        if (JS_IsUndefined(v) || k == "key" || k == "lifetime" || k == "seed" || k == "member") return {};
        const std::string path = op + "." + k;
        if (k == "rings" && (desc.contours || desc.optionalContours)) return parseRings(ctx, v, node.rings, path);
        if (auto bends = readRigParams(ctx, obj, k, op, desc, node)) return *bends;
        const auto blob = desc.blobs.find(k);
        if (JS_IsNumber(v) || JS_IsBool(v)) {
            double d = JS_IsBool(v) ? JS_ToBool(ctx, v) : 0;
            if (JS_IsNumber(v) && !jsReadNumber(ctx, v, d)) return Error{ErrorCode::InvalidValue, path, "parameter must be finite"};
            node.params[k] = d;
        } else if (JS_IsString(v)) {
            node.options[k] = jsReadString(ctx, v);
        } else if (JS_GetTypedArrayType(v) >= 0) {
            if (blob == desc.blobs.end()) return Error{ErrorCode::InvalidValue, path, "this parameter does not take a TypedArray"};
            return parseBlob(ctx, v, blob->second, node.blobs[k], path);
        } else if (JS_IsArray(v)) {
            JSValue first = JS_GetPropertyUint32(ctx, v, 0);
            const bool ranges = k == "submeshes" && JS_IsObject(first);
            JS_FreeValue(ctx, first);
            if (ranges) return parseRanges(ctx, v, node.arrays[k], path);
            if (!jsReadNumbers(ctx, v, node.arrays[k])) return Error{ErrorCode::InvalidValue, path, "array parameter expects finite numbers"};
        } else {
            return Error{ErrorCode::InvalidValue, path, "unsupported operator parameter value type"};
        }
        return {};
    });
}

}  // namespace haniya::script
