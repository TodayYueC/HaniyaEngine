#include "Internal.hpp"
#include <cmath>
#include <cstring>

namespace haniya::script {

Status validateAndCommitQuery(JSContext* ctx, Instance& inst, world::StepContext& step, const std::vector<EntityHandle>& entities,
                              std::vector<StagedComponent>& staged) {
    const std::size_t n = entities.size();

    // Phase 1: validate every column before committing anything.
    for (auto& sc : staged) {
        if (sc.isTransform) {
            const bool changed = sc.transform.pos != sc.transform.origPos ||
                                 sc.transform.rot != sc.transform.origRot ||
                                 sc.transform.scl != sc.transform.origScl;
            if (!sc.writable && changed)
                return Error{ErrorCode::Undeclared, sc.name, "cannot write read-only component core.Transform"};
            if (sc.writable && changed) {
                for (std::size_t i = 0; i < n; ++i) {
                    world::Transform t{
                        {sc.transform.pos[i * 3], sc.transform.pos[i * 3 + 1], sc.transform.pos[i * 3 + 2]},
                        {sc.transform.rot[i * 4], sc.transform.rot[i * 4 + 1], sc.transform.rot[i * 4 + 2], sc.transform.rot[i * 4 + 3]},
                        {sc.transform.scl[i * 3], sc.transform.scl[i * 3 + 1], sc.transform.scl[i * 3 + 2]}};
                    if (!t.valid())
                        return Error{ErrorCode::InvalidValue, sc.name, "non-finite transform or non-unit quaternion"};
                }
            }
            continue;
        }
        for (auto& sf : sc.fields) {
            const std::string fpath = sc.name + "." + sf.name;
            if (!sc.writable) {
                bool mutated = false;
                switch (sf.kind) {
                case FieldKind::F32: case FieldKind::Vec2: case FieldKind::Vec3: case FieldKind::Vec4:
                    mutated = !sf.f32.empty() && std::memcmp(sf.f32.data(), sf.origF32.data(), sf.f32.size() * sizeof(float)) != 0;
                    break;
                case FieldKind::F64:
                    mutated = !sf.f64.empty() && std::memcmp(sf.f64.data(), sf.origF64.data(), sf.f64.size() * sizeof(double)) != 0;
                    break;
                case FieldKind::I32: mutated = sf.i32 != sf.origI32; break;
                case FieldKind::Bool: mutated = sf.u8 != sf.origU8; break;
                case FieldKind::Entity: mutated = sf.u64 != sf.origU64; break;
                case FieldKind::String: {
                    if (JS_IsUndefined(sf.jsArray)) break;  // Native systems do not get string columns.
                    std::int64_t len = 0;
                    JS_GetLength(ctx, sf.jsArray, &len);
                    mutated = static_cast<std::size_t>(len) != n;
                    for (std::size_t i = 0; !mutated && i < n; ++i) {
                        JSValue v = JS_GetPropertyUint32(ctx, sf.jsArray, static_cast<std::uint32_t>(i));
                        const char* s = JS_IsString(v) ? JS_ToCString(ctx, v) : nullptr;
                        if (!s || sf.origStr[i] != s) mutated = true;
                        if (s) JS_FreeCString(ctx, s);
                        JS_FreeValue(ctx, v);
                    }
                    break;
                }
                }
                if (mutated)
                    return Error{ErrorCode::Undeclared, fpath, "cannot write read-only component " + sc.name};
            } else {
                switch (sf.kind) {
                case FieldKind::F32: case FieldKind::Vec2: case FieldKind::Vec3: case FieldKind::Vec4:
                    for (float v : sf.f32)
                        if (!std::isfinite(v)) return Error{ErrorCode::InvalidValue, fpath, "expected finite float"};
                    break;
                case FieldKind::F64:
                    for (double v : sf.f64)
                        if (!std::isfinite(v)) return Error{ErrorCode::InvalidValue, fpath, "expected finite double"};
                    break;
                case FieldKind::Bool:
                    for (std::uint8_t v : sf.u8)
                        if (v > 1) return Error{ErrorCode::InvalidValue, fpath, "boolean column expects 0 or 1"};
                    break;
                case FieldKind::Entity:
                    for (std::uint64_t v : sf.u64)
                        if (v != 0 && (v >> 32) == 0)
                            return Error{ErrorCode::StaleHandle, fpath, "invalid entity handle (generation 0)"};
                    break;
                case FieldKind::String:
                    if (JS_IsUndefined(sf.jsArray)) break;
                    for (std::size_t i = 0; i < n; ++i) {
                        JSValue v = JS_GetPropertyUint32(ctx, sf.jsArray, static_cast<std::uint32_t>(i));
                        if (!JS_IsString(v)) {
                            JS_FreeValue(ctx, v);
                            return Error{ErrorCode::InvalidValue, fpath, "expected string element"};
                        }
                        sf.str[i] = jsReadString(ctx, v);
                        JS_FreeValue(ctx, v);
                    }
                    break;
                case FieldKind::I32: break;
                }
            }
        }
        if (sc.core && sc.writable)
            if (auto err = sc.core->prepare(inst, step.view(), entities, sc.fields)) return err;
    }

    // Phase 2: commit all writable columns atomically.
    for (auto& sc : staged) {
        if (!sc.writable) continue;
        if (sc.isTransform) {
            for (std::size_t i = 0; i < n; ++i) {
                if (std::memcmp(&sc.transform.pos[i * 3], &sc.transform.origPos[i * 3], 3 * sizeof(float)) == 0 &&
                    std::memcmp(&sc.transform.rot[i * 4], &sc.transform.origRot[i * 4], 4 * sizeof(float)) == 0 &&
                    std::memcmp(&sc.transform.scl[i * 3], &sc.transform.origScl[i * 3], 3 * sizeof(float)) == 0)
                    continue;
                world::Transform t{
                    {sc.transform.pos[i * 3], sc.transform.pos[i * 3 + 1], sc.transform.pos[i * 3 + 2]},
                    {sc.transform.rot[i * 4], sc.transform.rot[i * 4 + 1], sc.transform.rot[i * 4 + 2], sc.transform.rot[i * 4 + 3]},
                    {sc.transform.scl[i * 3], sc.transform.scl[i * 3 + 1], sc.transform.scl[i * 3 + 2]}};
                if (auto err = step.setTransform(entities[i], t)) return err;
            }
            continue;
        }
        if (sc.core) {
            if (auto err = sc.core->commit(step)) return err;
            continue;
        }
        std::vector<std::size_t> rows(n);
        for (std::size_t i = 0; i < n; ++i) rows[i] = *sc.pool->rowOf(entities[i].slot);
        for (std::size_t f = 0; f < sc.fields.size(); ++f) {
            const auto& sf = sc.fields[f];
            const auto k = kindComponents(sf.kind);
            switch (sf.kind) {
            case FieldKind::F32: case FieldKind::Vec2: case FieldKind::Vec3: case FieldKind::Vec4: {
                auto& dst = sc.pool->f32Col(f);
                for (std::size_t i = 0; i < n; ++i) std::memcpy(&dst[rows[i] * k], &sf.f32[i * k], k * sizeof(float));
                break;
            }
            case FieldKind::F64: {
                auto& dst = sc.pool->f64Col(f);
                for (std::size_t i = 0; i < n; ++i) dst[rows[i]] = sf.f64[i];
                break;
            }
            case FieldKind::I32: {
                auto& dst = sc.pool->i32Col(f);
                for (std::size_t i = 0; i < n; ++i) dst[rows[i]] = sf.i32[i];
                break;
            }
            case FieldKind::Bool: {
                auto& dst = sc.pool->boolCol(f);
                for (std::size_t i = 0; i < n; ++i) dst[rows[i]] = sf.u8[i];
                break;
            }
            case FieldKind::Entity: {
                auto& dst = sc.pool->entityCol(f);
                for (std::size_t i = 0; i < n; ++i) dst[rows[i]] = sf.u64[i];
                break;
            }
            case FieldKind::String: {
                auto& dst = sc.pool->strCol(f);
                for (std::size_t i = 0; i < n; ++i) dst[rows[i]] = sf.str[i];
                break;
            }
            }
        }
    }
    return {};
}

}  // namespace haniya::script
