// ctx.debug and ctx.measure: development aids that do nothing when the host has no use for them.
#include "Internal.hpp"
#include <chrono>
#include <cmath>
#include <numbers>
#include <ostream>

namespace haniya::script {
namespace {
using render::Vec3;

struct Pen {
    DebugLine line;  // Colour and duration, with the ends to come.
    std::vector<DebugLine> lines;
    void draw(Vec3 a, Vec3 b) {
        line.from = a;
        line.to = b;
        lines.push_back(line);
    }
};

enum class Shape { Line, Path, Arrow, Box, Sphere, Axes };
constexpr const char* names[] = {"line", "path", "arrow", "box", "sphere", "axes"};

bool point(JSContext* ctx, JSValueConst v, Vec3& out) {
    float p[3];
    if (!jsReadFloatArray(ctx, v, p, 3)) return false;
    out = {p[0], p[1], p[2]};
    return true;
}

Status options(JSContext* ctx, JSValueConst v, Pen& pen, base::Quat& rotation, bool& closed, bool& colored, const std::string& at) {
    if (JS_IsUndefined(v)) return {};
    if (!JS_IsObject(v)) return Error{ErrorCode::InvalidValue, at, "expected options such as { color: [1, 0, 0], seconds: 2 }"};
    JSValue color = JS_GetPropertyStr(ctx, v, "color");
    colored = !JS_IsUndefined(color);
    float c[4]{1, 1, 1, 1};
    const bool ok = !colored || jsReadFloatArray(ctx, color, c, 4) || jsReadFloatArray(ctx, color, c, 3);
    JS_FreeValue(ctx, color);
    if (!ok) return Error{ErrorCode::InvalidValue, at + ".color", "expected [r, g, b] or [r, g, b, a]"};
    if (colored) pen.line.color = {c[0], c[1], c[2], c[3]};
    if (auto e = jsOptFloat(ctx, v, "seconds", pen.line.seconds, at + ".seconds")) return e;
    float r[4]{0, 0, 0, 1};
    if (auto e = jsOptFloatArray(ctx, v, "rotation", r, 4, at + ".rotation")) return e;
    rotation = {r[0], r[1], r[2], r[3]};
    return jsOptBool(ctx, v, "closed", closed, at + ".closed");
}

JSValue jsDebug(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv, int magic) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    if (!inst->host->services.debugLines) return JS_UNDEFINED;
    const auto shape = Shape(magic);
    const auto at = std::string("debug.") + names[magic];
    if (!inst->stepCtx) return throwError(ctx, Error{ErrorCode::Locked, at, "outside step"});
    const auto arg = [&](int i) { return i < argc ? argv[i] : JSValueConst(JS_UNDEFINED); };
    const auto bad = [&](const char* expected) { return throwError(ctx, Error{ErrorCode::InvalidValue, at, std::string("expected ") + expected}); };

    Pen pen;
    base::Quat q;
    bool closed = false, colored = false;
    if (auto e = options(ctx, arg(shape == Shape::Path ? 1 : 2), pen, q, closed, colored, at)) return throwError(ctx, *e);

