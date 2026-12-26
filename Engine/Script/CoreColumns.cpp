// Built-in render components as query columns and as plain objects for ctx.get.
#include "Internal.hpp"
#include <haniya/render/Components.hpp>
#include <haniya/render/Pose.hpp>
#include <cstring>

namespace haniya::script {
namespace {

using Field = StagedField;

template<class Tag> std::uint64_t pack(render::Handle<Tag> h) {
    return h ? (std::uint64_t(h.generation) << 32) | h.slot : 0;
}
template<class Handle> Handle unpack(std::uint64_t v) { return Handle{std::uint32_t(v), std::uint32_t(v >> 32)}; }

template<class T> struct Column {
    const char* name;
    FieldKind kind;
    void (*load)(const T&, Field&, std::size_t);
    void (*store)(T&, const Field&, std::size_t);
    bool unsignedInts = false;
};

#define HANIYA_F32(T, name, member) \
    {name, FieldKind::F32, [](const T& c, Field& f, std::size_t i) { f.f32[i] = c.member; }, \
     [](T& c, const Field& f, std::size_t i) { c.member = f.f32[i]; }}
#define HANIYA_BOOL(T, name, member) \
    {name, FieldKind::Bool, [](const T& c, Field& f, std::size_t i) { f.u8[i] = c.member; }, \
     [](T& c, const Field& f, std::size_t i) { c.member = f.u8[i] != 0; }}
#define HANIYA_I32(T, name, member) \
    {name, FieldKind::I32, [](const T& c, Field& f, std::size_t i) { f.i32[i] = c.member; }, \
     [](T& c, const Field& f, std::size_t i) { c.member = f.i32[i]; }}
#define HANIYA_U32(T, name, member) \
    {name, FieldKind::I32, [](const T& c, Field& f, std::size_t i) { f.i32[i] = std::int32_t(c.member); }, \
     [](T& c, const Field& f, std::size_t i) { c.member = std::uint32_t(f.i32[i]); }, true}
#define HANIYA_FLOATS(T, name, member, kind, count) \
    {name, kind, [](const T& c, Field& f, std::size_t i) { std::memcpy(&f.f32[i * count], &c.member, count * sizeof(float)); }, \
     [](T& c, const Field& f, std::size_t i) { std::memcpy(static_cast<void*>(&c.member), &f.f32[i * count], count * sizeof(float)); }}

const std::vector<Column<render::MeshInstance>>& columnsOf(const render::MeshInstance*) {
    using T = render::MeshInstance;
    static const std::vector<Column<T>> list{
        {"mesh", FieldKind::Entity, [](const T& c, Field& f, std::size_t i) { f.u64[i] = pack(c.mesh); },
         [](T& c, const Field& f, std::size_t i) { c.mesh = unpack<render::MeshHandle>(f.u64[i]); }},
        // Slot 0; ctx.get and ctx.set cover meshes with more slots.
        {"material", FieldKind::Entity, [](const T& c, Field& f, std::size_t i) { f.u64[i] = pack(c.materials[0]); },
         [](T& c, const Field& f, std::size_t i) { c.materials[0] = unpack<render::MaterialHandle>(f.u64[i]); }},
        HANIYA_FLOATS(T, "tint", tint, FieldKind::Vec4, 4),
        HANIYA_FLOATS(T, "params", params, FieldKind::Vec4, 4),
        HANIYA_U32(T, "layers", layers),
        HANIYA_BOOL(T, "castShadows", castShadows),
        HANIYA_BOOL(T, "pickable", pickable),
    };
    return list;
}
const std::vector<Column<render::Canvas>>& columnsOf(const render::Canvas*) {
    using T = render::Canvas;
    static const std::vector<Column<T>> list{
        HANIYA_I32(T, "layer", layer), HANIYA_I32(T, "order", order), HANIYA_BOOL(T, "clip", clip),
        HANIYA_FLOATS(T, "scissor", scissor, FieldKind::Vec4, 4),
    };
    return list;
}
const char* lightName(render::LightKind kind) {
    return kind == render::LightKind::Point ? "point" : kind == render::LightKind::Spot ? "spot" : "directional";
}
const std::vector<Column<render::Light>>& columnsOf(const render::Light*) {
    using T = render::Light;
    static const std::vector<Column<T>> list{
        {"kind", FieldKind::String, [](const T& c, Field& f, std::size_t i) { f.str[i] = lightName(c.kind); },
         [](T& c, const Field& f, std::size_t i) {
             c.kind = f.str[i] == "point" ? render::LightKind::Point : f.str[i] == "spot" ? render::LightKind::Spot
                                                                                          : render::LightKind::Directional;
         }},
        HANIYA_FLOATS(T, "color", color, FieldKind::Vec3, 3), HANIYA_F32(T, "intensity", intensity), HANIYA_F32(T, "range", range),
        HANIYA_F32(T, "inner", inner), HANIYA_F32(T, "outer", outer), HANIYA_BOOL(T, "castShadows", castShadows), HANIYA_BOOL(T, "natural", natural),
        HANIYA_U32(T, "layers", layers), HANIYA_F32(T, "radius", radius),
    };
    return list;
}
const std::vector<Column<render::Lens>>& columnsOf(const render::Lens*) {
    using T = render::Lens;
    static const std::vector<Column<T>> list{
        HANIYA_BOOL(T, "orthographic", orthographic), HANIYA_F32(T, "fovY", fovY), HANIYA_F32(T, "height", height),
        HANIYA_F32(T, "near", nearPlane), HANIYA_F32(T, "far", farPlane), HANIYA_I32(T, "order", order),
        HANIYA_U32(T, "layers", layers), HANIYA_FLOATS(T, "viewport", viewport, FieldKind::Vec4, 4),
    };
    return list;
}
// Poses are lists of any length, so queries only find them; ctx.get and ctx.set read and write them.
const std::vector<Column<render::Pose>>& columnsOf(const render::Pose*) {
    static const std::vector<Column<render::Pose>> list;
    return list;
}
const std::vector<Column<render::Bone>>& columnsOf(const render::Bone*) {
    using T = render::Bone;
    static const std::vector<Column<T>> list{HANIYA_I32(T, "joint", joint)};
    return list;
}
#undef HANIYA_F32
#undef HANIYA_BOOL
#undef HANIYA_I32
#undef HANIYA_U32
#undef HANIYA_FLOATS

Status checkValue(const Instance& inst, const render::MeshInstance& next, const render::MeshInstance& old) {
    if (next.tint.a < 0.0f || next.tint.a > 1.0f)
        return Error{ErrorCode::OutOfRange, "core.MeshInstance.tint", "alpha must be in [0, 1]"};
    return checkInstanceHandles(inst, next, &old);
}
Status checkValue(const Instance&, const render::Canvas& next, const render::Canvas&) {
    if (next.scissor[2] < 0.0f || next.scissor[3] < 0.0f)
        return Error{ErrorCode::InvalidValue, "core.Canvas.scissor", "width and height must not be negative"};
    return {};
}
Status checkValue(const Instance&, const render::Light& next, const render::Light&) { return render::validate(next); }
Status checkValue(const Instance&, const render::Lens& next, const render::Lens&) { return render::validate(next); }

Status checkValue(const Instance&, const render::Pose&, const render::Pose&) { return {}; }
Status checkValue(const Instance&, const render::Bone& next, const render::Bone&) {
    if (next.joint < 0) return Error{ErrorCode::OutOfRange, "core.Bone.joint", "expected the number of a joint"};
    return {};
}

template<class T> class ColumnsOf final : public CoreColumns {
public:
    void load(const world::World& world, const std::vector<EntityHandle>& entities, std::vector<Field>& fields) override {
        const auto& columns = columnsOf(static_cast<const T*>(nullptr));
        fields.resize(columns.size());
        for (std::size_t c = 0; c < columns.size(); ++c) {
            auto& f = fields[c];
            f.kind = columns[c].kind;
            f.name = columns[c].name;
            f.unsignedInts = columns[c].unsignedInts;
            resizeField(f, entities.size());
        }
        for (std::size_t i = 0; i < entities.size(); ++i) {
            const T& value = *world.find<T>(entities[i]);
            for (std::size_t c = 0; c < columns.size(); ++c) columns[c].load(value, fields[c], i);
        }
    }
    // Builds the edited values without touching the world, so a refused row changes nothing.
    Status prepare(const Instance& inst, const world::World& world, const std::vector<EntityHandle>& entities,
                   const std::vector<Field>& fields) override {
        const auto& columns = columnsOf(static_cast<const T*>(nullptr));
        for (const auto& f : fields)
            if (f.name == "kind" && f.kind == FieldKind::String)
                for (const auto& s : f.str)
                    if (s != "directional" && s != "point" && s != "spot")
                        return Error{ErrorCode::InvalidValue, "core.Light.kind", "expected 'directional', 'point' or 'spot', got '" + s + "'"};
        std::vector<Field> merged(columns.size());  // One row: the component now, with the edited values.
        for (std::size_t c = 0; c < columns.size(); ++c) {
            merged[c].kind = columns[c].kind;
            resizeField(merged[c], 1);
        }
        for (std::size_t i = 0; i < entities.size(); ++i) {
            bool changed = false;
            for (std::size_t c = 0; c < columns.size() && !changed; ++c) changed = fieldChanged(fields[c], i);
            if (!changed) continue;
            const T& old = *world.find<T>(entities[i]);
            T next = old;
            for (std::size_t c = 0; c < columns.size(); ++c) {
                if (!fieldChanged(fields[c], i)) continue;
                columns[c].load(old, merged[c], 0);
                overlayRow(merged[c], 0, fields[c], i);
                columns[c].store(next, merged[c], 0);
            }
            if (auto err = checkValue(inst, next, old)) return err;
            edits_.emplace_back(entities[i], std::move(next));
        }
        return {};
    }
    Status commit(world::StepContext& step) override {
        for (auto& [entity, value] : edits_) {
            auto* target = step.write<T>(entity);
            if (step.violation()) return *step.violation();
            *target = std::move(value);
        }
        return {};
    }

private:
    std::vector<std::pair<EntityHandle, T>> edits_;
};

JSValue numbers(JSContext* ctx, std::initializer_list<float> values) { return jsNewFloats(ctx, {values.begin(), values.size()}); }
JSValue numbers(JSContext* ctx, const std::array<float, 4>& v) { return numbers(ctx, {v[0], v[1], v[2], v[3]}); }

struct Writer {
    JSContext* ctx;
    JSValue out = JS_NewObject(ctx);
    Instance& inst = *static_cast<Instance*>(JS_GetContextOpaque(ctx));
    void put(const char* name, JSValue v) { JS_DefinePropertyValue(ctx, out, inst.literal(name), v, JS_PROP_C_W_E); }
    void number(const char* name, double v) { put(name, JS_NewFloat64(ctx, v)); }
    void boolean(const char* name, bool v) { put(name, JS_NewBool(ctx, v)); }
};

JSValue toObject(JSContext* ctx, const world::Transform& t) {
    Writer w{ctx};
    w.put("position", numbers(ctx, {t.position.x, t.position.y, t.position.z}));
    w.put("rotation", numbers(ctx, {t.rotation.x, t.rotation.y, t.rotation.z, t.rotation.w}));
    w.put("scale", numbers(ctx, {t.scale.x, t.scale.y, t.scale.z}));
    return w.out;
}
JSValue toObject(JSContext* ctx, const render::MeshInstance& m) {
    Writer w{ctx};
    w.put("mesh", packHandle(ctx, m.mesh));
    JSValue materials = JS_NewArray(ctx);
    for (std::size_t i = 0; i < m.materials.size(); ++i)
        JS_SetPropertyUint32(ctx, materials, std::uint32_t(i), packHandle(ctx, m.materials[i]));
    w.put("materials", materials);
    w.put("tint", numbers(ctx, {m.tint.r, m.tint.g, m.tint.b, m.tint.a}));
    w.put("params", numbers(ctx, m.params));
    w.number("layers", m.layers);
    w.boolean("castShadows", m.castShadows);
    w.boolean("pickable", m.pickable);
    return w.out;
}
JSValue toObject(JSContext* ctx, const render::Canvas& c) {
    Writer w{ctx};
    w.number("layer", c.layer);
    w.number("order", c.order);
    w.put("scissor", c.clip ? numbers(ctx, c.scissor) : JS_NULL);
    return w.out;
}
JSValue toObject(JSContext* ctx, const render::Light& l) {
    Writer w{ctx};
    w.put("kind", JS_NewString(ctx, lightName(l.kind)));
    w.put("color", numbers(ctx, {l.color.x, l.color.y, l.color.z}));
    w.number("intensity", l.intensity);
    w.number("range", l.range);
    w.number("inner", l.inner);
    w.number("outer", l.outer);
    w.boolean("castShadows", l.castShadows);
    w.boolean("natural", l.natural);
    w.number("layers", l.layers);
    w.number("radius", l.radius);
    return w.out;
}
JSValue toObject(JSContext* ctx, const render::Lens& l) {
    Writer w{ctx};
    w.boolean("orthographic", l.orthographic);
    w.number("fovY", l.fovY);
    w.number("height", l.height);
    w.number("near", l.nearPlane);
    w.number("far", l.farPlane);
    w.number("order", l.order);
    w.number("layers", l.layers);
    w.put("viewport", numbers(ctx, l.viewport));
    w.put("projection", l.projection ? jsNewFloats(ctx, {l.projection->data(), 16}) : JS_NULL);
    return w.out;
}
JSValue toObject(JSContext* ctx, const render::Pose& p) {
    static const render::PoseData none;
    const auto& data = p.data ? *p.data : none;
    std::vector<float> flat;
    for (const auto& j : data.joints) {
        for (const auto& v : {j.axis[0], j.axis[1], j.axis[2], j.origin}) flat.insert(flat.end(), {v.x, v.y, v.z});
    }
    Writer w{ctx};
    w.put("joints", jsNewTypedArray(ctx, JS_TYPED_ARRAY_FLOAT32, flat.data(), flat.size() * 4));
    w.put("morphs", jsNewTypedArray(ctx, JS_TYPED_ARRAY_FLOAT32, data.morphs.data(), data.morphs.size() * 4));
    return w.out;
}
JSValue toObject(JSContext* ctx, const render::Bone& b) {
    Writer w{ctx};
    w.number("joint", b.joint);
    return w.out;
}
template<class T> std::optional<JSValue> snapshot(JSContext* ctx, const world::World& world, EntityHandle h) {
    const T* value = world.find<T>(h);
    return value ? toObject(ctx, *value) : JS_UNDEFINED;
}

}  // namespace

std::unique_ptr<CoreColumns> makeCoreColumns(std::string_view component) {
    if (component == "core.MeshInstance") return std::make_unique<ColumnsOf<render::MeshInstance>>();
    if (component == "core.Canvas") return std::make_unique<ColumnsOf<render::Canvas>>();
    if (component == "core.Light") return std::make_unique<ColumnsOf<render::Light>>();
    if (component == "core.Lens") return std::make_unique<ColumnsOf<render::Lens>>();
    if (component == "core.Pose") return std::make_unique<ColumnsOf<render::Pose>>();
    if (component == "core.Bone") return std::make_unique<ColumnsOf<render::Bone>>();
    return nullptr;
}

std::optional<JSValue> coreSnapshot(JSContext* ctx, const world::World& world, EntityHandle h, std::string_view name) {
    if (name == "core.Transform") return snapshot<world::Transform>(ctx, world, h);
    if (name == "core.MeshInstance") return snapshot<render::MeshInstance>(ctx, world, h);
    if (name == "core.Canvas") return snapshot<render::Canvas>(ctx, world, h);
    if (name == "core.Light") return snapshot<render::Light>(ctx, world, h);
    if (name == "core.Lens") return snapshot<render::Lens>(ctx, world, h);
    if (name == "core.Pose") return snapshot<render::Pose>(ctx, world, h);
    if (name == "core.Bone") return snapshot<render::Bone>(ctx, world, h);
    return std::nullopt;
}

}  // namespace haniya::script
