// Models to .glb: what glTF knows as every program reads it, and the rest under "extras.haniya", from
// which the engine reads the same model again.
#include "Extras.hpp"
#include <haniya/render/Half.hpp>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <numbers>
#include <set>

extern "C" int haniyaWritePng(void (*write)(void* to, void* data, int size), void* to, int width, int height, const void* rgba);

namespace haniya::importers {
namespace {
// The name a glTF element needs for the importer to give it `key` again.
Json named(std::string_view kind, const std::string& key) {
    auto name = key.starts_with(std::string(kind) + "/") ? key.substr(kind.size() + 1) : key;
    return name.starts_with('#') ? Json::object() : Json{{"name", std::move(name)}};
}
std::uint8_t display(float linear) {  // sRGB, for programs that only take 8 bits.
    const float v = std::clamp(linear, 0.f, 1.f);
    return std::uint8_t(std::lround((v <= .0031308f ? v * 12.92f : 1.055f * std::pow(v, 1 / 2.4f) - .055f) * 255));
}
std::uint8_t byte(float v) { return std::uint8_t(std::lround(std::clamp(v, 0.f, 1.f) * 255)); }

std::array<float, 4> valueOf(const render::MeshData& mesh, const render::VertexAttribute& a, std::uint32_t vertex) {
    std::array<float, 4> out{0, 0, 0, 1};
    const auto* from = mesh.vertexStreams[a.stream].data() + std::size_t(vertex) * mesh.layout.streams[a.stream].stride + a.offset;
    const auto read = [&]<class T>(T value, std::size_t i) {
        std::memcpy(&value, from + i * sizeof(T), sizeof(T));
        return value;
    };
    for (std::size_t i = 0; i < a.components; ++i) switch (a.format) {
        case render::AttributeFormat::F32: out[i] = read(0.f, i); break;
        case render::AttributeFormat::F16: out[i] = render::fromHalf(read(std::uint16_t{}, i)); break;
        case render::AttributeFormat::U8Norm: out[i] = float(read(std::uint8_t{}, i)) / 255; break;
        case render::AttributeFormat::U16: out[i] = float(read(std::uint16_t{}, i)); break;
        case render::AttributeFormat::U32: out[i] = float(read(std::uint32_t{}, i)); break;
    }
    return out;
}

class Writer {
public:
    Writer(const ModelAsset& model, std::vector<Loss>& losses) : model_(model), losses_(losses) {}

    std::vector<std::uint8_t> write() {
        doc_["asset"] = {{"version", "2.0"}, {"generator", generator}};
        for (const auto& image : model_.images) images(image);
        for (const auto& material : model_.materials) materials(material);
        nodes();
        for (std::uint32_t i = 0; i < model_.meshes.size(); ++i) if (!parts_.contains(i)) mesh({i});
        if (!used_.empty()) doc_["extensionsUsed"] = used_;
        while (bin_.size() % 4) bin_.push_back(0);
        if (bin_.size() > UINT32_MAX) fail(ErrorCode::Unsupported, "buffers/0", "a .glb holds at most 4 GiB; take the scene out in parts");
        if (!bin_.empty()) doc_["buffers"] = {{{"byteLength", bin_.size()}}};
        auto text = doc_.dump();
        while (text.size() % 4) text += ' ';
        std::vector<std::uint8_t> out;
        const auto word = [&](std::uint32_t v) { for (int i = 0; i < 4; ++i) out.push_back(std::uint8_t(v >> 8 * i)); };
        const std::uint64_t size = 12 + 8 + text.size() + (bin_.empty() ? 0 : 8 + bin_.size());
        if (size > UINT32_MAX) fail(ErrorCode::Unsupported, "buffers/0", "a .glb holds at most 4 GiB; take the scene out in parts");
        out.reserve(std::size_t(size));
        word(0x46546c67), word(2), word(std::uint32_t(size));
        word(std::uint32_t(text.size())), word(0x4e4f534a);
        out.insert(out.end(), text.begin(), text.end());
        if (bin_.empty()) return out;
        word(std::uint32_t(bin_.size())), word(0x004e4942);
        out.insert(out.end(), bin_.begin(), bin_.end());
        return out;
    }

private:
    std::size_t push(const char* list, Json value) {
        auto& to = doc_[list];
        to.push_back(std::move(value));
        return to.size() - 1;
    }
    void lose(const std::string& where, std::string what) { losses_.push_back({where, std::move(what)}); }
    Json& extension(Json& on, const char* name) {
        used_.insert(name);
        auto& out = on["extensions"][name];
        if (out.is_null()) out = Json::object();
        return out;
    }

