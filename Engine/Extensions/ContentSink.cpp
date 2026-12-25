#include "RigView.hpp"
#include "Staging.hpp"
#include <haniya/render/Names.hpp>
#include <algorithm>
#include <cstring>

namespace haniya::extensions {
namespace {
using content::Usage;

[[noreturn]] void fail(ErrorCode code, std::string where, std::string what) { throw Error{code, std::move(where), std::move(what)}; }
void require(bool ok, const std::string& where, const char* what) {
    if (!ok) fail(ErrorCode::InvalidValue, where, what);
}
template<class T> const T& known(const T* desc, const char* where) {
    require(desc && desc->struct_size >= sizeof(T), where, "the description is missing or too small; set struct_size");
    return *desc;
}
Usage usageOf(std::uint32_t usage, const std::string& where) {
    require(usage <= HANIYA_IMAGE_NORMAL, where, "unknown usage");
    return usage == HANIYA_IMAGE_COLOR ? Usage::Color : usage == HANIYA_IMAGE_DATA ? Usage::Data : Usage::Normal;
}
template<class T> void copy(std::vector<T>& out, const void* data, std::size_t count) {
    if (!data) return;
    out.resize(count);
    std::memcpy(out.data(), data, count * sizeof(T));
}
}

template<class Fn> int32_t ContentSink::guard(void* ctx, std::uint32_t* index, Fn&& run) {
    auto& self = *static_cast<ContentSink*>(ctx);
    try {
        const std::uint32_t made = run(self);
        if (index) *index = made;
        return HANIYA_EXT_OK;
    } catch (const Error& error) {
        if (!self.failed_) self.failed_ = error;
        return codeOf(error.code);
    } catch (const std::bad_alloc&) {
        if (!self.failed_) self.failed_ = Error{ErrorCode::OutOfRange, self.name_, "out of memory"};
        return HANIYA_EXT_OUT_OF_RANGE;
    }
}

HaniyaContentOutput ContentSink::output() {
    HaniyaContentOutput out{};
    out.struct_size = sizeof(out);
    out.ctx = this;
    out.image = [](void* c, const HaniyaImageDesc* d, std::uint32_t* i) -> int32_t {
        return guard(c, i, [&](ContentSink& s) { return s.image(known(d, "image")); });
    };
    out.encoded_image = [](void* c, const char* name, const void* bytes, std::size_t size, std::uint32_t usage, std::uint32_t* i) -> int32_t {
        return guard(c, i, [&](ContentSink& s) { return s.encoded(name, bytes, size, usage); });
    };
    out.data = [](void* c, const char* type, const void* bytes, std::size_t size) -> int32_t {
        return guard(c, nullptr, [&](ContentSink& s) { return s.data(type, bytes, size), 0u; });
    };
    out.material = [](void* c, const HaniyaMaterialDesc* d, std::uint32_t* i) -> int32_t {
        return guard(c, i, [&](ContentSink& s) { return s.material(known(d, "material")); });
    };
    out.node = [](void* c, const HaniyaNodeDesc* d, std::uint32_t* i) -> int32_t {
        return guard(c, i, [&](ContentSink& s) { return s.node(known(d, "node")); });
    };
    out.mesh = [](void* c, const HaniyaMeshDesc* d, std::uint32_t* i) -> int32_t {
        return guard(c, i, [&](ContentSink& s) { return s.mesh(known(d, "mesh")); });
    };
    out.sound = [](void* c, const HaniyaSoundDesc* d) -> int32_t {
        return guard(c, nullptr, [&](ContentSink& s) { s.sound(known(d, "sound")); return 0u; });
    };
    out.font = [](void* c, const HaniyaFontDesc* d) -> int32_t {
        return guard(c, nullptr, [&](ContentSink& s) { s.font(known(d, "font")); return 0u; });
    };
    out.encoded_font = [](void* c, const char* name, const void* bytes, std::size_t size, std::uint32_t face) -> int32_t {
        return guard(c, nullptr, [&](ContentSink& s) {
            require(!s.font_, "font", "only one font can be handed over");
            importers::Settings settings;
            settings.face = face;
            s.font_ = std::get<content::FontAsset>(s.decoded(assets::Kind::Font, name && *name ? name : "font", bytes, size, settings));
            return 0u;
        });
    };
    out.keep = [](void* c, std::uint32_t input, std::uint32_t part, std::uint32_t index, std::uint32_t* i) -> int32_t {
        return guard(c, i, [&](ContentSink& s) {
            require(part <= HANIYA_PART_RIG, "keep", "unknown part");
            if (part == HANIYA_PART_RIG) return s.keepRig(input, {}).joints;
            return part == HANIYA_PART_IMAGE ? s.keepImage(input, index) : part == HANIYA_PART_MATERIAL ? s.keepMaterial(input, index) : s.keepMesh(input, index);
        });
    };
    out.keep_model = [](void* c, std::uint32_t input, const HaniyaNodeDesc* place, std::uint32_t* i) -> int32_t {
        return guard(c, i, [&](ContentSink& s) { return s.keepModel(input, known(place, "keep_model")); });
    };
    out.rig = [](void* c, const HaniyaRig* rig) -> int32_t {
        return guard(c, nullptr, [&](ContentSink& s) {
            require(s.model_.rig.empty() && s.model_.clips.empty(), "rig", "the model has a rig already");
            readRig(known(rig, "rig"), s.model_);
            return 0u;
        });
    };
    out.loss = [](void* c, const char* where, const char* what) -> int32_t {
        return guard(c, nullptr, [&](ContentSink& s) {
            require(what && *what, "loss", "say what was lost");
            if (s.losses_) s.losses_->push_back({where ? where : "", what});
            return 0u;
        });
    };
    return out;
}

void ContentSink::afford(double bytes) {
    used_ += bytes;
    if (auto error = limit_.check(name_, used_)) throw *error;
}

std::string ContentSink::key(std::string_view kind, const char* name, std::size_t index) {
    std::string out = std::string(kind) + "/" + (name && *name ? name : "#" + std::to_string(index));
    if (!keys_.insert(out).second) {
        out += "#" + std::to_string(index);
        keys_.insert(out);
    }
    return out;
}

std::uint32_t ContentSink::keep(content::ImageAsset image) {
    model_.images.push_back(std::move(image));
    return std::uint32_t(model_.images.size() - 1);
}

std::uint32_t ContentSink::image(const HaniyaImageDesc& d) {
    const std::string where = d.name && *d.name ? d.name : "image/#" + std::to_string(model_.images.size());
    require(d.width && d.height && d.pixels, where, "an image needs a size and pixels");
    const auto format = render::PixelFormat(d.format);
    require(d.format <= HANIYA_PIXEL_BC7 && render::traits(format).bytes && format != render::PixelFormat::D32F, where, "unknown pixel format");
    require(d.dimension <= HANIYA_IMAGE_VOLUME && d.wrap_u <= HANIYA_WRAP_MIRROR && d.wrap_v <= HANIYA_WRAP_MIRROR && d.filter <= HANIYA_FILTER_CRISP &&
                d.mipmaps <= HANIYA_MIPMAPS_NEVER, where, "unknown dimension, wrap, filter or mipmaps");
    content::ImageAsset out;
    out.usage = usageOf(d.usage, where);
    auto& t = out.texture;
    t.width = d.width;
    t.height = d.height;
    t.layers = std::max(d.layers, 1u);
    t.dimension = render::TextureDimension(d.dimension);
    t.format = format;
    t.wrap = render::Wrap(d.wrap_u);
    if (d.wrap_v != d.wrap_u) t.wrapV = render::Wrap(d.wrap_v);
    t.filter = render::traits(format).integer() ? render::Filter::Nearest : render::Filter(d.filter);
    if (d.mipmaps) t.mipmaps = d.mipmaps == HANIYA_MIPMAPS_ALWAYS;
    if (d.frame_count) out.frameSeconds.assign(d.frame_seconds, d.frame_seconds + d.frame_count);
    out.frameColumns = d.frame_columns;
    const auto traits = render::traits(format);
    out.sourceChannels = traits.channels;
    out.bitDepth = traits.compressed() ? 8u : traits.bytes * 8u / traits.channels;
    out.sourceFormat = render::nameOf(format);
    const double bytes = double(render::imageBytes(format, d.width, d.height)) * t.layers;
    afford(bytes);
    copy(t.pixels, d.pixels, std::size_t(bytes));
    t.srgb = out.usage == Usage::Color && render::supportsSrgb(t);
    if (format == render::PixelFormat::RGBA8)
        for (std::size_t i = 3; i < t.pixels.size() && !out.alpha; i += 4) out.alpha = t.pixels[i] != 255;
    return keep(std::move(out));
}

content::Value ContentSink::decoded(assets::Kind kind, const std::string& where, const void* bytes, std::size_t size, importers::Settings settings) {
    require(bytes && size, where, "no data");
    settings.limit = limit_;
    settings.limit.bytes -= std::min(settings.limit.bytes, std::size_t(used_));
    const importers::Source source{where, {static_cast<const char*>(bytes), size}, source_.file, source_.table};
    std::vector<content::Loss> losses;
    auto loaded = importers::load(*source_.table, source, kind, settings, losses);
    if (auto* error = std::get_if<Error>(&loaded)) throw *error;
    if (losses_) losses_->insert(losses_->end(), losses.begin(), losses.end());
    return std::get<content::Value>(std::move(loaded));
}

std::uint32_t ContentSink::encoded(const char* name, const void* bytes, std::size_t size, std::uint32_t usage) {
    const std::string where = name && *name ? name : "image/#" + std::to_string(model_.images.size());
    importers::Settings settings;
    settings.usage = usageOf(usage, where);
    auto image = std::get<content::ImageAsset>(decoded(assets::Kind::Image, where, bytes, size, settings));
    afford(double(image.texture.bytes()));
    return keep(std::move(image));
}

std::uint32_t ContentSink::material(const HaniyaMaterialDesc& d) {
    const auto index = model_.materials.size();
    content::MaterialAsset out;
    if (d.like) {
        require(d.like <= index, "material/#" + std::to_string(index), "is like a material that was not handed over before");
        out = model_.materials[d.like - 1];
        std::erase_if(out.textures, [](const content::TextureSlot& slot) {
            return !slot.ofShader && (slot.role == "baseColor" || slot.role == "normal" || slot.role == "metallicRoughness" || slot.role == "occlusion" || slot.role == "emissive");
        });
    }
    out.key = key("material", d.name, index);
    out.name = d.name ? d.name : "";
    require(d.alpha <= 2, out.key, "alpha is 0 (opaque), 1 (mask) or 2 (blend)");
    auto& m = out.data;
    m.baseColor = {d.base_color[0], d.base_color[1], d.base_color[2], d.base_color[3]};
    m.metallic = d.metallic;
    m.roughness = d.roughness;
    m.emissive = {d.emissive[0], d.emissive[1], d.emissive[2]};
    m.alpha = d.alpha == 1 ? render::AlphaMode::Mask : d.alpha == 2 ? render::AlphaMode::Blend : render::AlphaMode::Opaque;
    m.cutoff = d.cutoff;
    m.doubleSided = d.double_sided != 0;
    m.unlit = d.unlit != 0;
    const auto bind = [&](int32_t image, const char* role, Usage usage, const char* channels) {
        if (image < 0) return;
        require(std::size_t(image) < model_.images.size(), out.key, "names an image that was not handed over before");
        require((model_.images[std::size_t(image)].usage == Usage::Color) == (usage == Usage::Color), out.key,
                "uses an image with another usage: base colour and emissive are HANIYA_IMAGE_COLOR, the others are not");
        out.textures.push_back({role, std::uint32_t(image), model_.images[std::size_t(image)].usage, channels});
    };
    bind(d.base_color_image, "baseColor", Usage::Color, "rgba");
    bind(d.normal_image, "normal", Usage::Normal, "rgb");
    bind(d.metallic_roughness_image, "metallicRoughness", Usage::Data, "g:roughness b:metallic");
    bind(d.occlusion_image, "occlusion", Usage::Data, "r");
    bind(d.emissive_image, "emissive", Usage::Color, "rgb");
    model_.materials.push_back(std::move(out));
    return std::uint32_t(index);
}

std::uint32_t ContentSink::node(const HaniyaNodeDesc& d) {
    const auto index = model_.nodes.size();
    content::NodeAsset out;
    out.key = key("node", d.name, index);
    out.name = d.name ? d.name : "";
    require(d.parent >= -1 && d.parent < std::int32_t(index), out.key, "the parent must come first");
    out.parent = d.parent;
    const auto* m = d.matrix;
    require(m[3] == 0 && m[7] == 0 && m[11] == 0 && m[15] == 1, out.key, "the last row of the matrix must be 0 0 0 1");
    out.local = {{base::Vec3{m[0], m[1], m[2]}, {m[4], m[5], m[6]}, {m[8], m[9], m[10]}}, {m[12], m[13], m[14]}};
    out.joint = std::int32_t(d.bone) - 1;  // Checked with everything else, since the rig may still come.
    for (std::uint32_t i = 0; i < d.mesh_count; ++i) {
        require(d.meshes[i] < model_.meshes.size(), out.key, "shows a mesh that was not handed over before");
        out.meshes.push_back(d.meshes[i]);
    }
    model_.nodes.push_back(std::move(out));
    return std::uint32_t(index);
}

namespace {
// One stream with everything, since the usual arrays have no room for other values.
void addValues(render::MeshData& m, const HaniyaMeshDesc& d) {
    std::vector<std::pair<const float*, std::uint32_t>> columns;
    std::uint32_t stride = 0;
    const auto add = [&](const char* name, std::uint32_t components, const float* values) {
        if (!values) return;
        m.layout.attributes.push_back({name, render::AttributeFormat::F32, std::uint8_t(components), stride * 4, 0});
        columns.push_back({values, components});
        stride += components;
    };
    add("position", 3, d.positions);
    add("normal", 3, m.normals.empty() ? nullptr : &m.normals[0].x);
    add("tangent", 4, d.tangents), add("uv", 2, d.uvs), add("uv1", 2, d.uvs1), add("color", 4, d.colors);
    for (std::uint32_t i = 0; i < d.value_count; ++i) add(d.values[i].name, d.values[i].components, d.values[i].values);
    m.layout.streams = {{stride * 4}};
    m.vertexCount = d.vertex_count;
    auto& stream = m.vertexStreams.emplace_back(std::size_t(d.vertex_count) * stride * 4);
    auto* to = stream.data();
    for (std::size_t v = 0; v < d.vertex_count; ++v)
        for (const auto& [from, components] : columns) std::memcpy(to, from + v * components, components * 4), to += components * 4;
    m.positions.clear(), m.normals.clear(), m.tangents.clear(), m.uvs.clear(), m.uvs1.clear(), m.colors.clear();
}
}

std::uint32_t ContentSink::mesh(const HaniyaMeshDesc& d) {
    const auto index = model_.meshes.size();
    content::MeshAsset out;
    out.key = key("mesh", d.name, index);
    out.name = d.name ? d.name : "";
    require(d.positions && d.vertex_count && d.indices && d.index_count, out.key, "a mesh needs positions and indices");
    require(d.topology <= HANIYA_POINTS, out.key, "unknown topology");
    const std::size_t n = d.vertex_count;
    double more = 0;
    for (std::uint32_t i = 0; i < d.value_count; ++i) {
        const auto& v = d.values[i];
        require(v.name && v.values && v.components >= 1 && v.components <= 4, out.key, "further values need a name and 1 to 4 components");
        more += v.components * 4;
    }
    afford(double(n) * (12 + (d.normals ? 12 : 0) + (d.tangents ? 16 : 0) + (d.uvs ? 8 : 0) + (d.uvs1 ? 8 : 0) + (d.colors ? 16 : 0) + more) + double(d.index_count) * 4);
    auto& m = out.data;
    copy(m.positions, d.positions, n);
    copy(m.normals, d.normals, n);
    copy(m.tangents, d.tangents, n);
    copy(m.uvs, d.uvs, n);
    copy(m.uvs1, d.uvs1, n);
    copy(m.colors, d.colors, n);
    copy(m.indices, d.indices, d.index_count);
    m.topology = render::Topology(d.topology);
    if (m.normals.empty() && m.topology == render::Topology::Triangles)
        if (auto error = render::computeNormals(m)) fail(error->code, out.key, error->message);
    try {
        readBends(d, m);
    } catch (const Error& error) {
        fail(error.code, out.key + "/" + error.path, error.message);
    }
    if (d.value_count) addValues(m, d);
    const auto slot = [&](std::int32_t material) {
        require(material < std::int32_t(model_.materials.size()), out.key, "names a material that was not handed over before");
        const auto wanted = material < 0 ? std::uint32_t(-1) : std::uint32_t(material);  // The plain one is filled in by take().
        const auto at = std::find(out.materials.begin(), out.materials.end(), wanted);
        if (at == out.materials.end()) out.materials.push_back(wanted);
        return std::uint32_t(std::find(out.materials.begin(), out.materials.end(), wanted) - out.materials.begin());
    };
    if (!d.part_count) slot(d.material);
    for (std::uint32_t i = 0; i < d.part_count; ++i) m.submeshes.push_back({d.parts[i].first_index, d.parts[i].index_count, slot(d.parts[i].material)});
    require(d.node >= HANIYA_LATER && d.node < std::int32_t(model_.nodes.size()), out.key, "names a node that was not handed over before");
    if (d.node >= 0) model_.nodes[std::size_t(d.node)].meshes.push_back(std::uint32_t(index));
    else if (d.node != HANIYA_LATER) {
        content::NodeAsset own;
        own.key = key("node", d.name, model_.nodes.size());
        own.name = out.name;
        own.meshes = {std::uint32_t(index)};
        model_.nodes.push_back(std::move(own));
    }
    model_.meshes.push_back(std::move(out));
    return std::uint32_t(index);
}

void ContentSink::sound(const HaniyaSoundDesc& d) {
    require(!sound_, "sound", "only one sound can be handed over");
    require(d.sample_rate && d.channels && d.frames && d.samples, "sound", "a sound needs a rate, channels and samples");
    afford(double(d.frames) * d.channels * 4);
    auto& out = sound_.emplace();
    out.sampleRate = d.sample_rate;
    out.channels = d.channels;
    out.frames = d.frames;
    out.seconds = double(d.frames) / d.sample_rate;
    out.sourceFormat = "float32";
    if (d.loop_last) out.loop.emplace(d.loop_first, d.loop_last);
    copy(out.samples, d.samples, std::size_t(d.frames) * d.channels);
}

void ContentSink::data(const char* type, const void* bytes, std::size_t size) {
    require(!data_, "data", "only one piece of data can be handed over");
    require(bytes || !size, "data", "has a size and no bytes");
    afford(double(size));
    const auto* from = static_cast<const std::uint8_t*>(bytes);
    data_.emplace(content::DataAsset{{from, from + size}, type ? type : ""});
}

Result<content::Value> ContentSink::take(HaniyaContentKind kind) {
    if (failed_) return *failed_;
    if (kind == HANIYA_CONTENT_DATA) {
        if (!data_) return Error{ErrorCode::InvalidValue, name_, "handed over no data"};
        return content::Value{std::move(*data_)};
    }
    if (kind == HANIYA_CONTENT_SOUND) {
        if (!sound_) return Error{ErrorCode::InvalidValue, name_, "handed over no sound"};
        if (auto error = content::validate(*sound_)) return *error;
        return content::Value{std::move(*sound_)};
    }
    if (kind == HANIYA_CONTENT_FONT) {
        if (!font_) return Error{ErrorCode::InvalidValue, name_, "handed over no font"};
        if (auto error = content::validate(*font_)) return *error;
        return content::Value{std::move(*font_)};
    }
    if (kind == HANIYA_CONTENT_IMAGE) {
        if (model_.images.size() != 1) return Error{ErrorCode::InvalidValue, name_, "must hand over exactly one image"};
        if (auto error = content::validate(model_.images[0])) return *error;
        return content::Value{std::move(model_.images[0])};
    }
    if (model_.meshes.empty()) return Error{ErrorCode::InvalidValue, name_, "handed over no mesh"};
    std::vector<bool> shown(model_.meshes.size());
    for (const auto& node : model_.nodes)
        for (const auto mesh : node.meshes) shown[mesh] = true;
    if (const auto lost = std::find(shown.begin(), shown.end(), false); lost != shown.end())
        return Error{ErrorCode::InvalidValue, model_.meshes[std::size_t(lost - shown.begin())].key, "is shown by no node; HANIYA_LATER is for meshes that nodes name afterwards"};
    std::optional<std::uint32_t> plain;
    for (auto& mesh : model_.meshes)
        for (auto& material : mesh.materials) {
            if (material != std::uint32_t(-1)) continue;
            if (!plain) {
                plain = std::uint32_t(model_.materials.size());
                content::MaterialAsset gray;
                gray.key = key("material", "default", *plain);
                gray.name = name_;
                gray.data.baseColor = {0.8f, 0.8f, 0.8f, 1.0f};
                model_.materials.push_back(std::move(gray));
            }
            material = *plain;
        }
    for (auto& mesh : model_.meshes)
        for (auto& morph : mesh.data.morphs)
            if (morph.channel < model_.rig.morphs.size()) morph.name = model_.rig.morphs[morph.channel];
    if (auto error = content::normalize(model_)) return *error;
    return content::Value{std::move(model_)};
}
}
