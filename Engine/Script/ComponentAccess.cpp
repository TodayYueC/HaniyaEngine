// ctx.get, ctx.has and ctx.set: one component of one entity as a plain object.
#include "Internal.hpp"

namespace haniya::script {
namespace {

struct Access {
    EntityHandle entity;
    const KnownComponent* component;
};

// By its name or by what defineComponent returned. Null when the world has no such component.
const KnownComponent* known(JSContext* ctx, Instance& inst, JSValueConst ref) {
    JSValue text = JS_IsObject(ref) ? jsGetProp(ctx, ref, "__component") : JS_DupValue(ctx, ref);
    const JSAtom atom = JS_IsString(text) ? JS_ValueToAtom(ctx, text) : JS_ATOM_NULL;
    JS_FreeValue(ctx, text);
    const auto& world = inst.stepCtx->view();
    auto it = inst.known.find(atom);
    if (it != inst.known.end() && world.pool(it->second.type)) {  // The index of a pool is never given to another one.
        JS_FreeAtom(ctx, atom);
    } else {
        KnownComponent found{jsCompName(ctx, ref)};
        const auto type = world.typeNamed(found.name);
        if (!type) {
            JS_FreeAtom(ctx, atom);
            return nullptr;
        }
        found.type = *type;
        if (const auto* pool = dynamic_cast<const TypedPool*>(world.pool(*type))) {
            found.scripted = true;
            for (const auto& field : pool->desc().fields) found.fields.push_back(JS_NewAtomLen(ctx, field.name.data(), field.name.size()));
        }
        if (it != inst.known.end()) {
            for (const JSAtom field : it->second.fields) JS_FreeAtom(ctx, field);
            JS_FreeAtom(ctx, atom);
            it->second = std::move(found);
        } else {
            it = inst.known.emplace(atom, std::move(found)).first;
        }
    }
    auto& component = it->second;
    if (component.turn != inst.turn) {
        component.turn = inst.turn;
        component.reads = inst.stepCtx->declared(component.name, false);
        component.writes = inst.stepCtx->declared(component.name, true);
    }
    return &component;
}

Result<Access> resolve(JSContext* ctx, Instance& inst, JSValueConst entity, JSValueConst ref, const char* op, bool write) {
    auto live = unpackLive(ctx, entity, inst, op);
    if (auto* err = std::get_if<Error>(&live)) {
        err->path += ".entity";
        return *err;
    }
    const auto* component = known(ctx, inst, ref);
    if (!component) return Error{ErrorCode::MissingComponent, jsCompName(ctx, ref), "unknown component"};
    if (!(write ? component->writes : component->reads))
        return Error{ErrorCode::Undeclared, component->name,
                     write ? (inst.stepCtx->lookingOnly() ? "a test can look at the world but not change it" : "add it to this system's writes") : "add it to this system's reads or writes"};
    return Access{std::get<EntityHandle>(live), component};
}

// One field of a row, straight from its column.
JSValue columnToJs(JSContext* ctx, const TypedPool& pool, std::size_t field, std::size_t row) {
    const auto floats = [&](std::size_t n) { return jsNewFloats(ctx, {&pool.f32Col(field)[row * n], n}); };
    switch (pool.desc().fields[field].kind) {
    case FieldKind::F32: return JS_NewFloat64(ctx, pool.f32Col(field)[row]);
    case FieldKind::F64: return JS_NewFloat64(ctx, pool.f64Col(field)[row]);
    case FieldKind::I32: return JS_NewInt32(ctx, pool.i32Col(field)[row]);
    case FieldKind::Bool: return JS_NewBool(ctx, pool.boolCol(field)[row] != 0);
    case FieldKind::Vec2: return floats(2);
    case FieldKind::Vec3: return floats(3);
    case FieldKind::Vec4: return floats(4);
    case FieldKind::Entity: return JS_NewBigUint64(ctx, pool.entityCol(field)[row]);
    case FieldKind::String: return JS_NewStringLen(ctx, pool.strCol(field)[row].data(), pool.strCol(field)[row].size());
    }
    return JS_UNDEFINED;
}

// Values are written only when all of them are right.
Status patchRow(JSContext* ctx, Instance& inst, const KnownComponent& component, TypedPool& pool, EntityHandle entity, JSValueConst data) {
    JSPropertyEnum* props = nullptr;
    std::uint32_t count = 0;
    if (JS_GetOwnPropertyNames(ctx, &props, &count, data, JS_GPN_STRING_MASK | JS_GPN_ENUM_ONLY) != 0)
        return Error{ErrorCode::InvalidValue, component.name, "cannot enumerate properties"};
    std::vector<std::pair<std::size_t, FieldValue>> values;
    values.reserve(count);
    Status error;
    for (std::uint32_t i = 0; i < count && !error; ++i) {
        const auto field = std::size_t(std::find(component.fields.begin(), component.fields.end(), props[i].atom) - component.fields.begin());
        const auto path = [&] {
            const char* key = JS_AtomToCString(ctx, props[i].atom);
            std::string out = component.name + "." + (key ? key : "?");
            JS_FreeCString(ctx, key);
            return out;
        };
        if (field == component.fields.size()) {
            error = Error{ErrorCode::InvalidValue, path(), "component has no such field"};
            break;
        }
        JSValue value = JS_GetProperty(ctx, data, props[i].atom);
        if (!JS_IsUndefined(value)) {
            auto parsed = jsToFieldValue(ctx, value, pool.desc().fields[field].kind, inst.host->simulation->world().id(), {});
            if (auto* e = std::get_if<Error>(&parsed)) error = Error{e->code, path(), std::move(e->message)};
            else values.emplace_back(field, std::get<FieldValue>(std::move(parsed)));
        }
        JS_FreeValue(ctx, value);
    }
    JS_FreePropertyEnum(ctx, props, count);
    if (error) return error;
    const auto row = pool.rowOf(entity.slot);
    if (!row) return Error{ErrorCode::MissingComponent, component.name, "entity does not have this component"};
    for (const auto& [field, value] : values) pool.writeField(*row, field, value);
    return {};
}

JSValue valueToJs(JSContext* ctx, const FieldValue& value, FieldKind kind) {
    const auto floats = [&](const auto& a) {
        JSValue out = JS_NewArray(ctx);
        for (std::size_t i = 0; i < a.size(); ++i) JS_SetPropertyUint32(ctx, out, std::uint32_t(i), JS_NewFloat64(ctx, a[i]));
        return out;
    };
    switch (kind) {
    case FieldKind::F32: return JS_NewFloat64(ctx, std::get<float>(value));
    case FieldKind::F64: return JS_NewFloat64(ctx, std::get<double>(value));
    case FieldKind::I32: return JS_NewInt32(ctx, std::get<std::int32_t>(value));
    case FieldKind::Bool: return JS_NewBool(ctx, std::get<bool>(value));
    case FieldKind::Vec2: return floats(std::get<std::array<float, 2>>(value));
    case FieldKind::Vec3: return floats(std::get<std::array<float, 3>>(value));
    case FieldKind::Vec4: return floats(std::get<std::array<float, 4>>(value));
    case FieldKind::Entity: return JS_NewBigUint64(ctx, std::get<std::uint64_t>(value));
    case FieldKind::String: {
        const auto& s = std::get<std::string>(value);
        return JS_NewStringLen(ctx, s.data(), s.size());
    }
    }
    return JS_UNDEFINED;
}

// The step and what is asked for, or a thrown error.
std::optional<Access> asked(JSContext* ctx, int argc, JSValueConst* argv, const char* op, int wanted, const char* expected) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    std::optional<Error> error;
    if (!inst || !inst->stepCtx) error = Error{ErrorCode::Locked, op, "outside step"};
    else if (argc < wanted) error = Error{ErrorCode::InvalidValue, op, expected};
    if (!error) {
        auto access = resolve(ctx, *inst, argv[0], argv[1], op, wanted == 3);
        if (auto* found = std::get_if<Access>(&access)) return *found;
        error = std::get<Error>(std::move(access));
    }
    throwError(ctx, *error);
    return {};
}

JSValue jsGet(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    const auto access = asked(ctx, argc, argv, "get", 2, "expected (entity, component)");
    if (!access) return JS_EXCEPTION;
    const auto& component = *access->component;
    const auto& world = static_cast<Instance*>(JS_GetContextOpaque(ctx))->stepCtx->view();
    if (!component.scripted) {
        if (auto core = coreSnapshot(ctx, world, access->entity, component.name)) return *core;
        return throwError(ctx, Error{ErrorCode::Unsupported, component.name, "component has no script representation"});
    }
    const auto& pool = static_cast<const TypedPool&>(*world.pool(component.type));
    const auto row = pool.rowOf(access->entity.slot);
    if (!row) return JS_UNDEFINED;
    JSValue out = JS_NewObject(ctx);
    for (std::size_t i = 0; i < component.fields.size(); ++i)
        JS_DefinePropertyValue(ctx, out, component.fields[i], columnToJs(ctx, pool, i, *row), JS_PROP_C_W_E);
    return out;
}

JSValue jsHas(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    // What was spawned in this step has nothing yet: like everything commands do, it is there from the end of the step on.
    if (auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx)); inst && inst->stepCtx && argc >= 2) {
        const auto target = unpackTarget(ctx, argv[0], *inst, "has");
        if (const auto* found = std::get_if<world::Target>(&target); found && !std::holds_alternative<EntityHandle>(*found)) return JS_FALSE;
    }
    const auto access = asked(ctx, argc, argv, "has", 2, "expected (entity, component)");
    if (!access) return JS_EXCEPTION;
    const auto& world = static_cast<Instance*>(JS_GetContextOpaque(ctx))->stepCtx->view();
    return JS_NewBool(ctx, world.pool(access->component->type)->contains(access->entity.slot));
}

