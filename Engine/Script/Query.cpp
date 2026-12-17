#include "Internal.hpp"
#include <cstring>

namespace haniya::script {
namespace {

std::string shortName(std::string_view full) {
    const auto dot = full.rfind('.');
    return dot == std::string_view::npos ? std::string(full) : std::string(full.substr(dot + 1));
}

JSValue wrapTyped(JSContext* ctx, void* ptr, std::size_t bytes, JSTypedArrayEnum kind, std::vector<JSValue>& buffers) {
    static std::uint8_t dummy = 0;
    auto* raw = bytes ? static_cast<std::uint8_t*>(ptr) : &dummy;
    JSValue ab = JS_NewArrayBuffer(ctx, raw, bytes, 0, nullptr, nullptr, false);
    buffers.push_back(ab);
    return JS_NewTypedArray(ctx, 1, &ab, kind);
}

struct BufferDetacher {
    JSContext* ctx{};
    std::vector<JSValue> buffers;
    ~BufferDetacher() {
        for (JSValue ab : buffers) {
            JS_DetachArrayBuffer(ctx, ab);
            JS_FreeValue(ctx, ab);
        }
    }
};

}  // namespace

JSValue jsQuery(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    if (!inst || !inst->stepCtx)
        return throwError(ctx, Error{ErrorCode::Locked, "query", "query can only run inside a system step"});
    if (argc < 2 || !JS_IsArray(argv[0]) || !JS_IsFunction(ctx, argv[1]))
        return throwError(ctx, Error{ErrorCode::InvalidValue, "query", "expected query(components[], callback)"});

    auto& step = *inst->stepCtx;
    const auto& world = step.view();
    std::int64_t compCount = 0;
    JS_GetLength(ctx, argv[0], &compCount);
    if (compCount <= 0)
        return throwError(ctx, Error{ErrorCode::InvalidValue, "query", "query requires at least one component"});

    std::vector<std::uint32_t> types;
    std::vector<char> writeFlags;
    std::vector<StagedComponent> staged;
    types.reserve(static_cast<std::size_t>(compCount));
    writeFlags.reserve(static_cast<std::size_t>(compCount));
    staged.reserve(static_cast<std::size_t>(compCount));

    for (std::int64_t i = 0; i < compCount; ++i) {
        JSValue elem = JS_GetPropertyUint32(ctx, argv[0], static_cast<std::uint32_t>(i));
        const std::string name = jsCompName(ctx, elem);
        JS_FreeValue(ctx, elem);
        if (name.empty())
            return throwError(ctx, Error{ErrorCode::InvalidValue, "query", "invalid component reference"});
        const auto typeOpt = world.typeNamed(name);
        if (!typeOpt)
            return throwError(ctx, Error{ErrorCode::MissingComponent, name, "component not registered in world"});
        const bool writable = step.declared(name, true);
        if (!writable && !step.declared(name, false))
            return throwError(ctx, Error{ErrorCode::Undeclared, name, "component not declared in reads or writes"});
        StagedComponent sc;
        sc.name = name;
        sc.type = *typeOpt;
        sc.writable = writable;
        sc.isTransform = (name == "core.Transform");
        if (!sc.isTransform) {
            auto* basePool = writable ? step.writePool(sc.type) : const_cast<world::detail::PoolBase*>(step.readPool(sc.type));
            sc.pool = dynamic_cast<TypedPool*>(basePool);
            if (!sc.pool)
                return throwError(ctx, Error{ErrorCode::Unsupported, name, "component is not queryable as typed columns"});
        }
        types.push_back(sc.type);
        writeFlags.push_back(writable ? 1 : 0);
        staged.push_back(std::move(sc));
    }

    std::vector<EntityHandle> entities;
    if (auto err = step.join(types, writeFlags, entities)) return throwError(ctx, *err);
    const std::size_t n = entities.size();

    std::vector<std::uint64_t> entityIds(n);
    for (std::size_t i = 0; i < n; ++i)
        entityIds[i] = (std::uint64_t(entities[i].generation) << 32) | entities[i].slot;

    BufferDetacher detacher{ctx, {}};
    JSValue batch = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, batch, "count", JS_NewUint32(ctx, static_cast<std::uint32_t>(n)));
    JS_SetPropertyStr(ctx, batch, "entities",
                      wrapTyped(ctx, entityIds.data(), entityIds.size() * sizeof(std::uint64_t), JS_TYPED_ARRAY_BIG_UINT64, detacher.buffers));

