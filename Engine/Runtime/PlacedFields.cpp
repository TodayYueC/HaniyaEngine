// The fields of a placed object by the names that changes by hand use.
#include "PlacedFields.hpp"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <charconv>
#include <cmath>

namespace haniya::runtime {
namespace {
using schema::Value;
using world::Vec3;

Value three(Vec3 v) { return schema::Vec3{v.x, v.y, v.z}; }
Vec3 three(const Value& v) {
    const auto& a = std::get<schema::Vec3>(v);
    return {float(a[0]), float(a[1]), float(a[2])};
}

template<class T> struct Field {
    const char* name;
    Value (*get)(const T&);
    void (*set)(T&, const Value&);
};
#define HANIYA_NUMBER(T, name, member) {name, [](const T& x) { return Value{double(x.member)}; }, [](T& x, const Value& v) { x.member = decltype(x.member)(std::get<double>(v)); }}
#define HANIYA_SWITCH(T, name, member) {name, [](const T& x) { return Value{x.member}; }, [](T& x, const Value& v) { x.member = std::get<bool>(v); }}
const Field<render::Light> lightFields[]{
    {"kind", [](const render::Light& l) { return Value{std::string(render::kindName(l.kind))}; },
     [](render::Light& l, const Value& v) {
         for (const auto kind : {render::LightKind::Directional, render::LightKind::Point, render::LightKind::Spot})
             if (render::kindName(kind) == std::get<std::string>(v)) return void(l.kind = kind);
         throw std::invalid_argument("expected directional, point or spot");
     }},
    {"color", [](const render::Light& l) { return three(l.color); }, [](render::Light& l, const Value& v) { l.color = three(v); }},
    HANIYA_NUMBER(render::Light, "intensity", intensity), HANIYA_NUMBER(render::Light, "range", range), HANIYA_NUMBER(render::Light, "inner", inner),
    HANIYA_NUMBER(render::Light, "outer", outer), HANIYA_SWITCH(render::Light, "castShadows", castShadows), HANIYA_SWITCH(render::Light, "natural", natural), HANIYA_NUMBER(render::Light, "radius", radius)};
const Field<render::Lens> lensFields[]{
    HANIYA_SWITCH(render::Lens, "orthographic", orthographic), HANIYA_NUMBER(render::Lens, "fovY", fovY), HANIYA_NUMBER(render::Lens, "height", height),
    HANIYA_NUMBER(render::Lens, "near", nearPlane), HANIYA_NUMBER(render::Lens, "far", farPlane), HANIYA_NUMBER(render::Lens, "order", order)};
#undef HANIYA_NUMBER
#undef HANIYA_SWITCH

template<class T, std::size_t N> const Field<T>* named(const Field<T> (&fields)[N], std::string_view name) {
    const auto it = std::find_if(fields, fields + N, [&](const auto& f) { return name == f.name; });
    return it == fields + N ? nullptr : it;
}

content::SceneValue plain(const Value& v) {
    return std::visit([](const auto& x) -> content::SceneValue {
        using T = std::decay_t<decltype(x)>;
        if constexpr (std::is_same_v<T, bool> || std::is_same_v<T, double> || std::is_same_v<T, std::string>) return x;
        else if constexpr (std::is_same_v<T, std::optional<base::AssetId>>) throw std::invalid_argument("components have no fields for assets");
        else return std::vector<double>(x.begin(), x.end());
    }, v);
}
Value typed(const content::SceneValue& v) {
    if (const auto* b = std::get_if<bool>(&v)) return *b;
    if (const auto* n = std::get_if<double>(&v)) return *n;
    if (const auto* s = std::get_if<std::string>(&v)) return *s;
    if (const auto* m = std::get_if<content::SceneMember>(&v)) return m->key;
    const auto& list = std::get<std::vector<double>>(v);
    const auto fill = [&](auto array) { return std::copy_n(list.begin(), std::min(list.size(), array.size()), array.begin()), Value{array}; };
    return list.size() == 2 ? fill(schema::Vec2{}) : list.size() == 3 ? fill(schema::Vec3{}) : fill(schema::Vec4{});
}
Value fallback(const script::FieldDesc& f) {
    if (f.kind == script::FieldKind::Entity) return std::string{};
    return std::visit([](const auto& x) -> Value {
        using T = std::decay_t<decltype(x)>;
        if constexpr (std::is_same_v<T, bool> || std::is_same_v<T, std::string>) return x;
        else if constexpr (std::is_arithmetic_v<T>) return double(x);
        else {
            std::array<double, std::tuple_size_v<T>> out{};
            std::copy(x.begin(), x.end(), out.begin());
            return out;
        }
    }, f.fallback);
}

// "material" is what all slots wear, "material/2" what one does. Empty is the mesh's own.
std::optional<schema::Value> materialOf(const Part& part, std::string_view slot) {
    if (!part.mesh) return {};
    if (part.materials.empty()) return schema::Value{std::string{}};
    if (slot.empty()) {
        const bool one = std::all_of(part.materials.begin(), part.materials.end(), [&](const auto& m) { return m == part.materials[0]; });
        return schema::Value{one ? part.materials[0] : std::string{}};
    }
    const auto at = std::stoul(std::string(slot));
    return schema::Value{part.materials.size() == 1 ? part.materials[0] : at < part.materials.size() ? part.materials[at] : std::string{}};
}

// "Health/points" of the component "Health"; names of components may have a "/" themselves.
struct ComponentField {
    std::string component, field;
};
ComponentField split(const std::string& text, const script::Host& host) {
    const auto slash = text.rfind('/');
    if (slash == text.npos || host.component(text)) return {text, {}};
    return {text.substr(0, slash), text.substr(slash + 1)};
}

std::optional<Value> componentField(const Part& part, const ComponentField& at, const script::Host& host) {
    const auto whole = at.field.empty();
    if (at.component == "core.Light") {
        if (whole) return Value{part.light.has_value()};
        const auto* f = named(lightFields, at.field);
        return f && part.light ? std::optional{f->get(*part.light)} : std::nullopt;
    }
    if (at.component == "core.Lens") {
        if (whole) return Value{part.lens.has_value()};
        const auto* f = named(lensFields, at.field);
        return f && part.lens ? std::optional{f->get(*part.lens)} : std::nullopt;
    }
    const auto* known = host.component(at.component);
    if (!known) return {};
    const auto it = std::find_if(part.components.begin(), part.components.end(), [&](const auto& c) { return c.name == at.component; });
    if (whole) return Value{it != part.components.end()};
    if (it == part.components.end()) return {};
    const auto f = std::find_if(known->fields.begin(), known->fields.end(), [&](const auto& each) { return each.name == at.field; });
    if (f == known->fields.end()) return {};
    const auto value = it->fields.find(at.field);
    return value == it->fields.end() ? fallback(*f) : typed(value->second);
}

void setComponentField(Part& part, const ComponentField& at, const Value& value, const script::Host& host) {
    const auto whole = at.field.empty();
    const bool present = whole && std::get<bool>(value);
    if (at.component == "core.Light") {
        if (!whole) named(lightFields, at.field)->set(*part.light, value);
        else if (!present) part.light.reset();
        else if (!part.light) part.light.emplace();
        return;
    }
    if (at.component == "core.Lens") {
        if (!whole) named(lensFields, at.field)->set(*part.lens, value);
        else if (!present) part.lens.reset();
        else if (!part.lens) part.lens.emplace();
        return;
    }
    const auto it = std::find_if(part.components.begin(), part.components.end(), [&](const auto& c) { return c.name == at.component; });
    if (whole) {
        if (present && it == part.components.end()) part.components.push_back({at.component, {}});
        if (!present && it != part.components.end()) part.components.erase(it);
        return;
    }
    const auto& fields = host.component(at.component)->fields;
    const auto f = std::find_if(fields.begin(), fields.end(), [&](const auto& each) { return each.name == at.field; });
    it->fields[at.field] = f->kind == script::FieldKind::Entity ? content::SceneValue{content::SceneMember{std::get<std::string>(value)}} : plain(value);
}
}  // namespace

std::optional<Value> fieldOf(const Part& part, const std::string& field, const script::Host& host) {
    if (field == "translation") return part.moves ? std::optional{three(part.local.position)} : std::nullopt;
    if (field == "scale") return part.moves ? std::optional{three(part.local.scale)} : std::nullopt;
    if (field == "rotation") return part.moves ? std::optional{Value{schema::Vec4{part.local.rotation.x, part.local.rotation.y, part.local.rotation.z, part.local.rotation.w}}} : std::nullopt;
    if (field == "visible") return Value{!part.hidden};
    if (field == "deleted") return Value{false};
    if (field == "tint") return part.mesh ? std::optional{Value{schema::Vec4{part.mesh->tint.r, part.mesh->tint.g, part.mesh->tint.b, part.mesh->tint.a}}} : std::nullopt;
    if (field.starts_with("material")) return materialOf(part, field.size() > 9 ? std::string_view(field).substr(9) : std::string_view{});
    if (field.starts_with("component:")) return componentField(part, split(field.substr(10), host), host);
    return {};
}

void setField(Part& part, const std::string& field, const Value& value, const script::Host& host) {
    if (field == "translation") part.local.position = three(value);
    else if (field == "scale") part.local.scale = three(value);
    else if (field == "rotation") {
        const auto& q = std::get<schema::Vec4>(value);
        const auto length = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
        part.local.rotation = {float(q[0] / length), float(q[1] / length), float(q[2] / length), float(q[3] / length)};
    } else if (field == "visible") part.hidden = !std::get<bool>(value);
    else if (field == "tint") {
        const auto& c = std::get<schema::Vec4>(value);
        part.mesh->tint = {float(c[0]), float(c[1]), float(c[2]), float(c[3])};
    } else setComponentField(part, split(field.substr(10), host), value, host);
}

std::string valueText(const Value& value) {
    // Most come from a 32-bit number, whose shortest text is the one that somebody wrote.
    const auto number = [](double v) {
        char text[32];
        const auto end = double(float(v)) == v ? std::to_chars(text, text + sizeof text, float(v)) : std::to_chars(text, text + sizeof text, v);
        return std::string(text, end.ptr);
    };
    return std::visit([&](const auto& v) -> std::string {
        using T = std::decay_t<decltype(v)>;
        if constexpr (std::is_same_v<T, std::optional<base::AssetId>>) return v ? nlohmann::json(v->text()).dump() : "null";
        else if constexpr (std::is_same_v<T, bool>) return v ? "true" : "false";
        else if constexpr (std::is_same_v<T, double>) return number(v);
        else if constexpr (std::is_same_v<T, std::string>) return nlohmann::json(v).dump();
        else {
            std::string out;
            for (const auto each : v) out += (out.empty() ? "[" : ", ") + number(each);
            return out + "]";
        }
    }, value);
}
bool sameValue(const Value& a, const Value& b) {
    if (a.index() != b.index()) return false;
    return std::visit([&](const auto& x) {
        using T = std::decay_t<decltype(x)>;
        const auto near = [](double p, double q) { return std::abs(p - q) <= 1e-5 * std::max({1., std::abs(p), std::abs(q)}); };
        const auto& y = std::get<T>(b);
        if constexpr (std::is_same_v<T, double>) return near(x, y);
        else if constexpr (std::is_same_v<T, schema::Vec2> || std::is_same_v<T, schema::Vec3> || std::is_same_v<T, schema::Vec4>)
            return std::equal(x.begin(), x.end(), y.begin(), near);
        else return x == y;
    }, a);
}

bool sameMesh(const std::optional<render::MeshInstance>& x, const std::optional<render::MeshInstance>& y) {
    return x.has_value() == y.has_value() && (!x || (x->mesh == y->mesh && x->materials == y->materials && x->tint == y->tint && x->params == y->params && x->layers == y->layers &&
                                                     x->castShadows == y->castShadows && x->pickable == y->pickable));
}
}
