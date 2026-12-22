#include "Staging.hpp"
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
    out.material = [](void* c, const HaniyaMaterialDesc* d, std::uint32_t* i) -> int32_t {
        return guard(c, i, [&](ContentSink& s) { return s.material(known(d, "material")); });
    };
    out.node = [](void* c, const HaniyaNodeDesc* d, std::uint32_t* i) -> int32_t {
        return guard(c, i, [&](ContentSink& s) { return s.node(known(d, "node")); });
    };
    out.mesh = [](void* c, const HaniyaMeshDesc* d) -> int32_t {
        return guard(c, nullptr, [&](ContentSink& s) { s.mesh(known(d, "mesh")); return 0u; });
    };
    out.sound = [](void* c, const HaniyaSoundDesc* d) -> int32_t {
        return guard(c, nullptr, [&](ContentSink& s) { s.sound(known(d, "sound")); return 0u; });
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
    require(d.format <= HANIYA_PIXEL_RGBA32F, where, "unknown pixel format");
    content::ImageAsset out;
    out.usage = usageOf(d.usage, where);
    out.sourceChannels = 4;
    auto& t = out.texture;
    t.width = d.width;
    t.height = d.height;
    t.format = d.format == HANIYA_PIXEL_RGBA8 ? render::PixelFormat::RGBA8
             : d.format == HANIYA_PIXEL_RGBA16F ? render::PixelFormat::RGBA16F : render::PixelFormat::RGBA32F;
    t.srgb = out.usage == Usage::Color && d.format == HANIYA_PIXEL_RGBA8;
    out.bitDepth = d.format == HANIYA_PIXEL_RGBA8 ? 8 : d.format == HANIYA_PIXEL_RGBA16F ? 16 : 32;
    out.sourceFormat = d.format == HANIYA_PIXEL_RGBA8 ? "rgba8" : d.format == HANIYA_PIXEL_RGBA16F ? "rgba16f" : "rgba32f";
    const std::size_t bytes = std::size_t(d.width) * d.height * (out.bitDepth / 2);
    afford(double(bytes));
    copy(t.pixels, d.pixels, bytes);
    if (d.format == HANIYA_PIXEL_RGBA8)
        for (std::size_t i = 3; i < bytes && !out.alpha; i += 4) out.alpha = t.pixels[i] != 255;
    return keep(std::move(out));
}

std::uint32_t ContentSink::encoded(const char* name, const void* bytes, std::size_t size, std::uint32_t usage) {
    const std::string where = name && *name ? name : "image/#" + std::to_string(model_.images.size());
    require(source_, where, "encoded images can only be read while importing a file");
    require(bytes && size, where, "no data");
    importers::Settings settings;
    settings.usage = usageOf(usage, where);
    settings.limit = limit_;
    settings.limit.bytes -= std::min(settings.limit.bytes, std::size_t(used_));
    const importers::Source source{where, {static_cast<const char*>(bytes), size}, source_->file, source_->table};
    std::vector<content::Loss> losses;
    auto loaded = importers::load(*source_->table, source, assets::Kind::Image, settings, losses);
    if (auto* error = std::get_if<Error>(&loaded)) throw *error;
    if (losses_) losses_->insert(losses_->end(), losses.begin(), losses.end());
    auto image = std::get<content::ImageAsset>(std::get<content::Value>(std::move(loaded)));
    afford(double(image.texture.bytes()));
    return keep(std::move(image));
}

std::uint32_t ContentSink::material(const HaniyaMaterialDesc& d) {
    const auto index = model_.materials.size();
    content::MaterialAsset out;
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
    model_.nodes.push_back(std::move(out));
    return std::uint32_t(index);
}

void ContentSink::mesh(const HaniyaMeshDesc& d) {
    const auto index = model_.meshes.size();
    content::MeshAsset out;
    out.key = key("mesh", d.name, index);
    out.name = d.name ? d.name : "";
    require(d.positions && d.vertex_count && d.indices && d.index_count, out.key, "a mesh needs positions and indices");
    require(d.topology <= HANIYA_POINTS, out.key, "unknown topology");
    const std::size_t n = d.vertex_count;
    auto& m = out.data;
    afford(double(n) * (12 + (d.normals ? 12 : 0) + (d.tangents ? 16 : 0) + (d.uvs ? 8 : 0) + (d.uvs1 ? 8 : 0) + (d.colors ? 16 : 0)) +
           double(d.index_count) * 4);
    copy(m.positions, d.positions, n);
    copy(m.normals, d.normals, n);
    copy(m.tangents, d.tangents, n);
    copy(m.uvs, d.uvs, n);
    copy(m.uvs1, d.uvs1, n);
    copy(m.colors, d.colors, n);
    copy(m.indices, d.indices, d.index_count);
    m.topology = d.topology == HANIYA_LINES ? render::Topology::Lines : d.topology == HANIYA_POINTS ? render::Topology::Points
                                                                                                  : render::Topology::Triangles;
    if (m.normals.empty() && m.topology == render::Topology::Triangles)
        if (auto error = render::computeNormals(m)) fail(error->code, out.key, error->message);
    if (d.material >= 0) {
        require(std::size_t(d.material) < model_.materials.size(), out.key, "names a material that was not handed over before");
        out.materials = {std::uint32_t(d.material)};
    } else {
        out.materials = {std::uint32_t(-1)};  // Filled in by take().
    }
    if (d.node >= 0) {
        require(std::size_t(d.node) < model_.nodes.size(), out.key, "names a node that was not handed over before");
        model_.nodes[std::size_t(d.node)].meshes.push_back(std::uint32_t(index));
    } else {
        content::NodeAsset own;
        own.key = key("node", d.name, model_.nodes.size());
        own.name = out.name;
        own.meshes = {std::uint32_t(index)};
        model_.nodes.push_back(std::move(own));
    }
    model_.meshes.push_back(std::move(out));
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
    copy(out.samples, d.samples, std::size_t(d.frames) * d.channels);
}

Result<content::Value> ContentSink::take(HaniyaContentKind kind) {
    if (failed_) return *failed_;
    if (kind == HANIYA_CONTENT_SOUND) {
        if (!sound_) return Error{ErrorCode::InvalidValue, name_, "handed over no sound"};
        if (auto error = content::validate(*sound_)) return *error;
        return content::Value{std::move(*sound_)};
    }
    if (kind == HANIYA_CONTENT_IMAGE) {
        if (model_.images.size() != 1) return Error{ErrorCode::InvalidValue, name_, "must hand over exactly one image"};
        if (auto error = content::validate(model_.images[0])) return *error;
        return content::Value{std::move(model_.images[0])};
    }
    if (model_.meshes.empty()) return Error{ErrorCode::InvalidValue, name_, "handed over no mesh"};
    std::optional<std::uint32_t> plain;
    for (auto& mesh : model_.meshes)
        if (mesh.materials[0] == std::uint32_t(-1)) {
            if (!plain) {
                plain = std::uint32_t(model_.materials.size());
                content::MaterialAsset gray;
                gray.key = key("material", "default", *plain);
                gray.name = name_;
                gray.data.baseColor = {0.8f, 0.8f, 0.8f, 1.0f};
                model_.materials.push_back(std::move(gray));
            }
            mesh.materials[0] = *plain;
        }
    if (auto error = content::normalize(model_)) return *error;
    return content::Value{std::move(model_)};
}
}
