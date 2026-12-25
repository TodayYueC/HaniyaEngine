// Parses JS RenderPipelineDesc descriptors for StepContext::setRenderPipeline.
#include "Fields.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace haniya::script {
namespace {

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
    if (auto e = jsOptName(ctx, v, "format", t.format, std::string(path) + ".format")) return e;
    return jsOptFlags(ctx, v, "usage", t.usage, std::string(path) + ".usage");
}

}  // namespace

Status parseUniforms(JSContext* ctx, JSValueConst v, std::map<std::string, render::UniformValue>& out, const std::string& path) {
    return parseSubObj(ctx, v, "uniforms", path, [&](JSValueConst uo) -> Status {
        return forEachJsOwnProp(ctx, uo, path, [&](const std::string& k, JSValueConst uv) -> Status {
            auto parsed = parseUniformInput(ctx, uv, path + "." + k);
            if (auto* err = std::get_if<Error>(&parsed)) return *err;
            out[k] = std::get<render::UniformValue>(parsed);
            return {};
        });
    });
}

Status parsePassBindings(JSContext* ctx, JSValueConst v, render::ShaderInputs& p, const std::string& ppath) {
    if (auto e = parseUniforms(ctx, v, p.uniforms, ppath + ".uniforms")) return e;

    if (auto e = parseSubObj(ctx, v, "textures", ppath + ".textures", [&](JSValueConst to) -> Status {
            return forEachJsOwnProp(ctx, to, ppath + ".textures", [&](const std::string& k, JSValueConst tv) -> Status {
                render::PassTexture td;
                const std::string tp = ppath + ".textures." + k;
                if (JS_IsString(tv)) {
                    td.target = jsReadString(ctx, tv);
                } else if (JS_IsBigInt(tv)) {
                    auto h = unpackHandle<render::TextureTag>(ctx, tv, tp);
                    if (auto* err = std::get_if<Error>(&h)) return *err;
                    td.texture = std::get<render::TextureHandle>(h);
                } else if (JS_IsObject(tv) && !JS_IsNull(tv) && !JS_IsArray(tv)) {
                    if (auto r = jsOptString(ctx, tv, "target", td.target, tp + ".target")) return r;
                    if (auto r = jsOptHandle<render::TextureTag>(ctx, tv, "texture", td.texture, tp + ".texture")) return r;
                    if (auto r = jsOptName(ctx, tv, "filter", td.filter, tp + ".filter")) return r;
                    if (auto r = jsOptWrap(ctx, tv, td.wrap, td.wrapV, tp + ".wrap")) return r;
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
                render::PassStorageTexture sd;
                const std::string sp = ppath + ".storageTextures." + k;
                if (JS_IsString(sv)) {
                    sd.target = jsReadString(ctx, sv);
                } else if (JS_IsBigInt(sv)) {
                    auto h = unpackHandle<render::TextureTag>(ctx, sv, sp);
                    if (auto* err = std::get_if<Error>(&h)) return *err;
                    sd.texture = std::get<render::TextureHandle>(h);
                } else if (JS_IsObject(sv) && !JS_IsNull(sv) && !JS_IsArray(sv)) {
                    if (auto r = jsOptString(ctx, sv, "target", sd.target, sp + ".target")) return r;
                    if (auto r = jsOptHandle<render::TextureTag>(ctx, sv, "texture", sd.texture, sp + ".texture")) return r;
                    if (auto r = jsOptUint32(ctx, sv, "mip", sd.mip, sp + ".mip")) return r;
                    if (auto r = jsOptUint32(ctx, sv, "layer", sd.layer, sp + ".layer")) return r;
                    if (auto r = jsOptName(ctx, sv, "access", sd.access, sp + ".access")) return r;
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
            render::PassBuffer bd;
            const std::string bp = ppath + ".buffers." + k;
            if (JS_IsBigInt(bv)) {
                auto h = unpackHandle<render::BufferTag>(ctx, bv, bp);
                if (auto* err = std::get_if<Error>(&h)) return *err;
                bd.buffer = std::get<render::BufferHandle>(h);
            } else if (JS_IsObject(bv) && !JS_IsNull(bv) && !JS_IsArray(bv)) {
                if (auto r = jsOptHandle<render::BufferTag>(ctx, bv, "buffer", bd.buffer, bp + ".buffer")) return r;
                if (auto r = jsOptName(ctx, bv, "access", bd.access, bp + ".access")) return r;
            } else {
                return Error{ErrorCode::InvalidValue, bp, "expected BufferHandle bigint or buffer binding object"};
            }
            p.buffers[k] = bd;
            return {};
        });
    });
}

Status knownNative(const Instance& instance, const std::string& name, const std::string& path) {
    const auto& known = instance.host->services.nativePasses;
    if (std::ranges::find(known, name) != known.end()) return {};
    std::string names;
    for (const auto& other : known) names += (names.empty() ? "" : ", ") + other;
    return Error{ErrorCode::MissingInput, path, "no extension of this project records '" + name + "'" + (names.empty() ? "" : "; there are " + names)};
}

namespace {

Status parseColor(JSContext* ctx, JSValueConst obj, std::optional<render::Color>& to, const std::string& path) {
    JSValue cc = JS_GetPropertyStr(ctx, obj, "clearColor");
    float c[4]{};
    const bool given = !JS_IsUndefined(cc) && !JS_IsNull(cc), ok = !given || jsReadFloatArray(ctx, cc, c, 4);
    JS_FreeValue(ctx, cc);
    if (!ok) return Error{ErrorCode::InvalidValue, path + ".clearColor", "expected [r, g, b, a]"};
    if (given) to = render::Color{c[0], c[1], c[2], c[3]};
    return {};
}

// A target's name, a texture, or either with how it is drawn into.
Status parseOutput(JSContext* ctx, JSValueConst v, render::PassOutput& out, const std::string& path) {
    if (JS_IsString(v)) {
        out.target = jsReadString(ctx, v);
        return {};
    }
    if (JS_IsBigInt(v)) {
        auto h = unpackHandle<render::TextureTag>(ctx, v, path);
        if (auto* e = std::get_if<Error>(&h)) return *e;
        out.texture = std::get<render::TextureHandle>(h);
        return {};
    }
    if (!JS_IsObject(v) || JS_IsArray(v)) return Error{ErrorCode::InvalidValue, path, "expected the name of a target, a TextureHandle, or { target or texture, ... }"};
    if (auto e = jsOptString(ctx, v, "target", out.target, path + ".target")) return e;
    if (auto e = jsOptHandle<render::TextureTag>(ctx, v, "texture", out.texture, path + ".texture")) return e;
    if (auto e = jsOptUint32(ctx, v, "mip", out.mip, path + ".mip")) return e;
    if (auto e = jsOptUint32(ctx, v, "layer", out.layer, path + ".layer")) return e;
    if (auto e = parseColor(ctx, v, out.clearColor, path)) return e;
    std::optional<render::BlendMode> blend;
    if (auto e = parseBlend(ctx, v, blend, out.blendState, path)) return e;
    out.blend = blend.value_or(out.blend);
    return parseChannels(ctx, v, out.channels, path);
}

Status parsePass(JSContext* ctx, JSValueConst v, RenderPassDesc& p, const std::string& ppath) {
    if (!JS_IsObject(v) || JS_IsNull(v) || JS_IsArray(v))
        return Error{ErrorCode::InvalidValue, ppath, "expected pass object"};
    bool hasName = false;
    if (auto e = jsOptString(ctx, v, "name", p.name, ppath + ".name", &hasName)) return e;
    if (!hasName || p.name.empty())
        return Error{ErrorCode::InvalidValue, ppath + ".name", "expected non-empty pass name"};
    if (auto e = jsOptName(ctx, v, "kind", p.kind, ppath + ".kind")) return e;
    if (auto e = jsOptName(ctx, v, "slot", p.slot, ppath + ".slot")) return e;
    if (auto e = jsOptString(ctx, v, "shader", p.shader, ppath + ".shader")) return e;
    if (auto e = jsOptString(ctx, v, "native", p.native, ppath + ".native")) return e;
    if (!p.native.empty()) {
        if (auto e = knownNative(*static_cast<Instance*>(JS_GetContextOpaque(ctx)), p.native, ppath + ".native")) return e;
        if (!p.shader.empty()) return Error{ErrorCode::InvalidValue, ppath + ".native", "an extension brings its own shaders; leave shader out"};
    }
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
    if (auto e = jsOptHandle<render::TextureTag>(ctx, v, "outputTexture", p.outputTexture, ppath + ".outputTexture")) return e;
    if (auto e = parseColor(ctx, v, p.clearColor, ppath)) return e;
    if (auto e = jsOptBool(ctx, v, "renderScene", p.renderScene, ppath + ".renderScene")) return e;
    if (p.renderScene && !p.native.empty()) return Error{ErrorCode::InvalidValue, ppath + ".renderScene", "an extension draws the scene itself; see scene in haniya/ext_vulkan.h"};
    if (auto e = jsOptBool(ctx, v, "renderSky", p.renderSky, ppath + ".renderSky")) return e;
    if (auto e = jsOptName(ctx, v, "queue", p.queue, ppath + ".queue")) return e;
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
            render::PassCamera cam;
            JSValue tr = JS_GetPropertyStr(ctx, co, "transform");
            if (!JS_IsUndefined(tr)) {
                auto parsed = parseTransformJs(ctx, tr);
                JS_FreeValue(ctx, tr);
                if (auto* err = std::get_if<Error>(&parsed)) return *err;
                cam.world = std::get<world::Transform>(parsed).matrix();
            } else JS_FreeValue(ctx, tr);
            if (auto r = parseSubObj(ctx, co, "lens", ppath + ".camera.lens", [&](JSValueConst lo) -> Status {
                    if (auto x = jsOptBool(ctx, lo, "orthographic", cam.lens.orthographic, ppath + ".camera.lens.orthographic")) return x;
                    if (auto x = jsOptFloat(ctx, lo, "fovY", cam.lens.fovY, ppath + ".camera.lens.fovY")) return x;
                    if (auto x = jsOptFloat(ctx, lo, "height", cam.lens.height, ppath + ".camera.lens.height")) return x;
                    if (auto x = jsOptFloat(ctx, lo, "near", cam.lens.nearPlane, ppath + ".camera.lens.near")) return x;
                    if (auto x = jsOptFloat(ctx, lo, "far", cam.lens.farPlane, ppath + ".camera.lens.far")) return x;
                    if (auto x = patchProjection(ctx, lo, cam.lens.projection, ppath + ".camera.lens.projection")) return x;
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
            if (auto r = jsOptHandle<render::BufferTag>(ctx, dr, "indirectBuffer", p.draw.indirectBuffer, ppath + ".draw.indirectBuffer")) return r;
            std::uint32_t off = 0;
            if (auto r = jsOptUint32(ctx, dr, "indirectOffset", off, ppath + ".draw.indirectOffset")) return r;
            p.draw.indirectOffset = off;
            if (auto r = jsOptUint32(ctx, dr, "indirectCount", p.draw.indirectCount, ppath + ".draw.indirectCount")) return r;
            return jsOptUint32(ctx, dr, "indirectStride", p.draw.indirectStride, ppath + ".draw.indirectStride");
        }))
        return e;
    std::optional<render::BlendMode> blend;
    if (auto e = parsePixelState(ctx, v, blend, p.pixels, ppath)) return e;
    p.blend = blend.value_or(p.blend);
    if (auto e = jsOptName(ctx, v, "cull", p.cull, ppath + ".cull")) return e;
    if (auto e = jsOptBool(ctx, v, "depthTest", p.depthTest, ppath + ".depthTest")) return e;
    if (auto e = jsOptBool(ctx, v, "depthWrite", p.depthWrite, ppath + ".depthWrite")) return e;
    if (auto e = jsOptBool(ctx, v, "multisample", p.multisample, ppath + ".multisample")) return e;
    if (auto e = jsOptBool(ctx, v, "attachSceneDepth", p.attachSceneDepth, ppath + ".attachSceneDepth")) return e;
    if (auto e = jsOptUint32(ctx, v, "outputMip", p.outputMip, ppath + ".outputMip")) return e;
    if (auto e = jsOptUint32(ctx, v, "outputLayer", p.outputLayer, ppath + ".outputLayer")) return e;
    if (auto e = jsOptString(ctx, v, "depthTarget", p.depthTarget, ppath + ".depthTarget")) return e;
    if (auto e = jsOptional(ctx, v, "clearDepth", p.clearDepth, ppath + ".clearDepth", jsOptBool)) return e;
    if (auto e = parseSubObj(ctx, v, "outputs", ppath + ".outputs", [&](JSValueConst all) {
            return forEachJsOwnProp(ctx, all, ppath + ".outputs", [&](const std::string& name, JSValueConst o) { return parseOutput(ctx, o, p.outputs[name], ppath + ".outputs." + name); });
        }))
        return e;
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
    std::string part;
    if (argc > 1 && !JS_IsUndefined(argv[1]))
        if (auto e = jsOptString(ctx, argv[1], "part", part, "setRenderPipeline.part")) return throwError(ctx, *e);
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
        if (auto e = jsOptName(ctx, argv[0], "scene", pipe.scene, "pipeline.scene")) return throwError(ctx, *e);
    }
    auto parts = inst->host->pipelineParts;
    const auto old = std::find_if(parts.begin(), parts.end(), [&](const auto& p) { return p.first == part; });
    if (JS_IsNull(argv[0])) {
        if (old != parts.end()) parts.erase(old);
    } else if (old != parts.end()) old->second = std::move(pipe);
    else if (part.empty()) parts.insert(parts.begin(), {part, std::move(pipe)});
    else parts.emplace_back(part, std::move(pipe));
    RenderPipelineDesc all;
    const auto unlike = [&](const auto& known, const std::string& name, const char* kind) -> Status {
        for (const auto& k : known)
            if (k.name == name) return Error{ErrorCode::Conflict, std::string("pipeline.") + kind + "." + name, "two parts of the render pipeline have a " + std::string(kind == std::string_view("passes") ? "pass" : "target") + " named " + name};
        return {};
    };
    for (const auto& [name, desc] : parts) {
        if (parts.size() > 1) {
            for (const auto& t : desc.targets) if (auto e = unlike(all.targets, t.name, "targets")) return throwError(ctx, *e);
            for (const auto& p : desc.passes) if (auto e = unlike(all.passes, p.name, "passes")) return throwError(ctx, *e);
        }
        all.targets.insert(all.targets.end(), desc.targets.begin(), desc.targets.end());
        all.passes.insert(all.passes.end(), desc.passes.begin(), desc.passes.end());
        if (desc.scene != RenderPipelineDesc{}.scene) all.scene = desc.scene;
    }
    if (auto e = inst->host->services.setRenderPipeline(all)) return throwError(ctx, *e);
    inst->host->pipeline = std::move(all);
    inst->host->pipelineParts = std::move(parts);
    return JS_UNDEFINED;
}

}  // namespace haniya::script