    std::size_t view(const void* data, std::size_t size, std::uint32_t stride = 0, bool vertices = false) {
        while (bin_.size() % 4) bin_.push_back(0);
        Json out{{"buffer", 0}, {"byteOffset", bin_.size()}, {"byteLength", size}};
        if (stride) out["byteStride"] = stride;
        if (vertices) out["target"] = 34962;
        const auto* bytes = static_cast<const std::uint8_t*>(data);
        bin_.insert(bin_.end(), bytes, bytes + size);
        return push("bufferViews", std::move(out));
    }
    template<class T> std::size_t floats(const std::vector<T>& values, const char* type) {
        static_assert(sizeof(T) % 4 == 0);
        return push("accessors", {{"bufferView", view(values.data(), values.size() * sizeof(T), 0, true)}, {"componentType", 5126}, {"count", values.size()}, {"type", type}});
    }

    void images(const ImageAsset& image) {
        const auto& t = image.texture;
        const auto where = "images/" + std::to_string(doc_["images"].size());
        const bool plain = t.format == render::PixelFormat::RGBA8 && t.dimension == render::TextureDimension::Tex2D && t.mipPixels.empty() && !t.pixels.empty() && t.usage == render::TextureUsage::Sampled;
        std::optional<std::size_t> raw, mips;
        if (!plain) {
            raw = view(t.pixels.data(), t.pixels.size());
            if (!t.mipPixels.empty()) mips = view(t.mipPixels.data(), t.mipPixels.size());
            if (t.dimension != render::TextureDimension::Tex2D) lose(where, "other programs see only the first of its " + std::to_string(t.layers) + " layers");
            else if (render::traits(t.format).compressed()) lose(where, "other programs see it without its compression, as a PNG");
            else if (t.format != render::PixelFormat::RGBA8) lose(where, "other programs see it with 8 bits for each channel");
        }
        std::vector<std::uint8_t> png;
        const auto seen = plain ? std::vector<std::uint8_t>{} : eightBit(image);
        const auto write = [](void* to, void* data, int size) {
            auto& out = *static_cast<std::vector<std::uint8_t>*>(to);
            out.insert(out.end(), static_cast<std::uint8_t*>(data), static_cast<std::uint8_t*>(data) + size);
        };
        if (!haniyaWritePng(write, &png, int(t.width), int(t.height), plain ? t.pixels.data() : seen.data())) fail(ErrorCode::OutOfRange, where, "cannot be written as PNG");
        push("images", {{"bufferView", view(png.data(), png.size())}, {"mimeType", "image/png"}, {"extras", {{"haniya", imageExtras(image, raw, mips)}}}});
        constexpr int wraps[] = {10497, 33071, 33648};
        const bool nearest = t.filter == render::Filter::Nearest, blocks = t.filter != render::Filter::Linear;
        const auto sampler = push("samplers", {{"magFilter", blocks ? 9728 : 9729}, {"minFilter", nearest ? 9728 : 9987}, {"wrapS", wraps[std::size_t(t.wrap)]},
                                               {"wrapT", wraps[std::size_t(t.wrapV.value_or(t.wrap))]}});
        push("textures", {{"source", doc_["images"].size() - 1}, {"sampler", sampler}});
    }

    // The first layer as RGBA8.
    static std::vector<std::uint8_t> eightBit(const ImageAsset& image) {
        if (render::traits(image.texture.format).compressed()) {
            auto plain = uncompress(image);
            if (auto* error = std::get_if<Error>(&plain)) throw *error;
            return eightBit(std::get<ImageAsset>(plain));
        }
        const auto& t = image.texture;
        const std::size_t count = std::size_t(t.width) * t.height, texel = render::bytesPerTexel(t.format), channels = render::channels(t.format);
        std::vector<std::uint8_t> out(count * 4, 255);
        const bool half = t.format == render::PixelFormat::RGBA16F || t.format == render::PixelFormat::R16F, real = half || t.format == render::PixelFormat::RGBA32F ||
                                                                                                                 t.format == render::PixelFormat::R32F || t.format == render::PixelFormat::D32F;
        for (std::size_t i = 0; i < count && (i + 1) * texel <= t.pixels.size(); ++i) {
            const auto* from = t.pixels.data() + i * texel;
            for (std::size_t c = 0; c < channels; ++c) {
                if (!real) {
                    out[i * 4 + c] = from[c];
                    continue;
                }
                float v = 0;
                std::uint16_t h = 0;
                if (half) std::memcpy(&h, from + c * 2, 2), v = render::fromHalf(h);
                else std::memcpy(&v, from + c * 4, 4);
                out[i * 4 + c] = c < 3 && image.usage == Usage::Color ? display(v) : byte(v);
            }
            if (channels == 1) out[i * 4 + 1] = out[i * 4 + 2] = out[i * 4];
            if (channels == 2) out[i * 4 + 2] = 0;
        }
        return out;
    }

