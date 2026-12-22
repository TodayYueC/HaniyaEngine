// Parses JS RenderPipelineDesc descriptors for StepContext::setRenderPipeline.
#include "Internal.hpp"

#include <cmath>
#include <limits>

namespace haniya::script {
namespace {

bool parseSlot(std::string_view s, PassSlotKind& out) noexcept {
    if (s == "offscreen") { out = PassSlotKind::Offscreen; return true; }
    if (s == "beforeShadow") { out = PassSlotKind::BeforeShadow; return true; }
    if (s == "beforeOpaque") { out = PassSlotKind::BeforeOpaque; return true; }
    if (s == "afterOpaque") { out = PassSlotKind::AfterOpaque; return true; }
    if (s == "afterTransparent") { out = PassSlotKind::AfterTransparent; return true; }
    if (s == "beforePost") { out = PassSlotKind::BeforePost; return true; }
    if (s == "afterPost") { out = PassSlotKind::AfterPost; return true; }
    return false;
}

bool parseBufAccess(std::string_view s, BufferAccessKind& out) noexcept {
    if (s == "read") { out = BufferAccessKind::Read; return true; }
    if (s == "write") { out = BufferAccessKind::Write; return true; }
    if (s == "readWrite") { out = BufferAccessKind::ReadWrite; return true; }
    return false;
}

bool parseStorageAccess(std::string_view s, StorageAccessKind& out) noexcept {
    if (s == "read") { out = StorageAccessKind::Read; return true; }
    if (s == "write") { out = StorageAccessKind::Write; return true; }
    if (s == "readWrite") { out = StorageAccessKind::ReadWrite; return true; }
    return false;
}

template<class Tag>
Status parseOptHandle(JSContext* ctx, JSValueConst obj, const char* key, render::Handle<Tag>& dst, std::string_view path) {
    JSValue v = JS_GetPropertyStr(ctx, obj, key);
    if (JS_IsUndefined(v) || JS_IsNull(v)) { JS_FreeValue(ctx, v); return {}; }
    auto h = unpackHandle<Tag>(ctx, v, path);
    JS_FreeValue(ctx, v);
    if (auto* err = std::get_if<Error>(&h)) return *err;
    dst = std::get<render::Handle<Tag>>(h);
    return {};
}

Status parseSubObj(JSContext* ctx, JSValueConst obj, const char* key, std::string_view path,
                   const std::function<Status(JSValueConst)>& fn) {
    JSValue v = JS_GetPropertyStr(ctx, obj, key);
    if (JS_IsUndefined(v)) { JS_FreeValue(ctx, v); return {}; }
    if (!JS_IsObject(v) || JS_IsNull(v) || JS_IsArray(v)) {
        JS_FreeValue(ctx, v);
        return Error{ErrorCode::InvalidValue, std::string(path), "expected object"};
    }
    auto err = fn(v);
    JS_FreeValue(ctx, v);
    return err;
}

Status parseTarget(JSContext* ctx, JSValueConst v, RenderTargetDesc& t, std::string_view path) {
    if (!JS_IsObject(v) || JS_IsNull(v) || JS_IsArray(v))
        return Error{ErrorCode::InvalidValue, std::string(path), "expected render target object"};
    bool hasName = false;
    if (auto e = jsOptString(ctx, v, "name", t.name, std::string(path) + ".name", &hasName)) return e;
    if (!hasName || t.name.empty())
        return Error{ErrorCode::InvalidValue, std::string(path) + ".name", "expected non-empty target name"};
    if (auto e = jsOptUint32(ctx, v, "width", t.width, std::string(path) + ".width")) return e;
    if (auto e = jsOptUint32(ctx, v, "height", t.height, std::string(path) + ".height")) return e;
    if (auto e = jsOptFloat(ctx, v, "scale", t.scale, std::string(path) + ".scale")) return e;
    std::string fmt;
    bool hasFmt = false;
    if (auto e = jsOptString(ctx, v, "format", fmt, std::string(path) + ".format", &hasFmt)) return e;
    if (hasFmt && !parsePixelFormat(fmt, t.format))
        return Error{ErrorCode::InvalidValue, std::string(path) + ".format", "unknown pixel format '" + fmt + "'"};
    std::vector<std::string> usages;
    if (auto e = parseStringArray(ctx, v, "usage", usages, std::string(path) + ".usage")) return e;
    if (!usages.empty()) {
        t.usage = static_cast<render::TextureUsage>(0);
        for (const auto& u : usages) {
            render::TextureUsage flag{};
            if (!parseTextureUsageFlag(u, flag))
                return Error{ErrorCode::InvalidValue, std::string(path) + ".usage", "unknown usage '" + u + "'"};
            t.usage = t.usage | flag;
        }
    }
    return {};
}

}  // namespace

Status parsePassBindings(JSContext* ctx, JSValueConst v, RenderPassDesc& p, const std::string& ppath) {
    if (auto e = parseSubObj(ctx, v, "uniforms", ppath + ".uniforms", [&](JSValueConst uo) -> Status {
            return forEachJsOwnProp(ctx, uo, ppath + ".uniforms", [&](const std::string& k, JSValueConst uv) -> Status {
                auto parsed = parseUniformInput(ctx, uv, ppath + ".uniforms." + k);
                if (auto* err = std::get_if<Error>(&parsed)) return *err;
                p.uniforms[k] = std::get<render::UniformValue>(parsed);
                return {};
            });
        }))
        return e;

    if (auto e = parseSubObj(ctx, v, "textures", ppath + ".textures", [&](JSValueConst to) -> Status {
            return forEachJsOwnProp(ctx, to, ppath + ".textures", [&](const std::string& k, JSValueConst tv) -> Status {
                PassTextureDesc td;
                const std::string tp = ppath + ".textures." + k;
                if (JS_IsString(tv)) {
                    td.target = jsReadString(ctx, tv);
                } else if (JS_IsBigInt(tv)) {
                    auto h = unpackHandle<render::TextureTag>(ctx, tv, tp);
                    if (auto* err = std::get_if<Error>(&h)) return *err;
                    td.texture = std::get<render::TextureHandle>(h);
                } else if (JS_IsObject(tv) && !JS_IsNull(tv) && !JS_IsArray(tv)) {
                    if (auto r = jsOptString(ctx, tv, "target", td.target, tp + ".target")) return r;
                    if (auto r = parseOptHandle<render::TextureTag>(ctx, tv, "texture", td.texture, tp + ".texture")) return r;
                    std::string f, w;
                    bool hf = false, hw = false;
                    if (auto r = jsOptString(ctx, tv, "filter", f, tp + ".filter", &hf)) return r;
                    if (hf) {
                        render::Filter rf{};
                        if (!parseFilter(f, rf)) return Error{ErrorCode::InvalidValue, tp + ".filter", "expected 'linear' or 'nearest'"};
                        td.filter = rf;
                    }
                    if (auto r = jsOptString(ctx, tv, "wrap", w, tp + ".wrap", &hw)) return r;
                    if (hw) {
                        render::Wrap rw{};
                        if (!parseWrap(w, rw)) return Error{ErrorCode::InvalidValue, tp + ".wrap", "expected 'repeat' or 'clamp'"};
                        td.wrap = rw;
                    }
                } else {
                    return Error{ErrorCode::InvalidValue, tp, "expected target string, TextureHandle bigint, or binding object"};
                }
                p.textures[k] = std::move(td);
                return {};
            });
        }))
        return e;

    if (auto e = parseSubObj(ctx, v, "storageTextures", ppath + ".storageTextures", [&](JSValueConst so) -> Status {
            return forEachJsOwnProp(ctx, so, ppath + ".storageTextures", [&](const std::string& k, JSValueConst sv) -> Status {
                PassStorageTextureDesc sd;
                const std::string sp = ppath + ".storageTextures." + k;
                if (JS_IsString(sv)) {
                    sd.target = jsReadString(ctx, sv);
                } else if (JS_IsBigInt(sv)) {
                    auto h = unpackHandle<render::TextureTag>(ctx, sv, sp);
                    if (auto* err = std::get_if<Error>(&h)) return *err;
                    sd.texture = std::get<render::TextureHandle>(h);
                } else if (JS_IsObject(sv) && !JS_IsNull(sv) && !JS_IsArray(sv)) {
                    if (auto r = jsOptString(ctx, sv, "target", sd.target, sp + ".target")) return r;
                    if (auto r = parseOptHandle<render::TextureTag>(ctx, sv, "texture", sd.texture, sp + ".texture")) return r;
                    if (auto r = jsOptUint32(ctx, sv, "mip", sd.mip, sp + ".mip")) return r;
                    if (auto r = jsOptUint32(ctx, sv, "layer", sd.layer, sp + ".layer")) return r;
                    std::string acc;
                    bool ha = false;
                    if (auto r = jsOptString(ctx, sv, "access", acc, sp + ".access", &ha)) return r;
                    if (ha && !parseStorageAccess(acc, sd.access))
                        return Error{ErrorCode::InvalidValue, sp + ".access", "expected 'read', 'write', or 'readWrite'"};
                } else {
                    return Error{ErrorCode::InvalidValue, sp, "expected target string, TextureHandle bigint, or storage binding object"};
                }
                p.storageTextures[k] = std::move(sd);
                return {};
            });
        }))
        return e;

    return parseSubObj(ctx, v, "buffers", ppath + ".buffers", [&](JSValueConst bo) -> Status {
        return forEachJsOwnProp(ctx, bo, ppath + ".buffers", [&](const std::string& k, JSValueConst bv) -> Status {
            PassBufferDesc bd;
            const std::string bp = ppath + ".buffers." + k;
            if (JS_IsBigInt(bv)) {
                auto h = unpackHandle<render::BufferTag>(ctx, bv, bp);
                if (auto* err = std::get_if<Error>(&h)) return *err;
                bd.buffer = std::get<render::BufferHandle>(h);
            } else if (JS_IsObject(bv) && !JS_IsNull(bv) && !JS_IsArray(bv)) {
                if (auto r = parseOptHandle<render::BufferTag>(ctx, bv, "buffer", bd.buffer, bp + ".buffer")) return r;
                std::string acc;
                bool ha = false;
                if (auto r = jsOptString(ctx, bv, "access", acc, bp + ".access", &ha)) return r;
                if (ha && !parseBufAccess(acc, bd.access))
                    return Error{ErrorCode::InvalidValue, bp + ".access", "expected 'read', 'write', or 'readWrite'"};
            } else {
                return Error{ErrorCode::InvalidValue, bp, "expected BufferHandle bigint or buffer binding object"};
            }
            p.buffers[k] = bd;
            return {};
        });
    });
}

namespace {

Status parsePass(JSContext* ctx, JSValueConst v, RenderPassDesc& p, const std::string& ppath) {
    if (!JS_IsObject(v) || JS_IsNull(v) || JS_IsArray(v))
        return Error{ErrorCode::InvalidValue, ppath, "expected pass object"};
    bool hasName = false;
    if (auto e = jsOptString(ctx, v, "name", p.name, ppath + ".name", &hasName)) return e;
    if (!hasName || p.name.empty())
        return Error{ErrorCode::InvalidValue, ppath + ".name", "expected non-empty pass name"};
    std::string kindStr, slotStr, blendStr, cullStr;
    bool hk = false, hs = false, hb = false, hc = false;
    if (auto e = jsOptString(ctx, v, "kind", kindStr, ppath + ".kind", &hk)) return e;
    if (hk) {
        if (kindStr == "graphics") p.kind = PassKind::Graphics;
        else if (kindStr == "compute") p.kind = PassKind::Compute;
        else return Error{ErrorCode::InvalidValue, ppath + ".kind", "expected 'graphics' or 'compute'"};
    }
    if (auto e = jsOptString(ctx, v, "slot", slotStr, ppath + ".slot", &hs)) return e;
    if (hs && !parseSlot(slotStr, p.slot))
        return Error{ErrorCode::InvalidValue, ppath + ".slot", "unknown pass slot '" + slotStr + "'"};
    if (auto e = jsOptString(ctx, v, "shader", p.shader, ppath + ".shader")) return e;
    if (auto e = parseStringArray(ctx, v, "after", p.after, ppath + ".after")) return e;
    if (auto e = parseStringArray(ctx, v, "before", p.before, ppath + ".before")) return e;
    {
        JSValue dp = JS_GetPropertyStr(ctx, v, "dispatch");
        if (!JS_IsUndefined(dp)) {
            std::int64_t len = 0;
            bool ok = JS_IsArray(dp) && JS_GetLength(ctx, dp, &len) == 0 && len == 3;
            for (std::uint32_t i = 0; ok && i < 3; ++i) {
                JSValue e = JS_GetPropertyUint32(ctx, dp, i);
                double d = 0;
                ok = jsReadNumber(ctx, e, d) && std::floor(d) == d && d >= 0.0 && d <= static_cast<double>(UINT32_MAX);
                if (ok) p.dispatch[i] = static_cast<std::uint32_t>(d);
                JS_FreeValue(ctx, e);
            }
            JS_FreeValue(ctx, dp);
            if (!ok) return Error{ErrorCode::InvalidValue, ppath + ".dispatch", "expected [x, y, z] uint32 array"};
        } else JS_FreeValue(ctx, dp);
    }
    if (auto e = jsOptString(ctx, v, "outputTarget", p.outputTarget, ppath + ".outputTarget")) return e;
    if (auto e = parseOptHandle<render::TextureTag>(ctx, v, "outputTexture", p.outputTexture, ppath + ".outputTexture")) return e;
    {
        JSValue cc = JS_GetPropertyStr(ctx, v, "clearColor");
        if (!JS_IsUndefined(cc) && !JS_IsNull(cc)) {
            float c[4]{};
            const bool ok = jsReadFloatArray(ctx, cc, c, 4);
            JS_FreeValue(ctx, cc);
            if (!ok) return Error{ErrorCode::InvalidValue, ppath + ".clearColor", "expected [r, g, b, a]"};
            p.clearColor = render::Color{c[0], c[1], c[2], c[3]};
        } else JS_FreeValue(ctx, cc);
    }
    if (auto e = jsOptBool(ctx, v, "renderScene", p.renderScene, ppath + ".renderScene")) return e;
    if (auto e = jsOptBool(ctx, v, "renderSky", p.renderSky, ppath + ".renderSky")) return e;
    {
        JSValue vi = JS_GetPropertyStr(ctx, v, "viewIndex");
        if (!JS_IsUndefined(vi) && !JS_IsNull(vi)) {
            double d = 0;
            const bool ok = jsReadNumber(ctx, vi, d) && std::floor(d) == d && d >= 0.0 && d <= static_cast<double>(UINT32_MAX);
            JS_FreeValue(ctx, vi);
            if (!ok) return Error{ErrorCode::InvalidValue, ppath + ".viewIndex", "expected uint32"};
            p.viewIndex = static_cast<std::uint32_t>(d);
        } else JS_FreeValue(ctx, vi);
    }
    if (auto e = parseSubObj(ctx, v, "camera", ppath + ".camera", [&](JSValueConst co) -> Status {
            PassCameraDesc cam;
            JSValue tr = JS_GetPropertyStr(ctx, co, "transform");
            if (!JS_IsUndefined(tr)) {
                auto parsed = parseTransformJs(ctx, tr);
                JS_FreeValue(ctx, tr);
                if (auto* err = std::get_if<Error>(&parsed)) return *err;
                cam.world = std::get<world::Transform>(parsed);
            } else JS_FreeValue(ctx, tr);
            if (auto r = parseSubObj(ctx, co, "lens", ppath + ".camera.lens", [&](JSValueConst lo) -> Status {
                    if (auto x = jsOptBool(ctx, lo, "orthographic", cam.lens.orthographic, ppath + ".camera.lens.orthographic")) return x;
                    if (auto x = jsOptFloat(ctx, lo, "fovY", cam.lens.fovY, ppath + ".camera.lens.fovY")) return x;
                    if (auto x = jsOptFloat(ctx, lo, "height", cam.lens.height, ppath + ".camera.lens.height")) return x;
                    if (auto x = jsOptFloat(ctx, lo, "near", cam.lens.nearPlane, ppath + ".camera.lens.near")) return x;
                    if (auto x = jsOptFloat(ctx, lo, "far", cam.lens.farPlane, ppath + ".camera.lens.far")) return x;
                    return jsOptUint32(ctx, lo, "layers", cam.lens.layers, ppath + ".camera.lens.layers");
                }))
                return r;
            p.camera = cam;
            return {};
        }))
        return e;
    if (auto e = parseSubObj(ctx, v, "draw", ppath + ".draw", [&](JSValueConst dr) -> Status {
            if (auto r = jsOptUint32(ctx, dr, "vertices", p.draw.vertices, ppath + ".draw.vertices")) return r;
            if (auto r = jsOptUint32(ctx, dr, "instances", p.draw.instances, ppath + ".draw.instances")) return r;
            if (auto r = jsOptUint32(ctx, dr, "firstVertex", p.draw.firstVertex, ppath + ".draw.firstVertex")) return r;
            if (auto r = jsOptUint32(ctx, dr, "firstInstance", p.draw.firstInstance, ppath + ".draw.firstInstance")) return r;
            if (auto r = parseOptHandle<render::BufferTag>(ctx, dr, "indirectBuffer", p.draw.indirectBuffer, ppath + ".draw.indirectBuffer")) return r;
            std::uint32_t off = 0;
            if (auto r = jsOptUint32(ctx, dr, "indirectOffset", off, ppath + ".draw.indirectOffset")) return r;
            p.draw.indirectOffset = off;
            if (auto r = jsOptUint32(ctx, dr, "indirectCount", p.draw.indirectCount, ppath + ".draw.indirectCount")) return r;
            return jsOptUint32(ctx, dr, "indirectStride", p.draw.indirectStride, ppath + ".draw.indirectStride");
        }))
        return e;
    if (auto e = jsOptString(ctx, v, "blend", blendStr, ppath + ".blend", &hb)) return e;
    if (hb && !parseBlendMode(blendStr, p.blend))
        return Error{ErrorCode::InvalidValue, ppath + ".blend", "unknown blend mode '" + blendStr + "'"};
    if (auto e = jsOptString(ctx, v, "cull", cullStr, ppath + ".cull", &hc)) return e;
    if (hc && !parseCullMode(cullStr, p.cull))
        return Error{ErrorCode::InvalidValue, ppath + ".cull", "expected 'back', 'front', or 'none'"};
    if (auto e = jsOptBool(ctx, v, "depthTest", p.depthTest, ppath + ".depthTest")) return e;
    if (auto e = jsOptBool(ctx, v, "depthWrite", p.depthWrite, ppath + ".depthWrite")) return e;
    if (auto e = jsOptBool(ctx, v, "attachSceneDepth", p.attachSceneDepth, ppath + ".attachSceneDepth")) return e;
    return parsePassBindings(ctx, v, p, ppath);
}

}  // namespace

JSValue jsSetRenderPipeline(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    if (!inst || !inst->stepCtx)
        return throwError(ctx, Error{ErrorCode::Locked, "setRenderPipeline", "outside step"});
    if (inst->activePhase == world::Phase::Publish)
        return throwError(ctx, Error{ErrorCode::Locked, "setRenderPipeline", "cannot modify render pipeline in Publish phase"});
    if (!inst->host || !inst->host->services.setRenderPipeline)
        return throwError(ctx, Error{ErrorCode::Unsupported, "setRenderPipeline", "render pipeline control not enabled"});
    if (argc < 1)
        return throwError(ctx, Error{ErrorCode::InvalidValue, "setRenderPipeline", "expected pipeline descriptor or null"});
    RenderPipelineDesc pipe;
    if (!JS_IsNull(argv[0])) {
        if (!JS_IsObject(argv[0]) || JS_IsArray(argv[0]))
            return throwError(ctx, Error{ErrorCode::InvalidValue, "pipeline", "expected pipeline descriptor object"});
        JSValue tgts = JS_GetPropertyStr(ctx, argv[0], "targets");
        if (!JS_IsUndefined(tgts)) {
            if (!JS_IsArray(tgts)) { JS_FreeValue(ctx, tgts); return throwError(ctx, Error{ErrorCode::InvalidValue, "pipeline.targets", "expected array"}); }
            std::int64_t len = 0;
            (void)JS_GetLength(ctx, tgts, &len);
            for (std::int64_t i = 0; i < len; ++i) {
                JSValue item = JS_GetPropertyUint32(ctx, tgts, static_cast<std::uint32_t>(i));
                RenderTargetDesc td;
                auto err = parseTarget(ctx, item, td, "pipeline.targets[" + std::to_string(i) + "]");
                JS_FreeValue(ctx, item);
                if (err) { JS_FreeValue(ctx, tgts); return throwError(ctx, *err); }
                pipe.targets.push_back(std::move(td));
            }
        }
        JS_FreeValue(ctx, tgts);
        JSValue passes = JS_GetPropertyStr(ctx, argv[0], "passes");
        if (!JS_IsUndefined(passes)) {
            if (!JS_IsArray(passes)) { JS_FreeValue(ctx, passes); return throwError(ctx, Error{ErrorCode::InvalidValue, "pipeline.passes", "expected array"}); }
            std::int64_t len = 0;
            (void)JS_GetLength(ctx, passes, &len);
            for (std::int64_t i = 0; i < len; ++i) {
                JSValue item = JS_GetPropertyUint32(ctx, passes, static_cast<std::uint32_t>(i));
                RenderPassDesc pd;
                auto err = parsePass(ctx, item, pd, "pipeline.passes[" + std::to_string(i) + "]");
                JS_FreeValue(ctx, item);
                if (err) { JS_FreeValue(ctx, passes); return throwError(ctx, *err); }
                pipe.passes.push_back(std::move(pd));
            }
        }
        JS_FreeValue(ctx, passes);
    }
    if (auto e = inst->host->services.setRenderPipeline(pipe)) return throwError(ctx, *e);
    inst->host->pipeline = std::move(pipe);
    return JS_UNDEFINED;
}

}  // namespace haniya::script
