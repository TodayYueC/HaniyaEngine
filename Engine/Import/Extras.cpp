#include "Extras.hpp"
#include <algorithm>
#include <bit>

namespace haniya::importers {
namespace {
constexpr const char* lights[] = {"directional", "point", "spot"};
constexpr const char* blends[] = {"opaque", "mask", "blend", "additive", "multiply", "premultiplied"};
constexpr const char* alphas[] = {"opaque", "mask", "blend"};
constexpr const char* culls[] = {"back", "front", "none"};
constexpr const char* filters[] = {"linear", "nearest"};
constexpr const char* wraps[] = {"repeat", "clamp", "mirror"};
constexpr const char* usages[] = {"color", "data", "normal"};
constexpr const char* pixels[] = {"rgba8", "r8", "rg8", "rgba16f", "rgba32f", "r16f", "r32f", "d32f", "rg16f", "rg32f", "rg11b10f", "rgb10a2", "r16", "rg16", "rgba16",
    "r8ui", "rg8ui", "rgba8ui", "r16ui", "rg16ui", "rgba16ui", "r32ui", "rg32ui", "rgba32ui", "r8i", "rg8i", "rgba8i", "r16i", "rg16i", "rgba16i", "r32i", "rg32i", "rgba32i"};
constexpr const char* dimensions[] = {"2d", "cube", "2d-array", "3d"};
constexpr const char* attributes[] = {"f32", "f16", "u8norm", "u16", "u32"};
struct Uniform {
    const char* name;
    std::size_t words;
    char kind;  // f, i, u or b
};
constexpr Uniform uniforms[] = {{"float", 1, 'f'}, {"vec2", 2, 'f'}, {"vec3", 3, 'f'}, {"vec4", 4, 'f'}, {"int", 1, 'i'}, {"ivec2", 2, 'i'}, {"ivec4", 4, 'i'},
                                {"uint", 1, 'u'}, {"uvec2", 2, 'u'}, {"uvec4", 4, 'u'}, {"bool", 1, 'b'}, {"mat3", 9, 'f'}, {"mat4", 16, 'f'}};

Json vec(const base::Vec3& v) { return {v.x, v.y, v.z}; }
Json vec(const render::Color& v) { return {v.r, v.g, v.b, v.a}; }

// Reads what the functions above wrote; anything else in a file is an error with its place.
class Reader {
public:
    Reader(const Json& json, std::string where) : json_(json), where_(std::move(where)) {
        if (!json_.is_object()) wrong("", "expected an object");
    }
    [[noreturn]] void wrong(const std::string& key, const char* why) const { fail(ErrorCode::Corrupt, where_ + "/extras/haniya" + (key.empty() ? "" : "/" + key), why); }
    const Json* find(const char* key) const {
        const auto it = json_.find(key);
        return it == json_.end() ? nullptr : &*it;
    }
    void operator()(const char* key, bool& to) const { if (const auto* j = find(key)) { if (!j->is_boolean()) wrong(key, "expected true or false"); to = j->get<bool>(); } }
    void operator()(const char* key, float& to) const { if (const auto* j = find(key)) to = number(key, *j); }
    void operator()(const char* key, std::string& to) const { if (const auto* j = find(key)) { if (!j->is_string()) wrong(key, "expected text"); to = j->get<std::string>(); } }
    void operator()(const char* key, std::uint32_t& to) const { if (const auto* j = find(key)) to = std::uint32_t(whole(key, *j, 0, UINT32_MAX)); }
    void operator()(const char* key, std::int32_t& to) const { if (const auto* j = find(key)) to = std::int32_t(whole(key, *j, INT32_MIN, INT32_MAX)); }
    template<std::size_t N> void operator()(const char* key, std::array<float, N>& to) const {
        const auto* j = find(key);
        if (!j) return;
        if (!j->is_array() || j->size() != N) wrong(key, "has another number of values");
        for (std::size_t i = 0; i < N; ++i) to[i] = number(key, (*j)[i]);
    }
    void operator()(const char* key, base::Vec3& to) const {
        std::array<float, 3> v{to.x, to.y, to.z};
        (*this)(key, v);
        to = {v[0], v[1], v[2]};
    }
    void operator()(const char* key, render::Color& to) const {
        std::array<float, 4> v{to.r, to.g, to.b, to.a};
        (*this)(key, v);
        to = {v[0], v[1], v[2], v[3]};
    }
    template<class E, std::size_t N> void operator()(const char* key, const char* const (&names)[N], E& to) const {
        if (const auto* j = find(key)) to = E(word(key, names, *j));
    }
    template<class E, std::size_t N> void operator()(const char* key, const char* const (&names)[N], std::optional<E>& to) const {
        if (const auto* j = find(key)) to = E(word(key, names, *j));
    }
    float number(const std::string& key, const Json& j) const {
        if (!j.is_number()) wrong(key, "expected a number");
        return j.get<float>();
    }
    std::int64_t whole(const std::string& key, const Json& j, std::int64_t least, std::int64_t most) const {
        if (!j.is_number_integer() || j.get<std::int64_t>() < least || j.get<std::int64_t>() > most) wrong(key, "expected a whole number in range");
        return j.get<std::int64_t>();
    }
    template<std::size_t N> std::size_t word(const std::string& key, const char* const (&names)[N], const Json& j) const {
        for (std::size_t i = 0; i < N; ++i) if (j == names[i]) return i;
        wrong(key, "is not a word this engine knows");
    }

private:
    const Json& json_;
    std::string where_;
};
}  // namespace

std::optional<Json> ownExtras(const char* extras) {
    if (!extras || std::string_view(extras).find("\"haniya\"") == std::string_view::npos) return {};
    auto all = Json::parse(extras, nullptr, false);
    if (!all.is_object() || !all.contains("haniya") || !all["haniya"].is_object()) return {};  // Another program's.
    return std::move(all["haniya"]);
}

Json objectExtras(const ObjectData& o, const std::function<std::size_t(const std::string&)>& index) {
    const ObjectData plain;
    Json out = Json::object();
    if (o.tint != plain.tint) out["tint"] = vec(o.tint);
    if (o.params != plain.params) out["params"] = o.params;
    if (o.layers != plain.layers) out["layers"] = o.layers;
    if (!o.castShadows) out["castShadows"] = false;
    if (!o.pickable) out["pickable"] = false;
    if (!o.visible) out["visible"] = false;
    if (o.light) {
        const auto& l = *o.light;
        out["light"] = {{"kind", lights[std::size_t(l.kind)]}, {"color", vec(l.color)}, {"intensity", l.intensity}, {"range", l.range},
                        {"inner", l.inner}, {"outer", l.outer}, {"castShadows", l.castShadows}};
    }
    if (o.lens) {
        const auto& l = *o.lens;
        out["lens"] = {{"orthographic", l.orthographic}, {"fovY", l.fovY}, {"height", l.height}, {"near", l.nearPlane}, {"far", l.farPlane},
                       {"layers", l.layers}, {"viewport", l.viewport}, {"order", l.order}};
    }
    if (o.canvas) {
        out["canvas"] = {{"layer", o.canvas->layer}, {"order", o.canvas->order}};
        if (o.canvas->clip) out["canvas"]["scissor"] = o.canvas->scissor;
    }
    for (const auto& c : o.components) {
        auto& fields = out["components"][c.name] = Json::object();
        for (const auto& [name, value] : c.fields)
            fields[name] = std::visit([&](const auto& v) -> Json {
                if constexpr (std::is_same_v<std::decay_t<decltype(v)>, SceneMember>) return v.key.empty() ? Json{{"node", nullptr}} : Json{{"node", index(v.key)}};
                else return v;
            }, value);
    }
    return out;
}

ObjectData objectFrom(const Json& json, const std::string& where, const std::function<std::string(std::size_t)>& key) {
    ObjectData out;
    const Reader read(json, where);
    read("tint", out.tint), read("params", out.params), read("layers", out.layers);
    read("castShadows", out.castShadows), read("pickable", out.pickable), read("visible", out.visible);
    if (const auto* light = read.find("light")) {
        const Reader from(*light, where + "/light");
        auto& l = out.light.emplace();
        from("kind", lights, l.kind), from("color", l.color), from("intensity", l.intensity), from("range", l.range);
        from("inner", l.inner), from("outer", l.outer), from("castShadows", l.castShadows);
    }
    if (const auto* lens = read.find("lens")) {
        const Reader from(*lens, where + "/lens");
        auto& l = out.lens.emplace();
        from("orthographic", l.orthographic), from("fovY", l.fovY), from("height", l.height), from("near", l.nearPlane), from("far", l.farPlane);
        from("layers", l.layers), from("viewport", l.viewport), from("order", l.order);
    }
    if (const auto* canvas = read.find("canvas")) {
        const Reader from(*canvas, where + "/canvas");
        auto& c = out.canvas.emplace();
        from("layer", c.layer), from("order", c.order), from("scissor", c.scissor);
        c.clip = from.find("scissor") != nullptr;
    }
    const auto* components = read.find("components");
    if (!components) return out;
    if (!components->is_object()) read.wrong("components", "expected an object");
    for (const auto& [name, fields] : components->items()) {
        if (!fields.is_object()) read.wrong("components/" + name, "expected an object");
        auto& c = out.components.emplace_back(SceneComponent{name, {}});
        for (const auto& [field, v] : fields.items()) {
            const auto at = "components/" + name + "/" + field;
            auto& to = c.fields[field];
            if (v.is_boolean()) to = v.get<bool>();
            else if (v.is_number()) to = v.get<double>();
            else if (v.is_string()) to = v.get<std::string>();
            else if (v.is_array() && std::all_of(v.begin(), v.end(), [](const Json& n) { return n.is_number(); })) to = v.get<std::vector<double>>();
            else if (v.is_object() && v.contains("node") && v["node"].is_null()) to = SceneMember{};
            else if (v.is_object() && v.contains("node")) to = SceneMember{key(std::size_t(read.whole(at, v["node"], 0, UINT32_MAX)))};
            else read.wrong(at, "is no value a component can hold");
        }
    }
    return out;
}

Json materialExtras(const MaterialAsset& material) {
    const auto& m = material.data;
    const render::MaterialData plain;
    Json out = Json::object();
    if (!m.shader.empty()) out["shader"] = m.shader;
    if (m.params != plain.params) out["params"] = m.params;
    if (m.distanceField) out["distanceField"] = true;
    if (m.blend) out["blend"] = blends[std::size_t(*m.blend)];
    if (!m.depthTest) out["depthTest"] = false;
    if (m.depthWrite) out["depthWrite"] = *m.depthWrite;
    if (m.cull) out["cull"] = culls[std::size_t(*m.cull)];
    if (m.polygonOffset != plain.polygonOffset) out["polygonOffset"] = {m.polygonOffset.factor, m.polygonOffset.units};
    if (m.displacementBounds != plain.displacementBounds) out["displacementBounds"] = vec(m.displacementBounds);
    if (m.pointSize != plain.pointSize) out["pointSize"] = m.pointSize;
    // Other programs see these brought into the range glTF allows, or not at all without their texture.
    const auto& c = m.baseColor;
    if (std::max({c.r, c.g, c.b, c.a}) > 1 || std::min({c.r, c.g, c.b, c.a}) < 0) out["baseColor"] = vec(c);
    if (std::max({m.emissive.x, m.emissive.y, m.emissive.z}) > 1) out["emissive"] = vec(m.emissive);
    const auto has = [&](const char* role) { return std::any_of(material.textures.begin(), material.textures.end(), [&](const TextureSlot& t) { return !t.ofShader && t.role == role; }); };
    if (m.normalScale != 1 && !has("normal")) out["normalScale"] = m.normalScale;
    if (m.occlusionStrength != 1 && !has("occlusion")) out["occlusionStrength"] = m.occlusionStrength;
    if (m.clearcoatNormalScale != 1 && !has("clearcoatNormal")) out["clearcoatNormalScale"] = m.clearcoatNormalScale;
    if (m.alpha != render::AlphaMode::Mask && m.cutoff != plain.cutoff) out["cutoff"] = m.cutoff;
    if (m.blend) out["alpha"] = alphas[std::size_t(m.alpha)];
    if (m.cull) out["doubleSided"] = m.doubleSided;
    for (const auto& [name, u] : m.uniforms) {
        const auto& type = uniforms[std::size_t(u.type)];
        Json values = Json::array();
        for (std::size_t i = 0; i < type.words; ++i)
            values.push_back(type.kind == 'f' ? Json(std::bit_cast<float>(u.words[i])) : type.kind == 'i' ? Json(std::int32_t(u.words[i])) : Json(u.words[i]));
        out["uniforms"][name] = {{"type", type.name}, {"value", std::move(values)}};
    }
    for (const auto& slot : material.textures) {
        if (!slot.ofShader) continue;
        auto& to = out["textures"][slot.role] = {{"image", slot.image}};
        const auto binding = m.textures.find(slot.role);
        if (binding == m.textures.end()) continue;
        if (binding->second.filter) to["filter"] = filters[std::size_t(*binding->second.filter)];
        if (binding->second.wrap) to["wrap"] = wraps[std::size_t(*binding->second.wrap)];
        if (binding->second.wrapV) to["wrapV"] = wraps[std::size_t(*binding->second.wrapV)];
    }
    return out;
}

void applyMaterial(const Json& json, const std::string& where, MaterialAsset& material, const std::function<std::pair<std::uint32_t, Usage>(std::size_t)>& image) {
    auto& m = material.data;
    const Reader read(json, where);
    read("shader", m.shader), read("params", m.params), read("distanceField", m.distanceField);
    read("blend", blends, m.blend), read("depthTest", m.depthTest), read("cull", culls, m.cull);
    if (bool writes = false; read.find("depthWrite")) read("depthWrite", writes), m.depthWrite = writes;
    std::array<float, 2> offset{};
    read("polygonOffset", offset), m.polygonOffset = {offset[0], offset[1]};
    read("displacementBounds", m.displacementBounds), read("pointSize", m.pointSize), read("baseColor", m.baseColor), read("emissive", m.emissive);
    read("normalScale", m.normalScale), read("occlusionStrength", m.occlusionStrength), read("clearcoatNormalScale", m.clearcoatNormalScale);
    read("cutoff", m.cutoff), read("alpha", alphas, m.alpha), read("doubleSided", m.doubleSided);
    if (const auto* all = read.find("uniforms"))
        for (const auto& [name, u] : all->items()) {
            const auto at = "uniforms/" + name;
            const auto* type = std::find_if(std::begin(uniforms), std::end(uniforms), [&](const Uniform& t) { return u.is_object() && u.contains("type") && u["type"] == t.name; });
            if (type == std::end(uniforms) || !u.contains("value") || !u["value"].is_array() || u["value"].size() != type->words) read.wrong(at, "expected a type and its values");
            auto& to = m.uniforms[name];
            to.type = render::UniformType(type - uniforms);
            for (std::size_t i = 0; i < type->words; ++i) {
                const auto& v = u["value"][i];
                to.words[i] = type->kind == 'f' ? std::bit_cast<std::uint32_t>(read.number(at, v))
                            : std::uint32_t(read.whole(at, v, type->kind == 'i' ? INT32_MIN : 0, type->kind == 'i' ? INT32_MAX : UINT32_MAX));
            }
        }
    if (const auto* all = read.find("textures"))
        for (const auto& [name, t] : all->items()) {
            const Reader from(t, where + "/" + name);
            std::uint32_t index = 0;
            if (!from.find("image")) from.wrong("image", "is missing");
            from("image", index);
            auto& binding = m.textures[name];
            from("filter", filters, binding.filter), from("wrap", wraps, binding.wrap), from("wrapV", wraps, binding.wrapV);
            const auto [slot, usage] = image(index);
            material.textures.push_back({name, slot, usage, "rgba", true});
        }
}

Json imageExtras(const ImageAsset& image, std::optional<std::size_t> view, std::optional<std::size_t> mips) {
    const auto& t = image.texture;
    Json out{{"usage", usages[std::size_t(image.usage)]}, {"srgb", t.srgb}, {"filter", filters[std::size_t(t.filter)]}, {"wrap", wraps[std::size_t(t.wrap)]}};
    if (t.wrapV) out["wrapV"] = wraps[std::size_t(*t.wrapV)];
    if (t.mipmaps) out["mipmaps"] = *t.mipmaps;
    if (!view) return out;
    out["pixels"] = {{"view", *view}, {"format", pixels[std::size_t(t.format)]}, {"width", t.width}, {"height", t.height}, {"dimension", dimensions[std::size_t(t.dimension)]},
                     {"layers", t.layers}, {"usage", std::uint32_t(t.usage)}, {"sourceFormat", image.sourceFormat}, {"channels", image.sourceChannels}, {"bits", image.bitDepth},
                     {"alpha", image.alpha}};
    if (mips) out["pixels"]["mips"] = *mips;
    return out;
}

void applyImage(const Json& json, const std::string& where, ImageAsset& image, const std::function<std::vector<std::uint8_t>(std::size_t)>& bytes) {
    auto& t = image.texture;
    const Reader read(json, where);
    read("usage", usages, image.usage), read("srgb", t.srgb), read("filter", filters, t.filter), read("wrap", wraps, t.wrap);
    t.wrapV.reset(), t.mipmaps.reset();
    read("wrapV", wraps, t.wrapV);
    if (bool on = false; read.find("mipmaps")) read("mipmaps", on), t.mipmaps = on;
    const auto* raw = read.find("pixels");
    if (!raw) return;
    const Reader from(*raw, where + "/pixels");
    std::uint32_t view = 0, mips = 0, usage = 0;
    from("view", view), from("format", pixels, t.format), from("width", t.width), from("height", t.height), from("dimension", dimensions, t.dimension);
    from("layers", t.layers), from("usage", usage), from("sourceFormat", image.sourceFormat), from("channels", image.sourceChannels), from("bits", image.bitDepth);
    from("alpha", image.alpha);
    t.usage = render::TextureUsage(usage);
    t.pixels = bytes(view);
    if (from.find("mips")) from("mips", mips), t.mipPixels = bytes(mips);
}

Json meshExtras(const MeshExtras& mesh) {
    Json out{{"slots", mesh.slots}};
    if (mesh.layout.empty()) return out;
    auto& layout = out["layout"] = {{"vertices", mesh.vertexCount}, {"streams", Json::array()}, {"attributes", Json::array()}};
    for (std::size_t i = 0; i < mesh.layout.streams.size(); ++i) layout["streams"].push_back({{"view", mesh.views[i]}, {"stride", mesh.layout.streams[i].stride}});
    for (const auto& a : mesh.layout.attributes)
        layout["attributes"].push_back({{"name", a.name}, {"format", attributes[std::size_t(a.format)]}, {"components", a.components}, {"offset", a.offset}, {"stream", a.stream}});
    return out;
}

MeshExtras meshFrom(const Json& json, const std::string& where) {
    MeshExtras out;
    const Reader read(json, where);
    const auto* slots = read.find("slots");
    if (!slots || !slots->is_array()) read.wrong("slots", "expected an array");
    for (const auto& slot : *slots) out.slots.push_back(std::uint32_t(read.whole("slots", slot, 0, UINT32_MAX)));
    const auto* layout = read.find("layout");
    if (!layout) return out;
    const Reader from(*layout, where + "/layout");
    from("vertices", out.vertexCount);
    const auto *streams = from.find("streams"), *list = from.find("attributes");
    if (!streams || !streams->is_array() || !list || !list->is_array()) from.wrong("", "expected streams and attributes");
    for (const auto& each : *streams) {
        const Reader stream(each, where + "/layout/streams");
        std::uint32_t view = 0;
        stream("view", view), stream("stride", out.layout.streams.emplace_back().stride);
        out.views.push_back(view);
    }
    for (const auto& each : *list) {
        const Reader attribute(each, where + "/layout/attributes");
        auto& a = out.layout.attributes.emplace_back();
        std::uint32_t components = a.components;
        attribute("name", a.name), attribute("format", attributes, a.format), attribute("components", components), attribute("offset", a.offset), attribute("stream", a.stream);
        a.components = std::uint8_t(components);
    }
    return out;
}
}