    std::optional<Json> textured(const MaterialAsset& m, std::string_view role) {
        const auto slot = std::find_if(m.textures.begin(), m.textures.end(), [&](const TextureSlot& t) { return !t.ofShader && t.role == role; });
        if (slot == m.textures.end()) return {};
        Json out{{"index", slot->image}};
        const auto uv = m.data.uv.find(*materialTexture(role));
        if (uv == m.data.uv.end()) return out;
        const auto& at = uv->second;
        if (at.set) out["texCoord"] = at.set;
        if (at.offset == render::Vec2{} && at.scale == render::Vec2{1, 1} && at.rotation == 0) return out;
        extension(out, "KHR_texture_transform") = {{"offset", {at.offset.x, at.offset.y}}, {"scale", {at.scale.x, at.scale.y}}, {"rotation", at.rotation}};
        return out;
    }

    void materials(const MaterialAsset& material) {
        const auto& m = material.data;
        auto out = named("material", material.key);
        const auto put = [&](Json& on, const char* name, std::string_view role, const char* strength = nullptr, float value = 1) {
            auto t = textured(material, role);
            if (!t) return;
            if (strength && value != 1) (*t)[strength] = value;
            on[name] = std::move(*t);
        };
        const auto unit = [](float v) { return std::clamp(v, 0.f, 1.f); };
        auto& pbr = out["pbrMetallicRoughness"];
        pbr = {{"baseColorFactor", {unit(m.baseColor.r), unit(m.baseColor.g), unit(m.baseColor.b), unit(m.baseColor.a)}}, {"metallicFactor", m.metallic}, {"roughnessFactor", m.roughness}};
        put(pbr, "baseColorTexture", "baseColor"), put(pbr, "metallicRoughnessTexture", "metallicRoughness");
        put(out, "normalTexture", "normal", "scale", m.normalScale), put(out, "occlusionTexture", "occlusion", "strength", m.occlusionStrength), put(out, "emissiveTexture", "emissive");
        const float bright = std::max({1.f, m.emissive.x, m.emissive.y, m.emissive.z});
        if (m.emissive != base::Vec3{}) out["emissiveFactor"] = {m.emissive.x / bright, m.emissive.y / bright, m.emissive.z / bright};
        if (bright > 1) extension(out, "KHR_materials_emissive_strength") = {{"emissiveStrength", bright}};
        if (m.effectiveBlend() == render::BlendMode::Mask) out["alphaMode"] = "MASK", out["alphaCutoff"] = m.cutoff;
        else if (m.isBlended()) out["alphaMode"] = "BLEND";
        if (m.effectiveCull() == render::CullMode::None) out["doubleSided"] = true;
        if (m.unlit) extension(out, "KHR_materials_unlit");
        if (m.ior != 1.5f) extension(out, "KHR_materials_ior") = {{"ior", m.ior}};
        if (m.specular != 1 || m.specularColor != base::Vec3{1, 1, 1} || m.uv.contains(render::MaterialTexture::Specular) || textured(material, "specular") || textured(material, "specularColor")) {
            auto& s = extension(out, "KHR_materials_specular");
            s = {{"specularFactor", m.specular}, {"specularColorFactor", {m.specularColor.x, m.specularColor.y, m.specularColor.z}}};
            put(s, "specularTexture", "specular"), put(s, "specularColorTexture", "specularColor");
        }
        if (m.clearcoat != 0 || m.clearcoatRoughness != 0 || textured(material, "clearcoat") || textured(material, "clearcoatRoughness") || textured(material, "clearcoatNormal")) {
            auto& c = extension(out, "KHR_materials_clearcoat");
            c = {{"clearcoatFactor", m.clearcoat}, {"clearcoatRoughnessFactor", m.clearcoatRoughness}};
            put(c, "clearcoatTexture", "clearcoat"), put(c, "clearcoatRoughnessTexture", "clearcoatRoughness"), put(c, "clearcoatNormalTexture", "clearcoatNormal", "scale", m.clearcoatNormalScale);
        }
        const auto any = [&](std::initializer_list<const char*> roles) { return std::any_of(roles.begin(), roles.end(), [&](const char* role) { return textured(material, role).has_value(); }); };
        if (m.sheenColor != base::Vec3{} || any({"sheenColor", "sheenRoughness"})) {
            auto& s = extension(out, "KHR_materials_sheen");
            s = {{"sheenColorFactor", {m.sheenColor.x, m.sheenColor.y, m.sheenColor.z}}, {"sheenRoughnessFactor", m.sheenRoughness}};
            put(s, "sheenColorTexture", "sheenColor"), put(s, "sheenRoughnessTexture", "sheenRoughness");
        }
        if (m.anisotropy != 0 || any({"anisotropy"})) {
            auto& a = extension(out, "KHR_materials_anisotropy");
            a = {{"anisotropyStrength", m.anisotropy}, {"anisotropyRotation", m.anisotropyRotation}};
            put(a, "anisotropyTexture", "anisotropy");
        }
        if (m.iridescence != 0 || any({"iridescence", "iridescenceThickness"})) {
            auto& f = extension(out, "KHR_materials_iridescence");
            f = {{"iridescenceFactor", m.iridescence}, {"iridescenceIor", m.iridescenceIor}, {"iridescenceThicknessMinimum", m.iridescenceThickness.x}, {"iridescenceThicknessMaximum", m.iridescenceThickness.y}};
            put(f, "iridescenceTexture", "iridescence"), put(f, "iridescenceThicknessTexture", "iridescenceThickness");
        }
        if (auto own = materialExtras(material); !own.empty()) out["extras"] = {{"haniya", std::move(own)}};
        push("materials", std::move(out));
        if (!m.shader.empty()) lose(material.key, "other programs do not run its shader " + m.shader + "; they show its colours, factors and standard textures");
        if (m.distanceField) lose(material.key, "other programs show the distances its texture stores instead of an outline");
        if (m.blend && *m.blend > render::BlendMode::AlphaBlend) lose(material.key, "other programs blend it as plain transparency");
        if (!m.depthTest || m.depthWrite || m.polygonOffset != render::PolygonOffset{} || m.cull == render::CullMode::Front || m.pixels != render::PixelState{})
            lose(material.key, "other programs do not know its blending, depth, stencil and culling settings");
    }

