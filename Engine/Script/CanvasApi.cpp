// Native drawing for CanvasTexture; Lib/Canvas.js checks most arguments and keeps the state.
#include "Internal.hpp"
#include <haniya/content/Canvas.hpp>
#include <cmath>
#include <cstring>

namespace haniya::script {
namespace {
namespace canvas = content::canvas;

Error invalid(const char* path, const char* message) { return {ErrorCode::InvalidValue, path, message}; }

// A Uint8Array in place. It stays valid while the value is alive and no script runs.
std::span<std::uint8_t> bytesOf(JSContext* ctx, JSValueConst v) {
    std::size_t off = 0, len = 0, bpe = 0, total = 0;
    JSValue ab = JS_GetTypedArrayBuffer(ctx, v, &off, &len, &bpe);
    if (JS_IsException(ab)) {
        JS_FreeValue(ctx, JS_GetException(ctx));
        return {};
    }
    auto* data = JS_GetArrayBuffer(ctx, &total, ab);
    JS_FreeValue(ctx, ab);
    return data ? std::span(data + off, len) : std::span<std::uint8_t>{};
}

std::string field(JSContext* ctx, JSValueConst obj, const char* key) { return jsReadStringProp(ctx, obj, key); }

std::vector<double> numbers(JSContext* ctx, JSValueConst obj, const char* key) {
    std::vector<double> out;
    JSValue v = JS_GetPropertyStr(ctx, obj, key);
    if (!jsReadNumbers(ctx, v, out)) out.clear();
    JS_FreeValue(ctx, v);
    return out;
}

canvas::Matrix matrixOf(const std::vector<double>& m) {
    return m.size() == 6 ? canvas::Matrix{m[0], m[1], m[2], m[3], m[4], m[5]} : canvas::Matrix{};
}

struct Target {
    canvas::Surface surface;
    Status error;
};
// (pixels, width, height, clip, alpha)
Target target(JSContext* ctx, JSValueConst* argv) {
    Target t;
    auto& s = t.surface;
    double alpha = 1;
    JS_ToUint32(ctx, &s.width, argv[1]);
    JS_ToUint32(ctx, &s.height, argv[2]);
    jsReadNumber(ctx, argv[4], alpha);
    s.pixels = bytesOf(ctx, argv[0]);
    s.alpha = float(alpha);
    if (!JS_IsNull(argv[3])) s.clip = bytesOf(ctx, argv[3]);
    const auto count = std::size_t(s.width) * s.height;
    if (!count || s.pixels.size() != count * 4 || (!JS_IsNull(argv[3]) && s.clip.size() != count))
        t.error = invalid("canvas", "the pixels of this canvas were detached");
    return t;
}

// Path commands in canvas pixels once `matrix` is applied.
Result<canvas::Path> pathOf(JSContext* ctx, JSValueConst v, const canvas::Matrix& matrix) {
    std::vector<double> commands;
    if (!jsReadNumbers(ctx, v, commands)) return invalid("path", "coordinates must be finite numbers");
    auto path = canvas::flatten(commands, std::sqrt(std::abs(matrix.area())));
    if (auto* flat = std::get_if<canvas::Path>(&path))
        for (auto& line : *flat)
            for (auto& p : line.points) p = matrix(p);
    return path;
}

canvas::Paint paintOf(JSContext* ctx, JSValueConst v) {
    using Kind = canvas::Paint::Kind;
    canvas::Paint paint;
    const auto kind = field(ctx, v, "kind");
    if (kind == "erase") {
        paint.kind = Kind::Erase;
        return paint;
    }
    if (kind == "solid") {
        const auto c = numbers(ctx, v, "color");
        for (std::size_t i = 0; i < 4 && i < c.size(); ++i) paint.color[i] = float(c[i]);
        return paint;
    }
    paint.matrix = matrixOf(numbers(ctx, v, "matrix"));
    if (kind == "picture") {
        paint.kind = Kind::Picture;
        JSValue pixels = JS_GetPropertyStr(ctx, v, "pixels");
        paint.picture.pixels = bytesOf(ctx, pixels);
        JS_FreeValue(ctx, pixels);  // The paint object still holds it.
        (void)jsOptUint32(ctx, v, "width", paint.picture.width, "width");
        (void)jsOptUint32(ctx, v, "height", paint.picture.height, "height");
        if (paint.picture.pixels.empty() || paint.picture.pixels.size() != std::size_t(paint.picture.width) * paint.picture.height * 4)
            paint.color[3] = 0, paint.kind = Kind::Solid;
        return paint;
    }
    const auto g = numbers(ctx, v, "geometry"), stops = numbers(ctx, v, "stops");
    for (std::size_t i = 0; i + 4 < stops.size(); i += 5)
        paint.stops.push_back({stops[i], {float(stops[i + 1]), float(stops[i + 2]), float(stops[i + 3]), float(stops[i + 4])}});
    if (paint.stops.empty()) {  // As on an HTML canvas, a gradient without colours paints nothing.
        paint.color[3] = 0;
        return paint;
    }
    if (kind == "linear") {
        paint.kind = Kind::Linear;
        paint.from = {g[0], g[1]};
        paint.to = {g[2], g[3]};
    } else {
        paint.kind = Kind::Radial;
        paint.from = {g[0], g[1]};
        paint.fromRadius = g[2];
        paint.to = {g[3], g[4]};
        paint.toRadius = g[5];
    }
    return paint;
}

// fill(pixels, width, height, clip, alpha, path, evenOdd, paint, matrix?)
JSValue jsFill(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    std::vector<double> m;
    if (argc > 8) jsReadNumbers(ctx, argv[8], m);
    auto path = pathOf(ctx, argv[5], matrixOf(m));
    if (auto* err = std::get_if<Error>(&path)) return throwError(ctx, *err);
    const auto paint = paintOf(ctx, argv[7]);
    const auto to = target(ctx, argv);
    if (to.error) return throwError(ctx, *to.error);
    canvas::fill(to.surface, std::get<canvas::Path>(path), paint, JS_ToBool(ctx, argv[6]) != 0);
    return JS_UNDEFINED;
}

// stroke(pixels, width, height, clip, alpha, path, paint, pathMatrix, penMatrix, width, cap, join, miterLimit)
JSValue jsStroke(JSContext* ctx, JSValueConst, int, JSValueConst* argv) {
    std::vector<double> pathMatrix, penMatrix;
    jsReadNumbers(ctx, argv[7], pathMatrix);
    jsReadNumbers(ctx, argv[8], penMatrix);
    auto parsed = pathOf(ctx, argv[5], matrixOf(pathMatrix));
    if (auto* err = std::get_if<Error>(&parsed)) return throwError(ctx, *err);
    auto& path = std::get<canvas::Path>(parsed);
    const auto pen = matrixOf(penMatrix);
    const auto back = pen.inverse();
    if (!back) return JS_UNDEFINED;  // Scaled to nothing.
    for (auto& line : path)
        for (auto& p : line.points) p = (*back)(p);
    canvas::Stroke stroke;
    jsReadNumber(ctx, argv[9], stroke.width);
    jsReadNumber(ctx, argv[12], stroke.miterLimit);
    const auto cap = jsReadString(ctx, argv[10]), join = jsReadString(ctx, argv[11]);
    stroke.cap = cap == "round" ? canvas::Cap::Round : cap == "square" ? canvas::Cap::Square : canvas::Cap::Butt;
    stroke.join = join == "round" ? canvas::Join::Round : join == "bevel" ? canvas::Join::Bevel : canvas::Join::Miter;
    const auto paint = paintOf(ctx, argv[6]);
    const auto to = target(ctx, argv);
    if (to.error) return throwError(ctx, *to.error);
    canvas::fill(to.surface, canvas::outline(path, stroke, pen), paint);
    return JS_UNDEFINED;
}

// mask(width, height, path, evenOdd, within) -> Uint8Array
JSValue jsMask(JSContext* ctx, JSValueConst, int, JSValueConst* argv) {
    std::uint32_t width = 0, height = 0;
    JS_ToUint32(ctx, &width, argv[0]);
    JS_ToUint32(ctx, &height, argv[1]);
    auto path = pathOf(ctx, argv[2], {});
    if (auto* err = std::get_if<Error>(&path)) return throwError(ctx, *err);
    const auto within = JS_IsNull(argv[4]) ? std::span<std::uint8_t>{} : bytesOf(ctx, argv[4]);
    const auto out = canvas::mask(width, height, std::get<canvas::Path>(path), JS_ToBool(ctx, argv[3]) != 0, within);
    return JS_NewUint8ArrayCopy(ctx, out.data(), out.size());
}

// text(string, style) -> metrics and the outline as path commands, y up
JSValue jsText(JSContext* ctx, JSValueConst, int, JSValueConst* argv) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    if (!inst || !inst->host->services.textOutline)
        return throwError(ctx, Error{ErrorCode::Unsupported, "CanvasTexture.text", "text service is not enabled"});
    TextContent text;
    if (auto err = parseText(ctx, argv[0], argv[1], text, "CanvasTexture.text")) return throwError(ctx, *err);
    auto res = inst->host->services.textOutline(text);
    if (auto* err = std::get_if<Error>(&res)) return throwError(ctx, *err);
    const auto& outline = std::get<TextOutline>(res);
    const auto& m = outline.metrics;
    JSValue out = JS_NewObject(ctx);
    const auto put = [&](const char* key, double value) { JS_SetPropertyStr(ctx, out, key, JS_NewFloat64(ctx, value)); };
    put("width", m.width);
    put("height", m.height);
    put("top", m.top);
    put("bottom", m.bottom);
    put("lines", m.lines);
    put("missing", double(m.missing));
    JSValue parts = JS_NewArray(ctx), pictures = JS_NewArray(ctx);
    for (std::uint32_t i = 0; i < outline.parts.size(); ++i) {
        const auto& part = outline.parts[i];
        JSValue one = JS_NewObject(ctx);
        JS_SetPropertyStr(ctx, one, "span", JS_NewUint32(ctx, part.span));
        JS_SetPropertyStr(ctx, one, "path", jsNewTypedArray(ctx, JS_TYPED_ARRAY_FLOAT64, part.commands.data(), part.commands.size() * sizeof(double)));
        JS_SetPropertyUint32(ctx, parts, i, one);
    }
    for (std::uint32_t i = 0; i < outline.pictures.size(); ++i) {
        const auto& picture = outline.pictures[i];
        JSValue one = JS_NewObject(ctx);
        for (const auto& [key, value] : {std::pair{"left", picture.box[0]}, {"bottom", picture.box[1]}, {"right", picture.box[2]}, {"top", picture.box[3]}, {"width", float(picture.width)}, {"height", float(picture.height)}})
            JS_SetPropertyStr(ctx, one, key, JS_NewFloat64(ctx, value));
        JS_SetPropertyStr(ctx, one, "pixels", jsNewTypedArray(ctx, JS_TYPED_ARRAY_UINT8, picture.pixels.data(), picture.pixels.size()));
        JS_SetPropertyUint32(ctx, pictures, i, one);
    }
    JS_SetPropertyStr(ctx, out, "parts", parts);
    JS_SetPropertyStr(ctx, out, "pictures", pictures);
    return out;
}

}  // namespace

JSValue jsNewTypedArray(JSContext* ctx, JSTypedArrayEnum type, const void* data, std::size_t bytes) {
    JSValue buffer = JS_NewArrayBufferCopy(ctx, static_cast<const std::uint8_t*>(data), bytes);
    if (JS_IsException(buffer)) return buffer;
    JSValue out = JS_NewTypedArray(ctx, 1, &buffer, type);
    JS_FreeValue(ctx, buffer);
    return out;
}

void attachCanvasNatives(JSContext* ctx, JSValue native) {
    JS_SetPropertyStr(ctx, native, "fill", JS_NewCFunction(ctx, jsFill, "fill", 9));
    JS_SetPropertyStr(ctx, native, "stroke", JS_NewCFunction(ctx, jsStroke, "stroke", 13));
    JS_SetPropertyStr(ctx, native, "mask", JS_NewCFunction(ctx, jsMask, "mask", 5));
    JS_SetPropertyStr(ctx, native, "text", JS_NewCFunction(ctx, jsText, "text", 2));
}

}  // namespace haniya::script
