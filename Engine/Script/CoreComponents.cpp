#include "Internal.hpp"
#include <haniya/render/Components.hpp>
#include <haniya/render/Pose.hpp>
#include <cmath>

namespace haniya::script {
Status patchCanvas(JSContext* ctx, render::Canvas& c, JSValueConst data) {
    if (JS_IsUndefined(data)) return {};
    if (!JS_IsObject(data)) return Error{ErrorCode::InvalidValue, "core.Canvas", "expected Canvas object"};
    if (auto e = jsOptInt32(ctx, data, "layer", c.layer, "core.Canvas.layer")) return e;
    if (auto e = jsOptInt32(ctx, data, "order", c.order, "core.Canvas.order")) return e;
    JSValue sc = JS_GetPropertyStr(ctx, data, "scissor");
    if (JS_IsNull(sc)) {
        c.clip = false;
        c.scissor = {0.0f, 0.0f, 1.0f, 1.0f};
    } else if (!JS_IsUndefined(sc)) {
        if (!jsReadFloatArray(ctx, sc, c.scissor.data(), 4) || c.scissor[2] < 0.0f || c.scissor[3] < 0.0f) {
            JS_FreeValue(ctx, sc);
            return Error{ErrorCode::InvalidValue, "core.Canvas.scissor", "expected [x, y, width >= 0, height >= 0] or null"};
        }
        c.clip = true;
    }
    JS_FreeValue(ctx, sc);
    return {};
}

// { joints, morphs }: twelve numbers for each joint, which are its axes and its place, and one for each shape. What is left out stays.
Status patchPose(JSContext* ctx, render::Pose& pose, JSValueConst data) {
    if (JS_IsUndefined(data)) return {};
    if (!JS_IsObject(data)) return Error{ErrorCode::InvalidValue, "core.Pose", "expected { joints, morphs }"};
    auto next = pose.data ? *pose.data : render::PoseData{};
    std::vector<float> flat;
    for (const char* name : {"joints", "morphs"}) {
        JSValue v = JS_GetPropertyStr(ctx, data, name);
        const bool given = !JS_IsUndefined(v), ok = !given || jsReadFloats(ctx, v, flat);
        JS_FreeValue(ctx, v);
        if (!given) continue;
        const bool joints = name[0] == 'j';
        if (!ok || (joints && flat.size() % 12)) return Error{ErrorCode::InvalidValue, std::string("core.Pose.") + name, joints ? "expected a Float32Array with 12 numbers for each joint: its axes x, y and z, and its place" : "expected a Float32Array or numbers"};
        if (!joints) next.morphs = flat;
        else {
            next.joints.resize(flat.size() / 12);
            for (std::size_t i = 0; i < next.joints.size(); ++i) {
                const float* f = &flat[i * 12];
                next.joints[i] = {{{{f[0], f[1], f[2]}, {f[3], f[4], f[5]}, {f[6], f[7], f[8]}}}, {f[9], f[10], f[11]}};
            }
        }
    }
    if (auto error = render::validate(next)) return Error{error->code, "core.Pose." + error->path, error->message};
    pose.data = std::make_shared<const render::PoseData>(std::move(next));
    return {};
}

Status patchBone(JSContext* ctx, render::Bone& bone, JSValueConst data) {
    if (!JS_IsObject(data)) return Error{ErrorCode::InvalidValue, "core.Bone", "expected { joint }"};
    if (auto e = jsOptInt32(ctx, data, "joint", bone.joint, "core.Bone.joint")) return e;
    if (bone.joint < 0) return Error{ErrorCode::OutOfRange, "core.Bone.joint", "expected the number of a joint"};
    return {};
}

Status patchMeshInstance(JSContext* ctx, render::MeshInstance& mi, JSValueConst data, bool requireMesh) {
    if (!JS_IsObject(data)) return Error{ErrorCode::InvalidValue, "core.MeshInstance", "expected MeshInstance object"};
    JSValue mProp = JS_GetPropertyStr(ctx, data, "mesh");
    if (!JS_IsUndefined(mProp)) {
        auto mh = unpackHandle<render::MeshTag>(ctx, mProp, "core.MeshInstance.mesh");
        JS_FreeValue(ctx, mProp);
        if (auto* err = std::get_if<Error>(&mh)) return *err;
        mi.mesh = std::get<render::MeshHandle>(mh);
    } else {
        JS_FreeValue(ctx, mProp);
        if (requireMesh) return Error{ErrorCode::InvalidValue, "core.MeshInstance.mesh", "mesh handle is required"};
    }
    JSValue matProp = JS_GetPropertyStr(ctx, data, "material");
    if (!JS_IsUndefined(matProp)) {
        auto math = unpackHandle<render::MaterialTag>(ctx, matProp, "core.MeshInstance.material");
        JS_FreeValue(ctx, matProp);
        if (auto* err = std::get_if<Error>(&math)) return *err;
        mi.materials[0] = std::get<render::MaterialHandle>(math);
    } else JS_FreeValue(ctx, matProp);

    JSValue matsProp = JS_GetPropertyStr(ctx, data, "materials");
    if (!JS_IsUndefined(matsProp)) {
        if (!JS_IsArray(matsProp)) {
            JS_FreeValue(ctx, matsProp);
            return Error{ErrorCode::InvalidValue, "core.MeshInstance.materials", "expected MaterialHandle array"};
        }
        std::int64_t len = 0;
        JS_GetLength(ctx, matsProp, &len);
        mi.materials.clear();
        for (std::int64_t i = 0; i < len; ++i) {
            JSValue e = JS_GetPropertyUint32(ctx, matsProp, static_cast<std::uint32_t>(i));
            auto math = unpackHandle<render::MaterialTag>(ctx, e, "core.MeshInstance.materials");
            JS_FreeValue(ctx, e);
            if (auto* err = std::get_if<Error>(&math)) { JS_FreeValue(ctx, matsProp); return *err; }
            mi.materials[static_cast<std::size_t>(i)] = std::get<render::MaterialHandle>(math);
        }
    }
    JS_FreeValue(ctx, matsProp);

    float tint[4]{mi.tint.r, mi.tint.g, mi.tint.b, mi.tint.a};
    if (auto e = jsOptFloatArray(ctx, data, "tint", tint, 4, "core.MeshInstance.tint")) return e;
    if (tint[3] < 0.0f || tint[3] > 1.0f)
        return Error{ErrorCode::OutOfRange, "core.MeshInstance.tint", "alpha must be in [0, 1]"};
    mi.tint = {tint[0], tint[1], tint[2], tint[3]};
    if (auto e = jsOptFloatArray(ctx, data, "params", mi.params.data(), 4, "core.MeshInstance.params")) return e;
    if (auto e = jsOptBool(ctx, data, "pickable", mi.pickable, "core.MeshInstance.pickable")) return e;
    if (auto e = jsOptBool(ctx, data, "castShadows", mi.castShadows, "core.MeshInstance.castShadows")) return e;
    if (auto e = jsOptUint32(ctx, data, "layers", mi.layers, "core.MeshInstance.layers")) return e;
    return {};
}

// Sixteen numbers, or null to go back to fovY or height.
Status patchProjection(JSContext* ctx, JSValueConst lens, std::optional<std::array<float, 16>>& to, const std::string& path) {
    JSValue v = JS_GetPropertyStr(ctx, lens, "projection");
    std::array<float, 16> m{};
    const bool given = !JS_IsUndefined(v), none = JS_IsNull(v), ok = !given || none || jsReadFloatArray(ctx, v, m.data(), 16);
    JS_FreeValue(ctx, v);
    if (!ok) return Error{ErrorCode::InvalidValue, path, "expected the 16 numbers of a Mat4, or null"};
    if (given) to = none ? std::nullopt : std::optional(m);
    return {};
}

Status patchLens(JSContext* ctx, render::Lens& lens, JSValueConst data) {
    if (JS_IsUndefined(data)) return render::validate(lens);
    if (!JS_IsObject(data)) return Error{ErrorCode::InvalidValue, "core.Lens", "expected Lens object"};
    if (auto e = jsOptBool(ctx, data, "orthographic", lens.orthographic, "core.Lens.orthographic")) return e;
    if (auto e = jsOptFloat(ctx, data, "fovY", lens.fovY, "core.Lens.fovY")) return e;
    if (auto e = jsOptFloat(ctx, data, "height", lens.height, "core.Lens.height")) return e;
    if (auto e = jsOptFloat(ctx, data, "near", lens.nearPlane, "core.Lens.near")) return e;
    if (auto e = jsOptFloat(ctx, data, "far", lens.farPlane, "core.Lens.far")) return e;
    if (auto e = jsOptInt32(ctx, data, "order", lens.order, "core.Lens.order")) return e;
    if (auto e = jsOptUint32(ctx, data, "layers", lens.layers, "core.Lens.layers")) return e;
    if (auto e = jsOptFloatArray(ctx, data, "viewport", lens.viewport.data(), 4, "core.Lens.viewport")) return e;
    if (auto e = patchProjection(ctx, data, lens.projection, "core.Lens.projection")) return e;
    return render::validate(lens);
}

Status patchLight(JSContext* ctx, render::Light& light, JSValueConst data) {
    if (JS_IsUndefined(data)) return render::validate(light);
    if (!JS_IsObject(data)) return Error{ErrorCode::InvalidValue, "core.Light", "expected Light object"};
    JSValue kProp = JS_GetPropertyStr(ctx, data, "kind");
    if (!JS_IsUndefined(kProp)) {
        if (!JS_IsString(kProp)) {
            JS_FreeValue(ctx, kProp);
            return Error{ErrorCode::InvalidValue, "core.Light.kind", "expected 'directional', 'point', or 'spot'"};
        }
        const std::string ks = jsReadString(ctx, kProp);
        JS_FreeValue(ctx, kProp);
        if (ks == "directional") light.kind = render::LightKind::Directional;
        else if (ks == "point") light.kind = render::LightKind::Point;
        else if (ks == "spot") light.kind = render::LightKind::Spot;
        else return Error{ErrorCode::InvalidValue, "core.Light.kind", "unknown light kind: " + ks};
    } else JS_FreeValue(ctx, kProp);
    float col[3]{light.color.x, light.color.y, light.color.z};
    if (auto e = jsOptFloatArray(ctx, data, "color", col, 3, "core.Light.color")) return e;
    light.color = {col[0], col[1], col[2]};
    if (auto e = jsOptFloat(ctx, data, "intensity", light.intensity, "core.Light.intensity")) return e;
    if (auto e = jsOptFloat(ctx, data, "range", light.range, "core.Light.range")) return e;
    if (auto e = jsOptFloat(ctx, data, "inner", light.inner, "core.Light.inner")) return e;
    if (auto e = jsOptFloat(ctx, data, "outer", light.outer, "core.Light.outer")) return e;
    if (auto e = jsOptBool(ctx, data, "castShadows", light.castShadows, "core.Light.castShadows")) return e;
    if (auto e = jsOptBool(ctx, data, "natural", light.natural, "core.Light.natural")) return e;
    if (auto e = jsOptUint32(ctx, data, "layers", light.layers, "core.Light.layers")) return e;
    if (auto e = jsOptFloat(ctx, data, "radius", light.radius, "core.Light.radius")) return e;
    return render::validate(light);
}

namespace {
template<class T, class PatchFn>
Status setCoreImpl(world::StepContext& step, EntityHandle handle, std::string_view name, PatchFn&& patch) {
    if (auto err = step.view().check(handle, name)) return err;
    T* ptr = step.write<T>(handle);
    if (step.violation()) return *step.violation();
    if (!ptr) return Error{ErrorCode::MissingComponent, std::string(name), "entity does not have this component"};
    T copy = *ptr;
    if (auto err = patch(copy)) return err;
    *ptr = std::move(copy);
    return {};
}

}  // namespace

Result<world::Transform> parseTransformJs(JSContext* ctx, JSValueConst v, const world::Transform& base) {
    if (!JS_IsObject(v)) return Error{ErrorCode::InvalidValue, "core.Transform", "expected transform object"};
    world::Transform t = base;
    float pos[3]{t.position.x, t.position.y, t.position.z};
    float scl[3]{t.scale.x, t.scale.y, t.scale.z};
    float rot[4]{t.rotation.x, t.rotation.y, t.rotation.z, t.rotation.w};
    if (auto e = jsOptFloatArray(ctx, v, "position", pos, 3, "core.Transform.position")) return *e;
    if (auto e = jsOptFloatArray(ctx, v, "scale", scl, 3, "core.Transform.scale")) return *e;
    if (auto e = jsOptFloatArray(ctx, v, "rotation", rot, 4, "core.Transform.rotation")) return *e;
    t.position = {pos[0], pos[1], pos[2]};
    t.scale = {scl[0], scl[1], scl[2]};
    t.rotation = {rot[0], rot[1], rot[2], rot[3]};
    if (!t.valid()) return Error{ErrorCode::InvalidValue, "core.Transform", "non-finite transform or non-unit quaternion"};
    return t;
}

Status checkInstanceHandles(const Instance& inst, const render::MeshInstance& next, const render::MeshInstance* old) {
    const auto* resources = inst.host->services.resources;
    if (!resources) return {};
    if (next.mesh && (!old || next.mesh != old->mesh) && !resources->usable(next.mesh))
        return Error{ErrorCode::StaleHandle, "core.MeshInstance.mesh", "mesh was released or never created"};
    for (std::size_t i = 0; i < next.materials.size(); ++i) {
        const auto material = next.materials[i];
        if (material && (!old || material != old->materials[i]) && !resources->usable(material))
            return Error{ErrorCode::StaleHandle, "core.MeshInstance.materials[" + std::to_string(i) + "]",
                         "material was released or never created"};
    }
    return {};
}

std::optional<Status> tryAddCoreComponent(JSContext* ctx, Instance& inst, world::Commands& cmds, world::Target tgt,
                                          std::string_view name, JSValueConst data) {
    if (name == "core.Transform") {
        if (JS_IsUndefined(data)) { cmds.setTransform(tgt, world::Transform{}); return Status{}; }
        auto tr = parseTransformJs(ctx, data);
        if (auto* err = std::get_if<Error>(&tr)) return Status{*err};
        cmds.setTransform(tgt, std::get<world::Transform>(tr));
        return Status{};
    }
    if (name == "core.Canvas") {
        render::Canvas c{};
        if (auto err = patchCanvas(ctx, c, data)) return Status{*err};
        cmds.add<render::Canvas>(tgt, c);
        return Status{};
    }
    if (name == "core.MeshInstance") {
        render::MeshInstance mi{};
        if (auto err = patchMeshInstance(ctx, mi, data, true)) return Status{*err};
        if (auto err = checkInstanceHandles(inst, mi, nullptr)) return Status{*err};
        cmds.add<render::MeshInstance>(tgt, mi);
        return Status{};
    }
    if (name == "core.Lens") {
        render::Lens lens{};
        if (auto err = patchLens(ctx, lens, data)) return Status{*err};
        cmds.add<render::Lens>(tgt, lens);
        return Status{};
    }
    if (name == "core.Light") {
        render::Light light{};
        if (auto err = patchLight(ctx, light, data)) return Status{*err};
        cmds.add<render::Light>(tgt, light);
        return Status{};
    }
    if (name == "core.Pose") {
        render::Pose pose{};
        if (auto err = patchPose(ctx, pose, data)) return Status{*err};
        cmds.add<render::Pose>(tgt, pose);
        return Status{};
    }
    if (name == "core.Bone") {
        render::Bone bone{};
        if (auto err = patchBone(ctx, bone, data)) return Status{*err};
        cmds.add<render::Bone>(tgt, bone);
        return Status{};
    }
    return std::nullopt;
}

std::optional<Status> trySetCoreComponent(JSContext* ctx, Instance& inst, EntityHandle handle,
                                          std::string_view name, JSValueConst data) {
    auto& step = *inst.stepCtx;
    if (name == "core.Transform") {
        if (auto err = step.view().check(handle, "core.Transform")) return Status{*err};
        const auto* existing = step.view().find<world::Transform>(handle);
        if (!existing) return Status{Error{ErrorCode::MissingComponent, "core.Transform", "entity does not have core.Transform"}};
        auto tr = parseTransformJs(ctx, data, *existing);
        if (auto* err = std::get_if<Error>(&tr)) return Status{*err};
        inst.host->rays.moved(handle);
        return Status{step.setTransform(handle, std::get<world::Transform>(tr))};
    }
    if (name == "core.Canvas") {
        if (!JS_IsObject(data)) return Status{Error{ErrorCode::InvalidValue, "core.Canvas", "expected Canvas object"}};
        return setCoreImpl<render::Canvas>(step, handle, name, [&](render::Canvas& c) { return patchCanvas(ctx, c, data); });
    }
    if (name == "core.MeshInstance") {
        inst.host->rays.look();
        return setCoreImpl<render::MeshInstance>(step, handle, name,
                                                 [&](render::MeshInstance& m) -> Status {
                                                     const auto old = m;
                                                     if (auto err = patchMeshInstance(ctx, m, data, false)) return err;
                                                     return checkInstanceHandles(inst, m, &old);
                                                 });
    }
    if (name == "core.Lens") {
        if (!JS_IsObject(data)) return Status{Error{ErrorCode::InvalidValue, "core.Lens", "expected Lens object"}};
        return setCoreImpl<render::Lens>(step, handle, name, [&](render::Lens& l) { return patchLens(ctx, l, data); });
    }
    if (name == "core.Light") {
        if (!JS_IsObject(data)) return Status{Error{ErrorCode::InvalidValue, "core.Light", "expected Light object"}};
        return setCoreImpl<render::Light>(step, handle, name, [&](render::Light& l) { return patchLight(ctx, l, data); });
    }
    if (name == "core.Pose") {
        inst.host->rays.moved(handle);
        return setCoreImpl<render::Pose>(step, handle, name, [&](render::Pose& p) { return patchPose(ctx, p, data); });
    }
    if (name == "core.Bone") return setCoreImpl<render::Bone>(step, handle, name, [&](render::Bone& b) { return patchBone(ctx, b, data); });
    return std::nullopt;
}

bool tryRemoveCoreComponent(world::Commands& cmds, world::Target tgt, std::string_view name) {
    if (name == "core.Transform") { cmds.remove<world::Transform>(tgt); return true; }
    if (name == "core.Canvas") { cmds.remove<render::Canvas>(tgt); return true; }
    if (name == "core.MeshInstance") { cmds.remove<render::MeshInstance>(tgt); return true; }
    if (name == "core.Lens") { cmds.remove<render::Lens>(tgt); return true; }
    if (name == "core.Light") { cmds.remove<render::Light>(tgt); return true; }
    if (name == "core.Pose") { cmds.remove<render::Pose>(tgt); return true; }
    if (name == "core.Bone") { cmds.remove<render::Bone>(tgt); return true; }
    return false;
}

}  // namespace haniya::script