JSValue jsSet(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    const auto access = asked(ctx, argc, argv, "set", 3, "expected (entity, component, data)");
    if (!access) return JS_EXCEPTION;
    const auto& component = *access->component;
    auto& inst = *static_cast<Instance*>(JS_GetContextOpaque(ctx));
    if (!component.scripted) {
        if (auto core = trySetCoreComponent(ctx, inst, access->entity, component.name, argv[2])) return *core ? throwError(ctx, **core) : JS_UNDEFINED;
        return throwError(ctx, Error{ErrorCode::Unsupported, component.name, "component has no script representation"});
    }
    if (!JS_IsObject(argv[2]) || JS_IsArray(argv[2])) return throwError(ctx, Error{ErrorCode::InvalidValue, component.name, "expected component data object"});
    auto& pool = static_cast<TypedPool&>(*inst.stepCtx->writePool(component.type));
    if (auto err = patchRow(ctx, inst, component, pool, access->entity, argv[2])) return throwError(ctx, *err);
    return JS_UNDEFINED;
}

}  // namespace

JSValue fieldsToJs(JSContext* ctx, const std::vector<FieldDesc>& fields, const std::vector<FieldValue>& values) {
    JSValue out = JS_NewObject(ctx);
    for (std::size_t i = 0; i < values.size(); ++i) JS_SetPropertyStr(ctx, out, fields[i].name.c_str(), valueToJs(ctx, values[i], fields[i].kind));
    return out;
}

