// Component columns for native systems: whole pools without a copy, or queries like ctx.query.
#include "Internal.hpp"

namespace haniya::script {
namespace {
Result<const TypedPool*> typedPool(world::StepContext& step, std::string_view component) {
    const auto type = step.view().typeNamed(component);
    if (!type) return Error{ErrorCode::MissingComponent, std::string(component), "component not registered in world"};
    const auto* pool = step.readPool(*type);
    if (step.violation()) return *step.violation();
    if (const auto* typed = dynamic_cast<const TypedPool*>(pool)) return typed;
    return Error{ErrorCode::Unsupported, std::string(component), "component is not a typed column pool"};
}
struct TextField { const TypedPool* pool; std::size_t field; };
Result<TextField> textField(world::StepContext& step, std::string_view component, std::string_view field) {
    const auto pool = typedPool(step, component);
    if (auto* error = std::get_if<Error>(&pool)) return *error;
    const auto* typed = std::get<const TypedPool*>(pool);
    const auto& fields = typed->desc().fields;
    for (std::size_t i = 0; i < fields.size(); ++i)
        if (fields[i].name == field && fields[i].kind == FieldKind::String) return TextField{typed, i};
    return Error{ErrorCode::MissingInput, std::string(component) + "." + std::string(field), "there is no such field with text"};
}
}  // namespace

Result<std::span<const EntityHandle>> Host::entitiesOf(world::StepContext& step, std::string_view component) {
    const auto pool = typedPool(step, component);
    if (auto* error = std::get_if<Error>(&pool)) return *error;
    return std::get<const TypedPool*>(pool)->handles();
}
Result<std::span<const std::string>> Host::textsOf(world::StepContext& step, std::string_view component, std::string_view field) {
    const auto found = textField(step, component, field);
    if (auto* error = std::get_if<Error>(&found)) return *error;
    const auto& [pool, i] = std::get<TextField>(found);
    return std::span<const std::string>(pool->strCol(i));
}
Result<std::uint64_t> Host::textVersion(world::StepContext& step, std::string_view component, std::string_view field) {
    const auto found = textField(step, component, field);
    if (auto* error = std::get_if<Error>(&found)) return *error;
    return std::get<TextField>(found).pool->textVersion(std::get<TextField>(found).field);
}

Result<ColumnView> Host::columnOf(world::StepContext& step, std::string_view component,
                                  std::string_view field, bool write) {
    const auto typeOpt = step.view().typeNamed(component);
    if (!typeOpt) return Error{ErrorCode::MissingComponent, std::string(component), "component not registered in world"};
    auto* basePool = write ? step.writePool(*typeOpt) : const_cast<world::detail::PoolBase*>(step.readPool(*typeOpt));
    if (step.violation()) return *step.violation();
    auto* typed = dynamic_cast<TypedPool*>(basePool);
    if (!typed) return Error{ErrorCode::Unsupported, std::string(component), "component is not a typed column pool"};
    const auto& fields = typed->desc().fields;
    for (std::size_t i = 0; i < fields.size(); ++i) {
        if (fields[i].name != field) continue;
        switch (fields[i].kind) {
        case FieldKind::F32: case FieldKind::Vec2: case FieldKind::Vec3: case FieldKind::Vec4: {
            auto& v = typed->f32Col(i);
            return ColumnView{v.data(), v.size(), NativeDType::F32};
        }
        case FieldKind::F64: {
            auto& v = typed->f64Col(i);
            return ColumnView{v.data(), v.size(), NativeDType::F64};
        }
        case FieldKind::I32: {
            auto& v = typed->i32Col(i);
            return ColumnView{v.data(), v.size(), NativeDType::I32};
        }
        case FieldKind::Bool: {
            auto& v = typed->boolCol(i);
            return ColumnView{v.data(), v.size(), NativeDType::U8};
        }
        case FieldKind::Entity: {
            auto& v = typed->entityCol(i);
            return ColumnView{v.data(), v.size(), NativeDType::U64};
        }
        case FieldKind::String:
            return Error{ErrorCode::Unsupported, std::string(component) + "." + std::string(field),
                         "holds text, which texts reads"};
        }
    }
    return Error{ErrorCode::MissingInput, std::string(component) + "." + std::string(field), "field not found"};
}

Status Host::query(world::StepContext& step, const std::vector<std::string>& components,
                   const std::function<Status(const NativeBatch&)>& run) {
    if (!impl_->active) return Error{ErrorCode::Locked, "query", "no script runtime is active"};
    std::vector<EntityHandle> entities;
    std::vector<StagedComponent> staged;
    if (auto err = stageQuery(step, components, entities, staged)) return err;
    for (auto& sc : staged) keepOriginals(sc);
    std::vector<std::uint64_t> ids(entities.size());
    for (std::size_t i = 0; i < ids.size(); ++i) ids[i] = (std::uint64_t(entities[i].generation) << 32) | entities[i].slot;
    const NativeBatch batch{ids, [&](std::string_view component, std::string_view field) -> Result<ColumnView> {
        const std::string path = std::string(component) + "." + std::string(field);
        const auto view = [](auto& values, NativeDType type) { return ColumnView{values.data(), values.size(), type}; };
        for (auto& sc : staged) {
            if (sc.name != component) continue;
            if (sc.isTransform) {
                if (field == "position") return view(sc.transform.pos, NativeDType::F32);
                if (field == "rotation") return view(sc.transform.rot, NativeDType::F32);
                if (field == "scale") return view(sc.transform.scl, NativeDType::F32);
            }
            for (auto& f : sc.fields) {
                if (f.name != field) continue;
                switch (f.kind) {
                case FieldKind::F64: return view(f.f64, NativeDType::F64);
                case FieldKind::I32: return view(f.i32, f.unsignedInts ? NativeDType::U32 : NativeDType::I32);
                case FieldKind::Bool: return view(f.u8, NativeDType::U8);
                case FieldKind::Entity: return view(f.u64, NativeDType::U64);
                case FieldKind::String: return Error{ErrorCode::Unsupported, path, "holds text, which texts reads"};
                default: return view(f.f32, NativeDType::F32);
                }
            }
            return Error{ErrorCode::MissingInput, path, "field not found"};
        }
        return Error{ErrorCode::Undeclared, path, "component is not part of this query"};
    }};
    if (auto err = run(batch)) return err;
    return validateAndCommitQuery(impl_->active->ctx, *impl_->active, step, entities, staged);
}

}  // namespace haniya::script
