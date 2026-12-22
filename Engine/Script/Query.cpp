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

void loadPool(const TypedPool& pool, const std::vector<EntityHandle>& entities, std::vector<StagedField>& fields) {
    const auto& desc = pool.desc();
    const std::size_t n = entities.size();
    fields.resize(desc.fields.size());
    std::vector<std::size_t> rows(n);
    for (std::size_t i = 0; i < n; ++i) rows[i] = *pool.rowOf(entities[i].slot);
    for (std::size_t f = 0; f < fields.size(); ++f) {
        auto& sf = fields[f];
        sf.kind = desc.fields[f].kind;
        sf.name = desc.fields[f].name;
        resizeField(sf, n);
        const auto gather = [&](auto& dst, const auto& src) {
            for (std::size_t i = 0; i < n; ++i) dst[i] = src[rows[i]];
        };
        switch (sf.kind) {
        case FieldKind::F32: case FieldKind::Vec2: case FieldKind::Vec3: case FieldKind::Vec4: {
            const auto k = kindComponents(sf.kind);
            const auto& src = pool.f32Col(f);
            for (std::size_t i = 0; i < n; ++i) std::memcpy(&sf.f32[i * k], &src[rows[i] * k], k * sizeof(float));
            break;
        }
        case FieldKind::F64: gather(sf.f64, pool.f64Col(f)); break;
        case FieldKind::I32: gather(sf.i32, pool.i32Col(f)); break;
        case FieldKind::Bool: gather(sf.u8, pool.boolCol(f)); break;
        case FieldKind::Entity: gather(sf.u64, pool.entityCol(f)); break;
        case FieldKind::String: gather(sf.str, pool.strCol(f)); break;
        }
    }
}