    // Accessors of the vertices for other programs, and everything about them that only the engine reads.
    Json vertices(const MeshAsset& asset, MeshExtras& own) {
        const auto& mesh = asset.data;
        Json out;
        const auto box = [&](std::size_t accessor) {
            base::Vec3 low = render::vertexPosition(mesh, 0), high = low;
            for (std::uint32_t i = 1; i < render::vertexCount(mesh); ++i) {
                const auto p = render::vertexPosition(mesh, i);
                low = {std::min(low.x, p.x), std::min(low.y, p.y), std::min(low.z, p.z)}, high = {std::max(high.x, p.x), std::max(high.y, p.y), std::max(high.z, p.z)};
            }
            doc_["accessors"][accessor]["min"] = {low.x, low.y, low.z}, doc_["accessors"][accessor]["max"] = {high.x, high.y, high.z};
        };
        if (mesh.layout.empty()) {
            box(out["POSITION"] = floats(mesh.positions, "VEC3"));
            if (!mesh.normals.empty()) out["NORMAL"] = floats(mesh.normals, "VEC3");
            if (!mesh.uvs.empty()) out["TEXCOORD_0"] = floats(mesh.uvs, "VEC2");
            if (!mesh.uvs1.empty()) out["TEXCOORD_1"] = floats(mesh.uvs1, "VEC2");
            if (!mesh.colors.empty()) out["COLOR_0"] = floats(mesh.colors, "VEC4");
            if (!mesh.tangents.empty()) out["TANGENT"] = floats(mesh.tangents, "VEC4");
            return out;
        }
        own.layout = mesh.layout;
        own.vertexCount = render::vertexCount(mesh);
        for (std::size_t i = 0; i < mesh.layout.streams.size(); ++i) {
            const auto stride = mesh.layout.streams[i].stride;
            own.views.push_back(view(mesh.vertexStreams[i].data(), mesh.vertexStreams[i].size(), stride % 4 == 0 && stride <= 252 ? stride : 0, true));
        }
        struct Known { const char *name, *also, *semantic; std::uint8_t width; };
        constexpr Known known[] = {{"position", "aPosition", "POSITION", 3}, {"normal", "aNormal", "NORMAL", 3}, {"uv", "aUv", "TEXCOORD_0", 2}, {"uv1", "aUv1", "TEXCOORD_1", 2},
                                   {"color", "aColor", "COLOR_0", 4}, {"tangent", "aTangent", "TANGENT", 4}};
        constexpr const char* types[] = {"", "SCALAR", "VEC2", "VEC3", "VEC4"};
        for (const auto& a : mesh.layout.attributes) {
            const auto* k = std::find_if(std::begin(known), std::end(known), [&](const Known& each) { return a.name == each.name || a.name == each.also; });
            const bool standard = k != std::end(known);
            const std::uint8_t width = standard ? k->width : a.components;
            const auto name = standard ? std::string(k->semantic) : "_" + a.name;
            const auto stride = mesh.layout.streams[a.stream].stride;
            if (a.format == render::AttributeFormat::F32 && a.components == width && a.offset % 4 == 0 && stride % 4 == 0 && stride <= 252) {
                out[name] = push("accessors", {{"bufferView", own.views[a.stream]}, {"byteOffset", a.offset}, {"componentType", 5126}, {"count", own.vertexCount}, {"type", types[width]}});
            } else {
                std::vector<float> values;
                values.reserve(std::size_t(own.vertexCount) * width);
                for (std::uint32_t i = 0; i < own.vertexCount; ++i) {
                    const auto v = valueOf(mesh, a, i);
                    values.insert(values.end(), v.begin(), v.begin() + width);
                }
                out[name] = push("accessors", {{"bufferView", view(values.data(), values.size() * 4, 0, true)}, {"componentType", 5126}, {"count", own.vertexCount}, {"type", types[width]}});
            }
            if (name == "POSITION") box(out[name]);
            if (!standard) lose(asset.key, "other programs do not use its vertex values " + a.name);
        }
        return out;
    }