    Vec3 a, b;
    double size = 1;
    switch (shape) {
    case Shape::Line:
        if (!point(ctx, arg(0), a) || !point(ctx, arg(1), b)) return bad("(from, to, options)");
        pen.draw(a, b);
        break;
    case Shape::Arrow: {
        if (!point(ctx, arg(0), a) || !point(ctx, arg(1), b)) return bad("(from, to, options)");
        pen.draw(a, b);
        const auto d = b - a;
        const float length = base::length(d);
        if (length == 0) break;
        const auto forward = d * (1 / length);
        const auto n = cross(forward, std::abs(forward.y) < 0.9f ? Vec3{0, 1, 0} : Vec3{1, 0, 0});
        const auto side = n * (length * 0.06f / base::length(n)), up = cross(forward, side);
        const auto neck = b - forward * (length * 0.15f);
        for (const auto& s : {side, side * -1, up, up * -1}) pen.draw(neck + s, b);
        break;
    }
    case Shape::Path: {
        std::int64_t count = 0;
        if (!JS_IsArray(arg(0)) || JS_GetLength(ctx, arg(0), &count) != 0 || count < 2) return bad("(list of at least 2 points, options)");
        Vec3 first, last;
        for (std::int64_t i = 0; i < count; ++i) {
            JSValue p = JS_GetPropertyUint32(ctx, arg(0), std::uint32_t(i));
            const bool ok = point(ctx, p, a);
            JS_FreeValue(ctx, p);
            if (!ok) return bad("points as [x, y, z]");
            if (i) pen.draw(last, a);
            else first = a;
            last = a;
        }
        if (closed) pen.draw(last, first);
        break;
    }
    case Shape::Box: {
        if (!point(ctx, arg(0), a) || !point(ctx, arg(1), b)) return bad("(center, size, options)");
        const auto corner = [&](int i) {
            return a + rotate(q, {(i & 1 ? .5f : -.5f) * b.x, (i & 2 ? .5f : -.5f) * b.y, (i & 4 ? .5f : -.5f) * b.z});
        };
        for (int i = 0; i < 8; ++i)
            for (int axis : {1, 2, 4})
                if (!(i & axis)) pen.draw(corner(i), corner(i | axis));
        break;
    }
    case Shape::Sphere: {
        if (!point(ctx, arg(0), a) || !jsReadNumber(ctx, arg(1), size)) return bad("(center, radius, options)");
        constexpr int parts = 32;
        for (int axis = 0; axis < 3; ++axis) {
            const auto on = [&](int i) {
                const float t = float(i) * 2 * std::numbers::pi_v<float> / parts, c = std::cos(t) * float(size), s = std::sin(t) * float(size);
                return a + (axis == 0 ? Vec3{0, c, s} : axis == 1 ? Vec3{c, 0, s} : Vec3{c, s, 0});
            };
            for (int i = 0; i < parts; ++i) pen.draw(on(i), on(i + 1));
        }
        break;
    }
    case Shape::Axes:
        if (!point(ctx, arg(0), a) || (argc > 1 && !JS_IsUndefined(argv[1]) && !jsReadNumber(ctx, argv[1], size))) return bad("(position, length, options)");
        for (int axis = 0; axis < 3; ++axis) {
            if (!colored) pen.line.color = {axis == 0 ? 1.f : .1f, axis == 1 ? 1.f : .1f, axis == 2 ? 1.f : .1f, 1};
            pen.draw(a, a + rotate(q, Vec3{axis == 0 ? 1.f : 0, axis == 1 ? 1.f : 0, axis == 2 ? 1.f : 0} * float(size)));
        }
        break;
    }
    inst->host->services.debugLines(pen.lines);
    return JS_UNDEFINED;
}

JSValue jsMeasure(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    if (argc < 2 || !JS_IsString(argv[0]) || !JS_IsFunction(ctx, argv[1]))
        return throwError(ctx, Error{ErrorCode::InvalidValue, "measure", "expected (name, function)"});
    const auto& report = inst->host->services.partTime;
    if (!report) return JS_Call(ctx, argv[1], JS_UNDEFINED, 0, nullptr);
    using Clock = std::chrono::steady_clock;
    const auto start = Clock::now();
    JSValue out = JS_Call(ctx, argv[1], JS_UNDEFINED, 0, nullptr);
    report(inst->activeSystem, jsReadString(ctx, argv[0]), std::chrono::duration<double, std::milli>(Clock::now() - start).count());
    return out;
}
}  // namespace

void attachDevelopment(JSContext* ctx, JSValue obj, Instance& inst) {
    JSValue debug = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, debug, "enabled", JS_NewBool(ctx, bool(inst.host->services.debugLines)));
    for (int i = 0; i < int(std::size(names)); ++i)
        JS_SetPropertyStr(ctx, debug, names[i], JS_NewCFunctionMagic(ctx, jsDebug, names[i], 3, JS_CFUNC_generic_magic, i));
    JS_SetPropertyStr(ctx, obj, "debug", debug);
    JS_SetPropertyStr(ctx, obj, "measure", JS_NewCFunction(ctx, jsMeasure, "measure", 2));
}

void emitDebugDts(std::ostream& out) {
    out << R"(  export interface DebugOptions {
    color?: readonly [number, number, number] | readonly [number, number, number, number];
    /** Kept for this long; otherwise for the step it is drawn in. */
    seconds?: number;
  }
  /** Lines in the world, over the picture of the first camera, in captures and the preview. The player never draws them and
      these calls do nothing there; put work that only prepares them behind `if (ctx.debug.enabled)`. */
  export interface DebugDraw {
    readonly enabled: boolean;
    line(from: ReadonlyVec3, to: ReadonlyVec3, options?: DebugOptions): void;
    arrow(from: ReadonlyVec3, to: ReadonlyVec3, options?: DebugOptions): void;
    path(points: readonly ReadonlyVec3[], options?: DebugOptions & { closed?: boolean }): void;
    box(center: ReadonlyVec3, size: ReadonlyVec3, options?: DebugOptions & { rotation?: ReadonlyVec4 }): void;
    sphere(center: ReadonlyVec3, radius: number, options?: DebugOptions): void;
    /** x red, y green, z blue. */
    axes(position: ReadonlyVec3, length?: number, options?: DebugOptions & { rotation?: ReadonlyVec4 }): void;
  }
)";
}

}  // namespace haniya::script
