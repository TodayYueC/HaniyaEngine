#include "ContentView.hpp"
#include "Staging.hpp"
#include <haniya/render/Pixels.hpp>
#include <algorithm>
#include <cstring>

namespace haniya::extensions {
namespace {
using render::PixelFormat;
static_assert(HANIYA_PIXEL_RGBA32F == int(PixelFormat::RGBA32F) && HANIYA_PIXEL_RGBA16 == int(PixelFormat::RGBA16) && HANIYA_PIXEL_RGBA32UI == int(PixelFormat::RGBA32UI) &&
              HANIYA_PIXEL_RGBA32I == int(PixelFormat::RGBA32I) && HANIYA_PIXEL_BC1 == int(PixelFormat::BC1) && HANIYA_PIXEL_BC7 == int(PixelFormat::BC7));
static_assert(HANIYA_IMAGE_VOLUME == int(render::TextureDimension::Tex3D) && HANIYA_WRAP_MIRROR == int(render::Wrap::Mirror) &&
              HANIYA_FILTER_CRISP == int(render::Filter::Crisp) && HANIYA_POINTS == int(render::Topology::Points));

template<class T> const float* data(const std::vector<T>& values) { return values.empty() ? nullptr : reinterpret_cast<const float*>(values.data()); }

void texels(const render::TextureData& t, float* out) {
    const auto traits = render::traits(t.format);
    const auto layer = std::size_t(render::imageBytes(t.format, t.width, t.height));
    const bool gray = render::expandsR8(t);  // One channel shows as gray.
    for (std::uint32_t i = 0; i < t.layers; ++i) {
        const auto numbers = render::numbersOf(t.format, t.width, t.height, std::span(t.pixels).subspan(layer * i, layer));
        const float whole = traits.values != render::PixelValues::Unorm || traits.packed ? 1.f : traits.bytes / traits.channels == 1 ? 1 / 255.f : 1 / 65535.f;
        const auto spread = [&]<class T>(T) {
            const auto* from = numbers.data.data();
            for (std::size_t n = std::size_t(t.width) * t.height; n--; out += 4) {
                out[0] = out[1] = out[2] = 0, out[3] = 1;
                for (std::size_t c = 0; c < traits.channels; ++c, from += sizeof(T)) {
                    T v;
                    std::memcpy(&v, from, sizeof(T));
                    out[c] = float(v) * whole;
                }
                if (gray) out[1] = out[2] = out[0];
            }
        };
        using K = render::NumberKind;
        switch (numbers.kind) {
        case K::U8: spread(std::uint8_t{}); break;
        case K::I8: spread(std::int8_t{}); break;
        case K::U16: spread(std::uint16_t{}); break;
        case K::I16: spread(std::int16_t{}); break;
        case K::U32: spread(std::uint32_t{}); break;
        case K::I32: spread(std::int32_t{}); break;
        default: spread(float{}); break;
        }
    }
}
}

ContentView::ContentView(const content::Value& value) {
    if (const auto* model = std::get_if<content::ModelAsset>(&value)) {
        kind_ = HANIYA_CONTENT_MODEL;
        for (const auto& each : model->images) image(each);
        for (const auto& each : model->materials) material(each);
        for (const auto& each : model->meshes) mesh(each);
        for (const auto& each : model->nodes) node(each);
        if (!model->rig.empty() || !model->clips.empty()) rig_.emplace(*model);
    } else if (const auto* picture = std::get_if<content::ImageAsset>(&value)) {
        kind_ = HANIYA_CONTENT_IMAGE;
        image(*picture);
    } else if (const auto* wave = std::get_if<content::SoundAsset>(&value)) {
        kind_ = HANIYA_CONTENT_SOUND;
        sound_ = soundOf(*wave);
    } else if (const auto* font = std::get_if<content::FontAsset>(&value)) {
        kind_ = HANIYA_CONTENT_FONT;
        font_ = font;
    } else if (const auto* bytes = std::get_if<content::DataAsset>(&value)) {
        kind_ = HANIYA_CONTENT_DATA;
        data_ = bytes;
    } else throw Error{ErrorCode::InvalidValue, {}, "extensions take models, images, sounds, fonts and data, not " + std::string(content::valueKind(value)) + " content"};
}

void ContentView::image(const content::ImageAsset& asset) {
    const auto* own = &asset;
    if (render::traits(asset.texture.format).compressed()) {
        auto plain = importers::uncompress(asset);
        if (auto* error = std::get_if<Error>(&plain)) throw *error;
        own = &unpacked_.emplace_back(std::get<content::ImageAsset>(std::move(plain)));
    }
    const auto& t = own->texture;
    textures_.push_back(&t);
    HaniyaImageDesc d{};
    d.struct_size = sizeof(d);
    d.width = t.width, d.height = t.height;
    d.format = std::uint32_t(t.format);
    d.usage = asset.usage == content::Usage::Color ? HANIYA_IMAGE_COLOR : asset.usage == content::Usage::Data ? HANIYA_IMAGE_DATA : HANIYA_IMAGE_NORMAL;
    d.pixels = t.pixels.data();
    d.dimension = std::uint32_t(t.dimension);
    d.layers = t.layers;
    d.wrap_u = std::uint32_t(t.wrap), d.wrap_v = std::uint32_t(t.wrapV.value_or(t.wrap));
    d.filter = std::uint32_t(t.filter);
    d.mipmaps = !t.mipmaps ? HANIYA_MIPMAPS_USUAL : *t.mipmaps ? HANIYA_MIPMAPS_ALWAYS : HANIYA_MIPMAPS_NEVER;
    d.frame_seconds = asset.frameSeconds.empty() ? nullptr : asset.frameSeconds.data();
    d.frame_count = std::uint32_t(asset.frameSeconds.size());
    d.frame_columns = asset.frameColumns;
    images_.push_back(d);
}

void ContentView::material(const content::MaterialAsset& asset) {
    const auto& m = asset.data;
    HaniyaMaterialDesc d{};
    d.struct_size = sizeof(d);
    d.name = asset.name.c_str();
    const float color[] = {m.baseColor.r, m.baseColor.g, m.baseColor.b, m.baseColor.a}, light[] = {m.emissive.x, m.emissive.y, m.emissive.z};
    std::copy(std::begin(color), std::end(color), d.base_color);
    std::copy(std::begin(light), std::end(light), d.emissive);
    d.metallic = m.metallic, d.roughness = m.roughness;
    d.alpha = m.alpha == render::AlphaMode::Mask ? 1 : m.alpha == render::AlphaMode::Blend ? 2 : 0;
    d.cutoff = m.cutoff;
    d.double_sided = m.doubleSided, d.unlit = m.unlit;
    const auto image = [&](std::string_view role) {
        for (const auto& slot : asset.textures)
            if (slot.role == role && !slot.ofShader) return std::int32_t(slot.image);
        return -1;
    };
    d.base_color_image = image("baseColor"), d.normal_image = image("normal"), d.metallic_roughness_image = image("metallicRoughness");
    d.occlusion_image = image("occlusion"), d.emissive_image = image("emissive");
    materials_.push_back(d);
}

const float* ContentView::values(const render::MeshData& m, const render::VertexAttribute& a, std::size_t width) {
    auto& out = floats_.emplace_back();
    const auto count = render::vertexCount(m);
    out.reserve(count * width);
    for (std::uint32_t i = 0; i < count; ++i) {
        const auto v = render::attributeValue(m, a, i);
        out.insert(out.end(), v.begin(), v.begin() + std::ptrdiff_t(width));
    }
    return out.data();
}

HaniyaMeshDesc ContentView::positions(const render::MeshData& m, std::vector<float>& store) {
    HaniyaMeshDesc d{};
    d.struct_size = sizeof(d);
    d.topology = std::uint32_t(m.topology);
    d.vertex_count = render::vertexCount(m), d.index_count = std::uint32_t(m.indices.size());
    d.indices = m.indices.data();
    d.positions = data(m.positions);
    d.material = -1, d.node = HANIYA_LATER;
    if (!m.layout.empty()) {
        for (std::uint32_t i = 0; i < d.vertex_count; ++i) {
            const auto p = render::vertexPosition(m, i);
            store.insert(store.end(), {p.x, p.y, p.z});
        }
        d.positions = store.data();
    }
    return d;
}

void ContentView::mesh(const content::MeshAsset& asset) {
    const auto& m = asset.data;
    HaniyaMeshDesc d{};
    d.struct_size = sizeof(d);
    d.name = asset.name.c_str();
    d.topology = std::uint32_t(m.topology);
    d.vertex_count = render::vertexCount(m), d.index_count = std::uint32_t(m.indices.size());
    d.indices = m.indices.data();
    d.positions = data(m.positions), d.normals = data(m.normals), d.tangents = data(m.tangents);
    d.uvs = data(m.uvs), d.uvs1 = data(m.uvs1), d.colors = data(m.colors);
    d.node = HANIYA_LATER;
    if (!m.layout.empty()) {
        auto& named = named_.emplace_back();
        for (const auto& a : m.layout.attributes) {
            const auto is = [&](const char* name, const char* also) { return a.name == name || a.name == also; };
            if (is("position", "aPosition")) d.positions = values(m, a, 3);
            else if (is("normal", "aNormal")) d.normals = values(m, a, 3);
            else if (is("tangent", "aTangent")) d.tangents = values(m, a, 4);
            else if (is("uv", "aUv")) d.uvs = values(m, a, 2);
            else if (is("uv1", "aUv1")) d.uvs1 = values(m, a, 2);
            else if (is("color", "aColor")) d.colors = values(m, a, 4);
            else named.push_back({a.name.c_str(), a.components, values(m, a, a.components)});
        }
        d.values = named.data(), d.value_count = std::uint32_t(named.size());
    }
    const auto material = [&](std::uint32_t slot) { return slot < asset.materials.size() ? std::int32_t(asset.materials[slot]) : -1; };
    d.material = material(m.submeshes.empty() ? 0 : m.submeshes[0].slot);
    if (!m.submeshes.empty()) {
        auto& parts = parts_.emplace_back();
        for (const auto& part : m.submeshes) parts.push_back({part.first, part.count, material(part.slot)});
        d.parts = parts.data(), d.part_count = std::uint32_t(parts.size());
    }
    if (m.bends()) bends_.emplace_back(m, d);
    meshes_.push_back(d);
}

void ContentView::node(const content::NodeAsset& asset) {
    HaniyaNodeDesc d{};
    d.struct_size = sizeof(d);
    d.name = asset.name.c_str();
    d.parent = asset.parent;
    const auto& [axis, at] = asset.local;
    const float matrix[] = {axis[0].x, axis[0].y, axis[0].z, 0, axis[1].x, axis[1].y, axis[1].z, 0, axis[2].x, axis[2].y, axis[2].z, 0, at.x, at.y, at.z, 1};
    std::copy(std::begin(matrix), std::end(matrix), d.matrix);
    d.meshes = asset.meshes.data(), d.mesh_count = std::uint32_t(asset.meshes.size());
    d.bone = std::uint32_t(asset.joint + 1);
    nodes_.push_back(d);
}

HaniyaSoundDesc ContentView::soundOf(const content::SoundAsset& asset) {
    HaniyaSoundDesc out{};
    out.struct_size = sizeof(out);
    out.sample_rate = asset.sampleRate, out.channels = asset.channels, out.frames = asset.frames;
    out.samples = asset.samples.data();
    if (asset.loop) out.loop_first = asset.loop->first, out.loop_last = asset.loop->second;
    return out;
}

HaniyaContentView ContentView::get() {
    HaniyaContentView v{};
    v.struct_size = sizeof(v);
    v.kind = kind_;
    v.images = images_.data(), v.image_count = std::uint32_t(images_.size());
    v.materials = materials_.data(), v.material_count = std::uint32_t(materials_.size());
    v.meshes = meshes_.data(), v.mesh_count = std::uint32_t(meshes_.size());
    v.nodes = nodes_.data(), v.node_count = std::uint32_t(nodes_.size());
    v.sound = kind_ == HANIYA_CONTENT_SOUND ? &sound_ : nullptr;
    if (font_) v.font = font_->bytes.data(), v.font_size = font_->bytes.size(), v.font_face = font_->face;
    if (data_) v.data = data_->bytes.data(), v.data_size = data_->bytes.size(), v.data_type = data_->type.c_str();
    v.rig = rig_ ? &rig_->get() : nullptr;
    v.ctx = this;
    v.texels = [](void* ctx, std::uint32_t index, float* rgba) -> int32_t {
        const auto& textures = static_cast<ContentView*>(ctx)->textures_;
        if (index >= textures.size() || !rgba) return HANIYA_EXT_OUT_OF_RANGE;
        texels(*textures[index], rgba);
        return HANIYA_EXT_OK;
    };
    return v;
}
}
