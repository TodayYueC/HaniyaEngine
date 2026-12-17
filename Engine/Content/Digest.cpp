#include <haniya/content/Content.hpp>
#include <haniya/content/Geometry.hpp>
#include <haniya/base/Digest.hpp>
#include <haniya/render/Components.hpp>

namespace haniya::content {
namespace {
void vector(base::Hasher& h, const std::vector<std::uint32_t>& indices) {
    h.u64(indices.size());
    for (auto i : indices) h.u64(i);
}
void bytes(base::Hasher& h, const std::vector<std::uint8_t>& data) {
    h.u64(data.size());
    if (!data.empty()) h.text({reinterpret_cast<const char*>(data.data()), data.size()});
}
void image(base::Hasher& h, const ImageAsset& a) {
    const auto& t = a.texture;
    h.text(usageName(a.usage)).text(a.sourceFormat).u64(a.sourceChannels).u64(a.bitDepth).boolean(a.alpha);
    h.u64(t.width).u64(t.height).u64(unsigned(t.format)).boolean(t.srgb).u64(unsigned(t.filter)).u64(unsigned(t.wrap));
    bytes(h,t.pixels);
    bytes(h,t.mipPixels);
}
}

std::uint64_t digest(const ImageAsset& a) {
    base::Hasher h;
    h.text("image/1");
    image(h,a);
    return h.value();
}

std::uint64_t digest(const SoundAsset& a) {
    base::Hasher h;
    h.text("sound/1").u64(a.sampleRate).u64(a.channels).u64(a.frames).f64(a.seconds).text(a.sourceFormat);
    h.boolean(a.loop.has_value());
    if (a.loop) h.u64(a.loop->first).u64(a.loop->second);
    h.u64(a.samples.size());
    for (auto v : a.samples) h.f32(v);
    return h.value();
}

std::uint64_t digest(const ModelAsset& a) {
    base::Hasher h;
    const auto& f = a.facts;
    h.text("model/1").text(f.units).f32(f.scale).text(f.up).text(f.front).text(f.axisConversion).text(f.origin);
    hashValue(h,f.offset);
    hashValue(h,f.bounds.low);
    hashValue(h,f.bounds.high);
    h.u64(a.nodes.size());
    for (const auto& n : a.nodes) {
        h.text(n.key).text(n.name).i64(n.parent).boolean(n.mirrored);
        for (auto axis : n.local.axis) hashValue(h,axis);
        hashValue(h,n.local.origin);
        vector(h,n.meshes);
    }
    h.u64(a.meshes.size());
    for (const auto& part : a.meshes) {
        h.text(part.key).text(part.name);
        const auto& mesh = part.data;
        h.u64(mesh.positions.size());
        for (auto p : mesh.positions) hashValue(h,p);
        h.u64(mesh.normals.size());
        for (auto n : mesh.normals) hashValue(h,n);
        h.u64(mesh.uvs.size());
        for (auto uv : mesh.uvs) h.f32(uv.x).f32(uv.y);
        h.u64(mesh.colors.size());
        for (auto color : mesh.colors) hashValue(h,color);
        if (!mesh.tangents.empty()) {
            h.text("tangents/1").u64(mesh.tangents.size());
            for (auto t : mesh.tangents) h.f32(t.x).f32(t.y).f32(t.z).f32(t.w);
        }
        vector(h,mesh.indices);
        h.u64(mesh.submeshes.size());
        for (auto range : mesh.submeshes) h.u64(range.first).u64(range.count).u64(range.slot);
        vector(h,part.materials);
    }
    h.u64(a.materials.size());
    for (const auto& mat : a.materials) {
        const auto& m = mat.data;
        h.text(mat.key).text(mat.name).f32(m.metallic).f32(m.roughness).u64(unsigned(m.alpha)).f32(m.cutoff);
        hashValue(h,m.baseColor);
        hashValue(h,m.emissive);
        h.boolean(m.doubleSided).boolean(m.unlit).boolean(m.distanceField).text(m.shader);
        render::hashFour(h,m.params);
        h.u64(mat.textures.size());
        for (const auto& slot : mat.textures)
            h.text(slot.role).u64(slot.image).text(usageName(slot.usage)).text(slot.channels).u64(slot.uvSet);
    }
    h.u64(a.images.size());
    for (const auto& i : a.images) image(h,i);
    return h.value();
}

std::uint64_t digest(const ContourSet& a) {
    base::Hasher h;
    h.text("profile/1").boolean(a.closed).u64(a.rings.size());
    for (const auto& ring : a.rings) {
        h.u64(ring.size());
        for (auto p : ring) h.f32(p.x).f32(p.y);
    }
    return h.value();
}
}