// The script edits the staged column in place.
JSValue wrapField(JSContext* ctx, StagedField& sf, std::vector<JSValue>& buffers) {
    const auto wrap = [&](auto& column, JSTypedArrayEnum type) {
        return wrapTyped(ctx, column.data(), column.size() * sizeof(column[0]), type, buffers);
    };
    switch (sf.kind) {
    case FieldKind::F32: case FieldKind::Vec2: case FieldKind::Vec3: case FieldKind::Vec4:
        return wrap(sf.f32, JS_TYPED_ARRAY_FLOAT32);
    case FieldKind::F64: return wrap(sf.f64, JS_TYPED_ARRAY_FLOAT64);
    case FieldKind::I32: return wrap(sf.i32, sf.unsignedInts ? JS_TYPED_ARRAY_UINT32 : JS_TYPED_ARRAY_INT32);
    case FieldKind::Bool: return wrap(sf.u8, JS_TYPED_ARRAY_UINT8);
    case FieldKind::Entity: return wrap(sf.u64, JS_TYPED_ARRAY_BIG_UINT64);
    case FieldKind::String: break;
    }
    JSValue arr = JS_NewArray(ctx);
    for (std::size_t i = 0; i < sf.str.size(); ++i)
        JS_SetPropertyUint32(ctx, arr, static_cast<std::uint32_t>(i), JS_NewStringLen(ctx, sf.str[i].data(), sf.str[i].size()));
    sf.jsArray = JS_DupValue(ctx, arr);
    return arr;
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

void resizeField(StagedField& f, std::size_t rows) {
    switch (f.kind) {
    case FieldKind::F32: case FieldKind::Vec2: case FieldKind::Vec3: case FieldKind::Vec4:
        f.f32.resize(rows * kindComponents(f.kind));
        break;
    case FieldKind::F64: f.f64.resize(rows); break;
    case FieldKind::I32: f.i32.resize(rows); break;
    case FieldKind::Bool: f.u8.resize(rows); break;
    case FieldKind::Entity: f.u64.resize(rows); break;
    case FieldKind::String: f.str.resize(rows); break;
    }
}

bool fieldChanged(const StagedField& f, std::size_t row) {
    switch (f.kind) {
    case FieldKind::F32: case FieldKind::Vec2: case FieldKind::Vec3: case FieldKind::Vec4: {
        const auto k = kindComponents(f.kind);
        return std::memcmp(&f.f32[row * k], &f.origF32[row * k], k * sizeof(float)) != 0;
    }
    case FieldKind::F64: return std::memcmp(&f.f64[row], &f.origF64[row], sizeof(double)) != 0;
    case FieldKind::I32: return f.i32[row] != f.origI32[row];
    case FieldKind::Bool: return f.u8[row] != f.origU8[row];
    case FieldKind::Entity: return f.u64[row] != f.origU64[row];
    case FieldKind::String: return f.str[row] != f.origStr[row];
    }
    return false;
}

// Checks the declarations, finds the entities and copies their columns.
Status stageQuery(world::StepContext& step, const std::vector<std::string>& names, std::vector<EntityHandle>& entities,
                  std::vector<StagedComponent>& staged) {
    const auto& world = step.view();
    if (names.empty()) return Error{ErrorCode::InvalidValue, "query", "query requires at least one component"};
    std::vector<std::uint32_t> types;
    std::vector<char> writeFlags;
    for (const auto& name : names) {
        const auto typeOpt = world.typeNamed(name);
        if (!typeOpt) return Error{ErrorCode::MissingComponent, name, "component not registered in world"};
        const bool writable = step.declared(name, true);
        if (!writable && !step.declared(name, false))
            return Error{ErrorCode::Undeclared, name, "component not declared in reads or writes"};
        StagedComponent sc;
        sc.name = name;
        sc.type = *typeOpt;
        sc.writable = writable;
        sc.isTransform = (name == "core.Transform");
        if (!sc.isTransform) {
            auto* basePool = writable ? step.writePool(sc.type) : const_cast<world::detail::PoolBase*>(step.readPool(sc.type));
            sc.pool = dynamic_cast<TypedPool*>(basePool);
            if (!sc.pool) sc.core = makeCoreColumns(name);
            if (!sc.pool && !sc.core)
                return Error{ErrorCode::Unsupported, name, "component is not queryable as typed columns"};
        }
        types.push_back(sc.type);
        writeFlags.push_back(writable ? 1 : 0);
        staged.push_back(std::move(sc));
    }
    if (auto err = step.join(types, writeFlags, entities)) return err;
    const std::size_t n = entities.size();
    for (auto& sc : staged) {
        if (!sc.isTransform) {
            if (sc.core) sc.core->load(world, entities, sc.fields);
            else loadPool(*sc.pool, entities, sc.fields);
            continue;
        }
        auto& t = sc.transform;
        t.pos.resize(n * 3);
        t.rot.resize(n * 4);
        t.scl.resize(n * 3);
        for (std::size_t i = 0; i < n; ++i) {
            const auto* from = world.find<world::Transform>(entities[i]);
            std::memcpy(&t.pos[i * 3], &from->position, 3 * sizeof(float));
            std::memcpy(&t.rot[i * 4], &from->rotation, 4 * sizeof(float));
            std::memcpy(&t.scl[i * 3], &from->scale, 3 * sizeof(float));
        }
        t.origPos = t.pos;
        t.origRot = t.rot;
        t.origScl = t.scl;
    }
    return {};
}

void keepOriginals(StagedComponent& sc) {
    if (sc.isTransform || (sc.writable && !sc.core)) return;  // The transform has them; plain pools are stored whole.
    for (auto& f : sc.fields) {
        f.origF32 = f.f32;
        f.origF64 = f.f64;
        f.origI32 = f.i32;
        f.origU8 = f.u8;
        f.origU64 = f.u64;
        f.origStr = f.str;
    }
}

JSValue jsQuery(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    if (!inst || !inst->stepCtx)
        return throwError(ctx, Error{ErrorCode::Locked, "query", "query can only run inside a system step"});
    if (argc < 2 || !JS_IsArray(argv[0]) || !JS_IsFunction(ctx, argv[1]))
        return throwError(ctx, Error{ErrorCode::InvalidValue, "query", "expected query(components[], callback)"});

    auto& step = *inst->stepCtx;
    std::int64_t compCount = 0;
    JS_GetLength(ctx, argv[0], &compCount);
    std::vector<std::string> names;
    for (std::int64_t i = 0; i < compCount; ++i) {
        JSValue elem = JS_GetPropertyUint32(ctx, argv[0], static_cast<std::uint32_t>(i));
        names.push_back(jsCompName(ctx, elem));
        JS_FreeValue(ctx, elem);
        if (names.back().empty())
            return throwError(ctx, Error{ErrorCode::InvalidValue, "query", "invalid component reference"});
    }
    std::vector<EntityHandle> entities;
    std::vector<StagedComponent> staged;
    if (auto err = stageQuery(step, names, entities, staged)) return throwError(ctx, *err);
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
            JS_SetPropertyStr(ctx, viewObj, "position", wrapTyped(ctx, sc.transform.pos.data(), sc.transform.pos.size() * sizeof(float), JS_TYPED_ARRAY_FLOAT32, detacher.buffers));
            JS_SetPropertyStr(ctx, viewObj, "rotation", wrapTyped(ctx, sc.transform.rot.data(), sc.transform.rot.size() * sizeof(float), JS_TYPED_ARRAY_FLOAT32, detacher.buffers));
            JS_SetPropertyStr(ctx, viewObj, "scale", wrapTyped(ctx, sc.transform.scl.data(), sc.transform.scl.size() * sizeof(float), JS_TYPED_ARRAY_FLOAT32, detacher.buffers));
        } else {
            keepOriginals(sc);
            for (auto& sf : sc.fields)
                JS_SetPropertyStr(ctx, viewObj, sf.name.c_str(), wrapField(ctx, sf, detacher.buffers));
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

    auto status = validateAndCommitQuery(ctx, *inst, step, entities, staged);
    freeStrArrays();
    JS_FreeValue(ctx, batch);
    return status ? throwError(ctx, *status) : JS_UNDEFINED;
}

}  // namespace haniya::script
