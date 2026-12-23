#include "Internal.hpp"
#include <bit>
#include <cmath>
#include <cstring>

namespace haniya::script {
namespace {
// Bits, not values: -0 differs from 0.
bool same(float a, float b) { return std::bit_cast<std::uint32_t>(a) == std::bit_cast<std::uint32_t>(b); }
bool same(double a, double b) { return std::bit_cast<std::uint64_t>(a) == std::bit_cast<std::uint64_t>(b); }
template<class T> bool same(const T& a, const T& b) { return a == b; }
bool sameRow(const float* a, const float* b, std::size_t count) { return std::memcmp(a, b, count * sizeof(float)) == 0; }
// Copies the values that differ from the ones before.
template<class T> void overlay(T* to, const T* now, const T* before, std::size_t count) {
    for (std::size_t i = 0; i < count; ++i)
        if (!same(now[i], before[i])) to[i] = now[i];
}
}  // namespace

void overlayRow(StagedField& to, std::size_t toRow, const StagedField& from, std::size_t row) {
    switch (from.kind) {
    case FieldKind::F32: case FieldKind::Vec2: case FieldKind::Vec3: case FieldKind::Vec4: {
        const auto k = kindComponents(from.kind);
        return overlay(&to.f32[toRow * k], &from.f32[row * k], &from.origF32[row * k], k);
    }
    case FieldKind::F64: return overlay(&to.f64[toRow], &from.f64[row], &from.origF64[row], 1);
    case FieldKind::I32: return overlay(&to.i32[toRow], &from.i32[row], &from.origI32[row], 1);
    case FieldKind::Bool: return overlay(&to.u8[toRow], &from.u8[row], &from.origU8[row], 1);
    case FieldKind::Entity: return overlay(&to.u64[toRow], &from.u64[row], &from.origU64[row], 1);
    case FieldKind::String: return overlay(&to.str[toRow], &from.str[row], &from.origStr[row], 1);
    }
}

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

    // Phase 2: store what the callback changed in the batch. Everything else may be older than the
    // world, because ctx.set and nested queries write while the callback runs.
    for (auto& sc : staged) {
        if (!sc.writable) continue;
        if (sc.isTransform) {
            const auto& c = sc.transform;
            for (std::size_t i = 0; i < n; ++i) {
                const bool turned = !sameRow(&c.rot[i * 4], &c.origRot[i * 4], 4);
                if (!turned && sameRow(&c.pos[i * 3], &c.origPos[i * 3], 3) && sameRow(&c.scl[i * 3], &c.origScl[i * 3], 3)) continue;
                world::Transform t = *step.view().find<world::Transform>(entities[i]);
                overlay(&t.position.x, &c.pos[i * 3], &c.origPos[i * 3], 3);
                overlay(&t.scale.x, &c.scl[i * 3], &c.origScl[i * 3], 3);
                if (turned) std::memcpy(&t.rotation.x, &c.rot[i * 4], 4 * sizeof(float));  // Its numbers belong together.
                inst.host->rays.moved(entities[i]);
                if (auto err = step.setTransform(entities[i], t)) return err;
            }
            continue;
        }
        if (sc.core) {
            inst.host->rays.look();
            if (auto err = sc.core->commit(step)) return err;
            continue;
        }
        std::vector<std::size_t> rows(n);
        for (std::size_t i = 0; i < n; ++i) rows[i] = *sc.pool->rowOf(entities[i].slot);
        for (std::size_t f = 0; f < sc.fields.size(); ++f) {
            const auto& sf = sc.fields[f];
            const auto store = [&](auto& to, const auto& now, const auto& before, std::size_t k = 1) {
                for (std::size_t row = 0, i = 0; row < n; ++row)
                    for (std::size_t part = 0; part < k; ++part, ++i)
                        if (!same(now[i], before[i])) to[rows[row] * k + part] = now[i];
            };
            switch (sf.kind) {
            case FieldKind::F32: case FieldKind::Vec2: case FieldKind::Vec3: case FieldKind::Vec4:
                store(sc.pool->f32Col(f), sf.f32, sf.origF32, kindComponents(sf.kind));
                break;
            case FieldKind::F64: store(sc.pool->f64Col(f), sf.f64, sf.origF64); break;
            case FieldKind::I32: store(sc.pool->i32Col(f), sf.i32, sf.origI32); break;
            case FieldKind::Bool: store(sc.pool->boolCol(f), sf.u8, sf.origU8); break;
            case FieldKind::Entity: store(sc.pool->entityCol(f), sf.u64, sf.origU64); break;
            case FieldKind::String: store(sc.pool->strCol(f), sf.str, sf.origStr); break;
            }
        }
    }
    return {};
}

}  // namespace haniya::script