    std::map<std::string, int> shortCounts;
    for (const auto& sc : staged) ++shortCounts[shortName(sc.name)];

    for (auto& sc : staged) {
        JSValue viewObj = JS_NewObject(ctx);
        if (sc.isTransform) {
            sc.transform.pos.resize(n * 3);
            sc.transform.rot.resize(n * 4);
            sc.transform.scl.resize(n * 3);
            for (std::size_t i = 0; i < n; ++i) {
                const auto* t = world.find<world::Transform>(entities[i]);
                sc.transform.pos[i * 3] = t->position.x; sc.transform.pos[i * 3 + 1] = t->position.y; sc.transform.pos[i * 3 + 2] = t->position.z;
                sc.transform.rot[i * 4] = t->rotation.x; sc.transform.rot[i * 4 + 1] = t->rotation.y; sc.transform.rot[i * 4 + 2] = t->rotation.z; sc.transform.rot[i * 4 + 3] = t->rotation.w;
                sc.transform.scl[i * 3] = t->scale.x; sc.transform.scl[i * 3 + 1] = t->scale.y; sc.transform.scl[i * 3 + 2] = t->scale.z;
            }
            sc.transform.origPos = sc.transform.pos;
            sc.transform.origRot = sc.transform.rot;
            sc.transform.origScl = sc.transform.scl;
            JS_SetPropertyStr(ctx, viewObj, "position", wrapTyped(ctx, sc.transform.pos.data(), sc.transform.pos.size() * sizeof(float), JS_TYPED_ARRAY_FLOAT32, detacher.buffers));
            JS_SetPropertyStr(ctx, viewObj, "rotation", wrapTyped(ctx, sc.transform.rot.data(), sc.transform.rot.size() * sizeof(float), JS_TYPED_ARRAY_FLOAT32, detacher.buffers));
            JS_SetPropertyStr(ctx, viewObj, "scale", wrapTyped(ctx, sc.transform.scl.data(), sc.transform.scl.size() * sizeof(float), JS_TYPED_ARRAY_FLOAT32, detacher.buffers));
        } else {
            const auto& desc = sc.pool->desc();
            sc.fields.resize(desc.fields.size());
            std::vector<std::size_t> rows(n);
            for (std::size_t i = 0; i < n; ++i) rows[i] = *sc.pool->rowOf(entities[i].slot);
            for (std::size_t f = 0; f < desc.fields.size(); ++f) {
                auto& sf = sc.fields[f];
                sf.kind = desc.fields[f].kind;
                sf.name = desc.fields[f].name;
                const auto k = kindComponents(sf.kind);
                switch (sf.kind) {
                case FieldKind::F32: case FieldKind::Vec2: case FieldKind::Vec3: case FieldKind::Vec4: {
                    sf.f32.resize(n * k);
                    const auto& src = sc.pool->f32Col(f);
                    for (std::size_t i = 0; i < n; ++i) std::memcpy(&sf.f32[i * k], &src[rows[i] * k], k * sizeof(float));
                    if (!sc.writable) sf.origF32 = sf.f32;
                    JS_SetPropertyStr(ctx, viewObj, sf.name.c_str(), wrapTyped(ctx, sf.f32.data(), sf.f32.size() * sizeof(float), JS_TYPED_ARRAY_FLOAT32, detacher.buffers));
                    break;
                }
                case FieldKind::F64: {
                    sf.f64.resize(n);
                    const auto& src = sc.pool->f64Col(f);
                    for (std::size_t i = 0; i < n; ++i) sf.f64[i] = src[rows[i]];
                    if (!sc.writable) sf.origF64 = sf.f64;
                    JS_SetPropertyStr(ctx, viewObj, sf.name.c_str(), wrapTyped(ctx, sf.f64.data(), sf.f64.size() * sizeof(double), JS_TYPED_ARRAY_FLOAT64, detacher.buffers));
                    break;
                }
                case FieldKind::I32: {
                    sf.i32.resize(n);
                    const auto& src = sc.pool->i32Col(f);
                    for (std::size_t i = 0; i < n; ++i) sf.i32[i] = src[rows[i]];
                    if (!sc.writable) sf.origI32 = sf.i32;
                    JS_SetPropertyStr(ctx, viewObj, sf.name.c_str(), wrapTyped(ctx, sf.i32.data(), sf.i32.size() * sizeof(std::int32_t), JS_TYPED_ARRAY_INT32, detacher.buffers));
                    break;
                }
                case FieldKind::Bool: {
                    sf.u8.resize(n);
                    const auto& src = sc.pool->boolCol(f);
                    for (std::size_t i = 0; i < n; ++i) sf.u8[i] = src[rows[i]];
                    if (!sc.writable) sf.origU8 = sf.u8;
                    JS_SetPropertyStr(ctx, viewObj, sf.name.c_str(), wrapTyped(ctx, sf.u8.data(), sf.u8.size(), JS_TYPED_ARRAY_UINT8, detacher.buffers));
                    break;
                }
                case FieldKind::Entity: {
                    sf.u64.resize(n);
                    const auto& src = sc.pool->entityCol(f);
                    for (std::size_t i = 0; i < n; ++i) sf.u64[i] = src[rows[i]];
                    if (!sc.writable) sf.origU64 = sf.u64;
                    JS_SetPropertyStr(ctx, viewObj, sf.name.c_str(), wrapTyped(ctx, sf.u64.data(), sf.u64.size() * sizeof(std::uint64_t), JS_TYPED_ARRAY_BIG_UINT64, detacher.buffers));
                    break;
                }
                case FieldKind::String: {
                    sf.str.resize(n);
                    const auto& src = sc.pool->strCol(f);
                    JSValue arr = JS_NewArray(ctx);
                    for (std::size_t i = 0; i < n; ++i) {
                        sf.str[i] = src[rows[i]];
                        JS_SetPropertyUint32(ctx, arr, static_cast<std::uint32_t>(i),
                                             JS_NewStringLen(ctx, sf.str[i].data(), sf.str[i].size()));
                    }
                    sf.origStr = sf.str;
                    sf.jsArray = JS_DupValue(ctx, arr);
                    JS_SetPropertyStr(ctx, viewObj, sf.name.c_str(), arr);
                    break;
                }
                }
            }
        }
        const std::string sn = shortName(sc.name);
        if (shortCounts[sn] == 1 && sn != sc.name)
            JS_SetPropertyStr(ctx, batch, sn.c_str(), JS_DupValue(ctx, viewObj));
        JS_SetPropertyStr(ctx, batch, sc.name.c_str(), viewObj);
    }

    JSValue callRet = JS_Call(ctx, argv[1], JS_UNDEFINED, 1, &batch);
    for (JSValue ab : detacher.buffers) {
        JS_DetachArrayBuffer(ctx, ab);
        JS_FreeValue(ctx, ab);
    }
    detacher.buffers.clear();

    auto freeStrArrays = [&] {
        for (auto& sc : staged)
            for (auto& sf : sc.fields)
                if (!JS_IsUndefined(sf.jsArray)) {
                    JS_FreeValue(ctx, sf.jsArray);
                    sf.jsArray = JS_UNDEFINED;
                }
    };

    if (JS_IsException(callRet)) {
        freeStrArrays();
        JS_FreeValue(ctx, batch);
        return JS_EXCEPTION;
    }
    JS_FreeValue(ctx, callRet);

    auto status = validateAndCommitQuery(ctx, step, entities, staged);
    freeStrArrays();
    JS_FreeValue(ctx, batch);
    return status ? throwError(ctx, *status) : JS_UNDEFINED;
}

}  // namespace haniya::script
