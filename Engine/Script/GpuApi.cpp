// ctx.pick and ctx.readTexture, readTarget and readBuffer: questions for the graphics card; see Lib/Gpu.js.
#include "Internal.hpp"
#include <haniya/render/Pixels.hpp>
#include <ostream>

namespace haniya::script {
namespace {
constexpr const char* numberNames[] = {"Uint8", "Uint16", "Uint32", "Int8", "Int16", "Int32", "Float32"};

Status readRegion(JSContext* ctx, JSValueConst opts, GpuRequest& out, const std::string& path) {
    if (JS_IsUndefined(opts)) return {};
    if (!JS_IsObject(opts)) return Error{ErrorCode::InvalidValue, path, "expected options such as { x: 0, y: 0, width: 1, height: 1 }"};
    for (const auto& [name, to] : {std::pair{JsName{"mip"}, &out.mip}, std::pair{JsName{"layer"}, &out.layer}, std::pair{JsName{"x"}, &out.left},
                                   std::pair{JsName{"y"}, &out.top}, std::pair{JsName{"width"}, &out.width}, std::pair{JsName{"height"}, &out.height}})
        if (auto e = jsOptUint32(ctx, opts, name, *to, path + "." + name.text)) return e;
    return {};
}

Status outside(const std::string& path, std::uint32_t width, std::uint32_t height, std::uint32_t layers) {
    return Error{ErrorCode::OutOfRange, path, "the region lies outside the image of " + std::to_string(width) + "x" + std::to_string(height) + " and " + std::to_string(layers) + " layers"};
}

// What games loaded or made themselves is known without asking.
JSValue known(JSContext* ctx, const render::TextureData& t, const GpuRequest& r) {
    const auto width = r.width ? r.width : t.width - r.left, height = r.height ? r.height : t.height - r.top;
    const auto texel = render::bytesPerTexel(t.format);
    std::vector<std::uint8_t> rows;
    rows.reserve(std::size_t(width) * height * texel);
    for (std::uint32_t y = 0; y < height; ++y) {
        const auto* from = t.pixels.data() + ((std::size_t(r.layer) * t.height + r.top + y) * t.width + r.left) * texel;
        rows.insert(rows.end(), from, from + width * texel);
    }
    const auto pixels = render::numbersOf(t.format, width, height, rows);
    JSValue out = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, out, "width", JS_NewUint32(ctx, width));
    JS_SetPropertyStr(ctx, out, "height", JS_NewUint32(ctx, height));
    JS_SetPropertyStr(ctx, out, "channels", JS_NewUint32(ctx, pixels.channels));
    JS_SetPropertyStr(ctx, out, "numbers", JS_NewString(ctx, numberNames[int(pixels.kind)]));
    JS_SetPropertyStr(ctx, out, "data", JS_NewArrayBufferCopy(ctx, pixels.data.data(), pixels.data.size()));
    return out;
}

Status readTexture(JSContext* ctx, Instance& inst, JSValueConst handle, JSValueConst opts, GpuRequest& r, JSValue& at_once) {
    auto texture = unpackHandle<render::TextureTag>(ctx, handle, "readTexture");
    if (auto* e = std::get_if<Error>(&texture)) return *e;
    const auto h = std::get<render::TextureHandle>(texture);
    const auto& resources = *inst.host->services.resources;
    if (!resources.usable(h)) return Error{ErrorCode::StaleHandle, "readTexture", "the texture was released or never existed"};
    if (auto e = readRegion(ctx, opts, r, "readTexture")) return e;
    r.resource = std::uint64_t(h.generation) << 32 | h.slot;
    const auto* t = resources.texture(h);
    if (!t || r.mip) return {};  // Made in this step, or only the graphics card has it.
    if (r.left >= t->width || r.top >= t->height || r.layer >= t->layers || r.width > t->width - r.left || r.height > t->height - r.top)
        return outside("readTexture", t->width, t->height, t->layers);
    using U = render::TextureUsage;
    if (!t->pixels.empty() && !render::hasUsage(t->usage, U::Storage) && !render::hasUsage(t->usage, U::RenderTarget)) {
        if (!render::traits(t->format).compressed()) {
            at_once = known(ctx, *t, r);
            return {};
        }
        if (!inst.host->services.uncompress) return Error{ErrorCode::Unsupported, "readTexture", "this program does not read compressed textures"};
        content::ImageAsset packed;
        packed.texture = *t;
        auto plain = inst.host->services.uncompress(packed);
        if (auto* e = std::get_if<Error>(&plain)) return Error{e->code, "readTexture", e->message};
        at_once = known(ctx, std::get<content::ImageAsset>(plain).texture, r);
    }
    return {};
}

Status readBuffer(JSContext* ctx, Instance& inst, JSValueConst handle, JSValueConst opts, GpuRequest& r) {
    auto buffer = unpackHandle<render::BufferTag>(ctx, handle, "readBuffer");
    if (auto* e = std::get_if<Error>(&buffer)) return *e;
    const auto h = std::get<render::BufferHandle>(buffer);
    const auto& resources = *inst.host->services.resources;
    if (!resources.usable(h)) return Error{ErrorCode::StaleHandle, "readBuffer", "the buffer was released or never existed"};
    r.resource = std::uint64_t(h.generation) << 32 | h.slot;
    std::size_t offset = 0, bytes = 0;
    if (!JS_IsUndefined(opts)) {
        if (!JS_IsObject(opts)) return Error{ErrorCode::InvalidValue, "readBuffer", "expected options such as { offset: 0, bytes: 16 }"};
        if (auto e = jsOptSize(ctx, opts, "offset", offset, "readBuffer.offset")) return e;
        if (auto e = jsOptSize(ctx, opts, "bytes", bytes, "readBuffer.bytes")) return e;
    }
    const auto* data = resources.buffer(h);  // None for one made in this step, whose range the renderer checks.
    if (data && (offset >= data->bytes() || bytes > data->bytes() - offset))
        return Error{ErrorCode::OutOfRange, "readBuffer", "the range lies outside the buffer of " + std::to_string(data->bytes()) + " bytes"};
    r.offset = offset;
    r.bytes = bytes;
    return {};
}

// ask(kind, what, options): the id of the request, or the answer where it is known.
JSValue jsAsk(JSContext* ctx, JSValueConst, int, JSValueConst* argv) {
    auto& inst = *static_cast<Instance*>(JS_GetContextOpaque(ctx));
    const auto kind = jsReadString(ctx, argv[0]);
    if (!inst.stepCtx) return throwError(ctx, Error{ErrorCode::Locked, kind, "outside step"});
    if (!inst.host->services.gpu || !inst.host->services.resources) return throwError(ctx, Error{ErrorCode::Unsupported, kind, "pictures are not enabled"});
    GpuRequest r;
    JSValue at_once = JS_UNDEFINED;
    Status err;
    if (kind == "pick") {
        r.kind = GpuRequest::Kind::Pick;
        if (!jsReadNumber(ctx, argv[1], r.x) || !jsReadNumber(ctx, argv[2], r.y)) err = Error{ErrorCode::InvalidValue, "pick", "expected two numbers, such as input.mouseX and input.mouseY"};
    } else if (kind == "readTarget") {
        r.kind = GpuRequest::Kind::Target;
        if (JS_IsString(argv[1])) r.target = jsReadString(ctx, argv[1]);
        err = r.target.empty() ? Status{Error{ErrorCode::InvalidValue, "readTarget", "expected the name of a target, \"picture\", \"sceneColor\" or \"sceneDepth\""}} : readRegion(ctx, argv[2], r, "readTarget");
    } else if (kind == "readTexture") {
        r.kind = GpuRequest::Kind::Texture;
        err = readTexture(ctx, inst, argv[1], argv[2], r, at_once);
    } else {
        r.kind = GpuRequest::Kind::Buffer;
        err = readBuffer(ctx, inst, argv[1], argv[2], r);
    }
    if (err) return throwError(ctx, *err);
    if (!JS_IsUndefined(at_once)) return at_once;
    const auto id = r.id = inst.host->nextRequest++;
    inst.host->services.gpu(std::move(r));
    return JS_NewInt64(ctx, std::int64_t(id));
}
}  // namespace

void attachGpuNatives(JSContext* ctx, JSValue native) { JS_SetPropertyStr(ctx, native, "askGpu", JS_NewCFunction(ctx, jsAsk, "askGpu", 3)); }

void emitGpuReadDts(std::ostream& out) {
    out << R"(  /** unavailable: this run draws no pictures, like a server. */
  export type GpuProblem = "unavailable" | "failed";
  export interface PickedPoint { readonly entity: EntityId; /** Where in the world the pixel lies; null on the canvas. */ readonly point: Vec3Tuple | null; /** From the camera. */ readonly distance: number | null; }
  /** A part of an image; without a size all from x and y on. layer is also the slice of a 3D texture. */
  export interface ReadRegion { x?: number; y?: number; width?: number; height?: number; mip?: number; layer?: number; }
  /** Rows from the top, channels side by side. 8 and 16-bit channels are whole numbers (255 is 1.0), float formats and depth are Float32Array. */
  export interface ReadPixels { readonly width: number; readonly height: number; readonly channels: number;
    readonly data: Uint8Array | Uint16Array | Uint32Array | Int8Array | Int16Array | Int32Array | Float32Array; }
)";
}
}  // namespace haniya::script
