#include <haniya/content/Content.hpp>
#include <haniya/content/Codec.hpp>
#include <haniya/content/Geometry.hpp>
#include <haniya/content/Graph.hpp>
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
// Every field, for parts that few assets have.
std::string encoded(Value value) {
    const auto data = encode(std::move(value));
    return {data.begin(), data.end()};
}
void image(base::Hasher& h, const ImageAsset& a) {
    const auto& t = a.texture;
    h.text(usageName(a.usage)).text(a.sourceFormat).u64(a.sourceChannels).u64(a.bitDepth).boolean(a.alpha);
    h.u64(t.width).u64(t.height).u64(unsigned(t.format)).boolean(t.srgb).u64(unsigned(t.filter)).u64(unsigned(t.wrap));
    if (t.mipmaps) h.text("mipmaps/1").boolean(*t.mipmaps);
    if (t.wrapV) h.text("wrapV/1").u64(unsigned(*t.wrapV));
    if (t.dimension != render::TextureDimension::Tex2D) h.text("layers/1").u64(unsigned(t.dimension)).u64(t.layers);
    bytes(h,t.pixels);
    bytes(h,t.mipPixels);
    if (!a.frameSeconds.empty()) {
        h.text("frames/1").u64(a.frameColumns);
        for (const float seconds : a.frameSeconds) h.f64(seconds);
    }
}
}

std::uint64_t digest(const ImageAsset& a) {
    base::Hasher h;
    h.text("image/1");
    image(h,a);
    return h.value();
}

std::uint64_t digest(const DataAsset& a) {
    return base::Hasher{}.text("data/1").text(a.type).text({reinterpret_cast<const char*>(a.bytes.data()), a.bytes.size()}).value();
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
        if (n.object) h.text("object/1").text(encoded(ModelAsset{{{"object", {}, -1, {}, {}, false, n.object}}, {}, {}, {}, {}, {}, {}}));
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
        if (!mesh.uvs1.empty()) {
            h.text("uvs1/1").u64(mesh.uvs1.size());
            for (auto uv : mesh.uvs1) h.f32(uv.x).f32(uv.y);
        }
        if (mesh.topology != render::Topology::Triangles) h.text("topology/1").u64(unsigned(mesh.topology));
        if (!mesh.layout.empty()) {
            h.text("layout/1").u64(mesh.vertexCount).u64(mesh.layout.streams.size());
            for (std::size_t i = 0; i < mesh.layout.streams.size(); ++i) h.u64(mesh.layout.streams[i].stride), bytes(h, mesh.vertexStreams[i]);
            for (const auto& each : mesh.layout.attributes) h.text(each.name).u64(unsigned(each.format)).u64(each.components).u64(each.offset).u64(each.stream);
        }
        vector(h,mesh.indices);
        h.u64(mesh.submeshes.size());
        for (auto range : mesh.submeshes) h.u64(range.first).u64(range.count).u64(range.slot);
        // Those that static models get by themselves are no part of what somebody made.
        if (mesh.levelsChosen) {
            h.text("levels/1").u64(mesh.levels.size());
            for (const auto& l : mesh.levels) h.u64(l.part).u64(l.cluster).u64(l.first).u64(l.count).f32(l.error);
            for (const auto& c : mesh.clusters) h.u64(c.part).f32(c.low.x).f32(c.low.y).f32(c.low.z).f32(c.high.x).f32(c.high.y).f32(c.high.z);
            vector(h,mesh.levelIndices);
        }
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
        if (m.normalScale != 1 || m.occlusionStrength != 1) h.text("strength/1").f32(m.normalScale).f32(m.occlusionStrength);
        if (m.pointSize != 1) h.text("pointSize/1").f32(m.pointSize);
        if (m.lineWidth != 1) h.text("lineWidth/1").f32(m.lineWidth);
        if (m.extended()) {
            h.text("extended/1").f32(m.ior).f32(m.specular).f32(m.clearcoat).f32(m.clearcoatRoughness).f32(m.clearcoatNormalScale);
            hashValue(h,m.specularColor);
            for (const auto& [which, uv] : m.uv)
                h.u64(unsigned(which)).u64(uv.set).f32(uv.offset.x).f32(uv.offset.y).f32(uv.scale.x).f32(uv.scale.y).f32(uv.rotation);
        }
        if (m.layered()) {
            h.text("layered/1").f32(m.sheenRoughness).f32(m.anisotropy).f32(m.anisotropyRotation).f32(m.iridescence).f32(m.iridescenceIor);
            hashValue(h,m.sheenColor);
            h.f32(m.iridescenceThickness.x).f32(m.iridescenceThickness.y);
        }
        if (m.blend || !m.depthTest || m.depthWrite || m.cull || m.polygonOffset != render::PolygonOffset{} || m.displacementBounds != base::Vec3{} ||
            !m.uniforms.empty() || !m.textures.empty() || m.pixels != render::PixelState{})
            h.text("state/1").text(encoded(SurfaceAsset{m, {}}));
        h.u64(mat.textures.size());
        for (const auto& slot : mat.textures) {
            const auto uv = slot.ofShader ? m.uv.end() : m.uv.find(*materialTexture(slot.role));
            h.text(slot.role).u64(slot.image).text(usageName(slot.usage)).text(slot.channels).u64(uv == m.uv.end() ? 0 : uv->second.set);
        }
    }
    h.u64(a.images.size());
    for (const auto& i : a.images) image(h,i);
    if (!a.rig.empty() || !a.clips.empty()) {
        ModelAsset moves{{}, {}, {}, {}, {}, a.rig, a.clips};
        for (const auto& part : a.meshes) {
            auto& bends = moves.meshes.emplace_back();
            bends.data.skin = part.data.skin, bends.data.morphs = part.data.morphs;
        }
        h.text("rig/1").text(encoded(moves));
        for (const auto& n : a.nodes) h.i64(n.joint);
    }
    return h.value();
}

std::uint64_t digest(const FontAsset& a) {
    return base::Hasher{}.text("font/1").u64(a.face).text({reinterpret_cast<const char*>(a.bytes.data()), a.bytes.size()}).value();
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