Status parseFieldValues(JSContext* ctx, JSValueConst obj, const std::vector<FieldDesc>& fields, std::vector<FieldValue>& values,
                        std::uint64_t worldId, const std::string& name, std::string_view what) {
    return forEachJsOwnProp(ctx, obj, name, [&](const std::string& key, JSValueConst value) -> Status {
        const auto field = std::find_if(fields.begin(), fields.end(), [&](const FieldDesc& f) { return f.name == key; });
        if (field == fields.end()) return Error{ErrorCode::InvalidValue, name + "." + key, std::string(what) + " has no such field"};
        if (JS_IsUndefined(value)) return {};
        auto parsed = jsToFieldValue(ctx, value, field->kind, worldId, name + "." + key);
        if (auto* e = std::get_if<Error>(&parsed)) return *e;
        values[std::size_t(field - fields.begin())] = std::get<FieldValue>(std::move(parsed));
        return {};
    });
}

void attachComponentAccess(JSContext* ctx, JSValue obj) {
    JS_SetPropertyStr(ctx, obj, "get", JS_NewCFunction(ctx, jsGet, "get", 2));
    JS_SetPropertyStr(ctx, obj, "has", JS_NewCFunction(ctx, jsHas, "has", 2));
    JS_SetPropertyStr(ctx, obj, "set", JS_NewCFunction(ctx, jsSet, "set", 3));
}

}  // namespace haniya::script