    struct Part {
        Json primitives = Json::array(), extras;
    };
    const Part& part(std::uint32_t index) {
        const auto [it, added] = parts_.try_emplace(index);
        if (!added) return it->second;
        const auto& asset = model_.meshes[index];
        const auto& mesh = asset.data;
        MeshExtras own;
        auto attributes = vertices(asset, own);
        // glTF wants coordinates for every texture; the engine reads the first texel without them.
        for (const auto m : asset.materials)
            for (const auto& t : model_.materials[m].textures) {
                if (t.ofShader) continue;
                const auto uv = model_.materials[m].data.uv.find(*materialTexture(t.role));
                const auto* name = uv != model_.materials[m].data.uv.end() && uv->second.set ? "TEXCOORD_1" : "TEXCOORD_0";
                if (!attributes.contains(name)) attributes[name] = push("accessors", {{"componentType", 5126}, {"count", render::vertexCount(mesh)}, {"type", "VEC2"}});
            }
        const auto indices = view(mesh.indices.data(), mesh.indices.size() * 4);
        doc_["bufferViews"][indices]["target"] = 34963;
        for (const auto& range : mesh.submeshes.empty() ? std::vector<render::Submesh>{{0, std::uint32_t(mesh.indices.size()), 0}} : mesh.submeshes) {
            const auto accessor = push("accessors", {{"bufferView", indices}, {"byteOffset", std::size_t(range.first) * 4}, {"componentType", 5125}, {"count", range.count}, {"type", "SCALAR"}});
            it->second.primitives.push_back({{"attributes", attributes}, {"indices", accessor}, {"material", asset.materials[range.slot]},
                                             {"mode", mesh.topology == render::Topology::Triangles ? 4 : mesh.topology == render::Topology::Lines ? 1 : 0}});
            own.slots.push_back(range.slot);
        }
        if (mesh.submeshes.empty()) own.slots.clear();  // One for all indices.
        it->second.extras = meshExtras(own);
        return it->second;
    }
    // A glTF mesh for all parts a node shows; `parts` is how the engine tells them apart again.
    std::size_t mesh(const std::vector<std::uint32_t>& list) {
        const auto [it, added] = meshes_.try_emplace(list, doc_["meshes"].size());
        if (!added) return it->second;
        auto out = named("mesh", model_.meshes[list.front()].key);
        auto extras = Json::array();
        for (const auto index : list) {
            const auto& from = part(index);
            for (const auto& primitive : from.primitives) out["primitives"].push_back(primitive);
            extras.push_back(from.extras);
        }
        out["extras"] = {{"haniya", {{"parts", std::move(extras)}}}};
        return push("meshes", std::move(out));
    }

    void nodes() {
        const auto index = [&](const std::string& key) { return std::size_t(std::find_if(model_.nodes.begin(), model_.nodes.end(), [&](const NodeAsset& n) { return n.key == key; }) - model_.nodes.begin()); };
        std::vector<Json> all;
        Json roots = Json::array();
        bool hidden = false;
        for (std::size_t i = 0; i < model_.nodes.size(); ++i) {
            const auto& n = model_.nodes[i];
            auto out = named("node", n.key);
            const auto& a = n.local.axis;
            const auto o = n.local.origin;
            if (n.local != base::Affine{}) out["matrix"] = {a[0].x, a[0].y, a[0].z, 0, a[1].x, a[1].y, a[1].z, 0, a[2].x, a[2].y, a[2].z, 0, o.x, o.y, o.z, 1};
            if (!n.meshes.empty()) out["mesh"] = mesh(n.meshes);
            if (n.object) {
                out["extras"] = {{"haniya", objectExtras(*n.object, index)}};
                shared(out, n.key, *n.object);
                hidden = hidden || !n.object->visible;
            }
            if (n.parent < 0) roots.push_back(i);
            else all[std::size_t(n.parent)]["children"].push_back(i);
            all.push_back(std::move(out));
        }
        doc_["nodes"] = std::move(all);
        doc_["scenes"] = {{{"nodes", std::move(roots)}}};
        doc_["scene"] = 0;
        if (hidden) lose("nodes", "other programs show the hidden objects");
    }
    void shared(Json& node, const std::string& key, const ObjectData& o) {
        const ObjectData plain;
        if (o.tint != plain.tint || o.params != plain.params) lose(key, "other programs do not know its tint and parameters");
        if (!o.components.empty()) lose(key, "other programs do not know its components");
        if (o.canvas) lose(key, "other programs do not know that it is drawn on the 2D canvas");
        if (o.light) {
            const auto& l = *o.light;
            constexpr const char* kinds[] = {"directional", "point", "spot"};
            const float most = std::max({1.f, l.color.x, l.color.y, l.color.z});
            // The file counts the light that arrives, of which white gives back a pi-th; here an intensity of 1 makes it 1.
            // One that does not fade as in nature is as bright for others a quarter of the way to its end.
            const bool alike = l.kind == render::LightKind::Directional || l.natural;
            const float strength = l.intensity * std::numbers::pi_v<float> * (alike ? 1 : 9 * l.range * l.range / 256);
            if (!alike) lose(key, "its light fades in another way in other programs, which only know the way of nature");
            Json light{{"type", kinds[std::size_t(l.kind)]}, {"color", {l.color.x / most, l.color.y / most, l.color.z / most}}, {"intensity", strength * most}};
            if (l.kind != render::LightKind::Directional && l.range > 0) light["range"] = l.range;
            if (l.kind == render::LightKind::Spot) light["spot"] = {{"innerConeAngle", l.inner}, {"outerConeAngle", l.outer}};
            auto& list = extension(doc_, "KHR_lights_punctual")["lights"];
            list.push_back(std::move(light));
            extension(node, "KHR_lights_punctual") = {{"light", list.size() - 1}};
        }
        if (o.lens) {
            const auto& l = *o.lens;
            Json camera = l.orthographic ? Json{{"type", "orthographic"}, {"orthographic", {{"xmag", l.height / 2}, {"ymag", l.height / 2}, {"znear", l.nearPlane}, {"zfar", l.farPlane}}}}
                                         : Json{{"type", "perspective"}, {"perspective", {{"yfov", l.fovY}, {"znear", l.nearPlane}, {"zfar", l.farPlane}}}};
            node["camera"] = push("cameras", std::move(camera));
        }
    }

    const ModelAsset& model_;
    std::vector<Loss>& losses_;
    Json doc_ = Json::object();
    std::vector<std::uint8_t> bin_;
    std::set<std::string> used_;
    std::map<std::uint32_t, Part> parts_;
    std::map<std::vector<std::uint32_t>, std::size_t> meshes_;
};
}  // namespace

Result<std::vector<std::uint8_t>> writeGlb(const ModelAsset& model, std::vector<Loss>& losses) try {
    if (auto error = validate(model)) return *error;
    return Writer(model, losses).write();
} catch (const Error& error) {
    return error;
}
}
