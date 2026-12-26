#pragma once
// How every kind of content lies in bytes, for Codec.cpp and Archive.cpp. Little-endian.
#include <haniya/content/Bake.hpp>
#include <haniya/content/Codec.hpp>
#include <bit>
#include <cstring>
#include <type_traits>

namespace haniya::content::layout {
static_assert(std::endian::native == std::endian::little);

class Writer {
public:
    static constexpr bool reads = false, parts = false;
    std::vector<std::uint8_t> out;
    void raw(const void* data, std::size_t size) {
        const auto* at = static_cast<const std::uint8_t*>(data);
        out.insert(out.end(), at, at + size);
    }
    template<class T> void size(const T& all) {
        const std::uint64_t n = all.size();
        raw(&n, sizeof n);
    }
};

struct Damaged {};
class Reader {
public:
    static constexpr bool reads = true, parts = false;
    explicit Reader(ByteView bytes) : left(bytes) {}
    ByteView left;
    void raw(void* data, std::size_t size) {
        if (size > left.size()) throw Damaged{};
        if (size) std::memcpy(data, left.data(), size);
        left = left.subspan(size);
    }
    // Every element takes at least `each` bytes, so a damaged count never asks for more memory than the file has.
    std::size_t count(std::size_t each) {
        std::uint64_t n = 0;
        raw(&n, sizeof n);
        if (n > left.size() / each) throw Damaged{};
        return std::size_t(n);
    }
};

// The same functions describe the layout for both directions.
template<class S, class T> void flat(S& s, T& v) {
    static_assert(std::is_arithmetic_v<T> || std::is_enum_v<T>);
    s.raw(&v, sizeof v);
}
template<class S> void flat(S& s, bool& v) {
    std::uint8_t b = v;
    s.raw(&b, 1);
    if (b > 1) throw Damaged{};
    v = b != 0;
}
template<class S, class... T> void all(S& s, T&... v) { (item(s, v), ...); }
template<class S, class T> requires(std::is_arithmetic_v<T> || std::is_enum_v<T>) void item(S& s, T& v) { flat(s, v); }
template<class S> void item(S& s, std::string& v) {
    if constexpr (S::reads) v.resize(s.count(1));
    else s.size(v);
    s.raw(v.data(), v.size());
}
// Blocks of numbers without padding, copied as they are.
template<class T> inline constexpr bool block = std::is_same_v<T, std::uint8_t> || std::is_same_v<T, std::uint16_t> || std::is_same_v<T, std::uint32_t> || std::is_same_v<T, float> ||
    std::is_same_v<T, double> || std::is_same_v<T, base::Vec3> || std::is_same_v<T, render::Vec2> || std::is_same_v<T, render::Vec4> ||
    std::is_same_v<T, render::Color> || std::is_same_v<T, render::Submesh> || std::is_same_v<T, render::VertexStream>;
template<class S, class T> void item(S& s, std::vector<T>& v);
template<class S, class T> void item(S& s, std::optional<T>& v) {
    bool has = v.has_value();
    flat(s, has);
    if constexpr (S::reads) v = has ? std::optional<T>(T{}) : std::nullopt;
    if (has) item(s, *v);
}
template<class S, class K, class V, class C> void item(S& s, std::map<K, V, C>& v) {
    if constexpr (S::reads) {
        for (auto n = s.count(1); n; --n) {
            K key{};
            item(s, key);
            item(s, v[key]);
        }
    } else {
        s.size(v);
        for (auto& [key, value] : v) {
            auto name = key;
            item(s, name);
            item(s, value);
        }
    }
}
// The alternative numbered `kind`, from I on.
template<std::size_t I = 0, class S, class V> void pick(S& s, V& v, std::uint8_t kind) {
    if constexpr (I == std::variant_size_v<V>) throw Damaged{};
    else {
        if (kind != I) return pick<I + 1>(s, v, kind);
        if constexpr (S::reads) v.template emplace<I>();
        item(s, std::get<I>(v));
    }
}
template<class S, class V> void variant(S& s, V& v) {
    auto kind = std::uint8_t(v.index());
    flat(s, kind);
    pick(s, v, kind);
}
template<class S> void item(S& s, base::Vec3& v) { all(s, v.x, v.y, v.z); }
template<class S> void item(S& s, render::Vec2& v) { all(s, v.x, v.y); }
template<class S> void item(S& s, render::Color& v) { all(s, v.r, v.g, v.b, v.a); }
template<class S> void item(S& s, base::Affine& v) { all(s, v.axis[0], v.axis[1], v.axis[2], v.origin); }
template<class S> void item(S& s, render::Bounds& v) { all(s, v.low, v.high); }
template<class S> void item(S& s, std::pair<std::uint64_t, std::uint64_t>& v) { all(s, v.first, v.second); }

template<class S> void item(S& s, render::TextureData& t) {
    // `append` is a hint about a live texture and has no meaning in a file.
    all(s, t.width, t.height, t.format, t.srgb, t.filter, t.wrap, t.wrapV, t.mipmaps, t.pixels, t.mipPixels, t.dimension, t.layers, t.usage);
}
template<class S> void item(S& s, ImageAsset& a) { all(s, a.texture, a.usage, a.sourceFormat, a.sourceChannels, a.bitDepth, a.alpha, a.frameSeconds, a.frameColumns); }
template<class S> void item(S& s, TextureSlot& t) { all(s, t.role, t.image, t.usage, t.channels, t.ofShader); }
template<class S> void item(S& s, render::TextureUv& t) { all(s, t.set, t.offset, t.scale, t.rotation); }
template<class S> void item(S& s, render::UniformValue& u) {
    flat(s, u.type);
    for (auto& word : u.words) flat(s, word);
}
template<class S> void item(S& s, render::BlendPart& b) { all(s, b.src, b.dst, b.op); }
template<class S> void item(S& s, render::BlendState& b) { all(s, b.color, b.alpha); }
template<class S> void item(S& s, render::StencilState& t) { all(s, t.compare, t.reference, t.readMask, t.writeMask, t.fail, t.depthFail, t.pass); }
template<class S> void item(S& s, render::MaterialData& m) {
    all(s, m.baseColor, m.metallic, m.roughness, m.emissive, m.alpha, m.cutoff, m.doubleSided, m.unlit, m.distanceField, m.shader);
    for (auto& p : m.params) flat(s, p);
    all(s, m.normalScale, m.occlusionStrength, m.ior, m.specular, m.specularColor, m.clearcoat, m.clearcoatRoughness,
        m.clearcoatNormalScale, m.sheenColor, m.sheenRoughness, m.anisotropy, m.anisotropyRotation, m.iridescence, m.iridescenceIor,
        m.iridescenceThickness, m.uv, m.pointSize, m.lineWidth, m.blend, m.depthTest, m.depthWrite, m.cull, m.polygonOffset.factor,
        m.polygonOffset.units, m.displacementBounds, m.uniforms, m.pixels.blend, m.pixels.channels, m.pixels.depthCompare, m.pixels.stencil);
}
template<class S> void item(S& s, render::TextureBinding& b) { all(s, b.filter, b.wrap, b.wrapV); }
template<class S> void item(S& s, MaterialAsset& m) { all(s, m.key, m.name, m.data, m.data.textures, m.textures); }
template<class S> void item(S& s, render::VertexAttribute& a) { all(s, a.name, a.format, a.components, a.offset, a.stream); }
template<class S> void item(S& s, render::MeshCluster& c) { all(s, c.part, c.low, c.high); }
template<class S> void item(S& s, render::MeshLevel& l) { all(s, l.part, l.cluster, l.first, l.count, l.error); }
template<class S> void item(S& s, render::MeshSkin::Bind& b) { all(s, b.joint, b.inverse); }
template<class S> void item(S& s, render::MeshMorph& m) { all(s, m.name, m.channel, m.first, m.positions, m.normals, m.tangents); }
template<class S> void item(S& s, render::MeshData& m) {
    all(s, m.positions, m.normals, m.uvs, m.uvs1, m.colors, m.tangents, m.indices, m.submeshes, m.layout.streams, m.layout.attributes,
        m.vertexStreams, m.topology, m.vertexCount, m.clusters, m.levels, m.levelIndices, m.levelsChosen, m.skin.binds, m.skin.perVertex, m.skin.joints, m.skin.weights, m.morphs);
}
template<class S> void item(S& s, MeshAsset& m) { all(s, m.key, m.name, m.data, m.materials); }
template<class S> void item(S& s, render::Light& l) { all(s, l.kind, l.color, l.intensity, l.range, l.inner, l.outer, l.castShadows, l.natural, l.layers, l.radius); }
template<class S, class T, std::size_t N> void item(S& s, std::array<T, N>& v) { for (auto& each : v) flat(s, each); }
template<class S> void item(S& s, render::Lens& l) { all(s, l.orthographic, l.fovY, l.height, l.nearPlane, l.farPlane, l.layers, l.viewport, l.order, l.projection); }
template<class S> void item(S& s, render::Canvas& c) { all(s, c.layer, c.order, c.clip, c.scissor); }
template<class S> void item(S& s, SceneMember& m) { item(s, m.key); }
template<class S> void item(S& s, SceneValue& v) { variant(s, v); }
template<class S> void item(S& s, SceneComponent& c) { all(s, c.name, c.fields); }
template<class S> void item(S& s, ObjectData& o) {
    all(s, o.tint, o.params, o.layers, o.castShadows, o.pickable, o.visible, o.light, o.lens, o.canvas, o.components);
}
template<class S> void item(S& s, NodeAsset& n) { all(s, n.key, n.name, n.parent, n.local, n.meshes, n.mirrored, n.object, n.joint); }
template<class S> void item(S& s, ModelFacts& f) { all(s, f.units, f.scale, f.up, f.front, f.axisConversion, f.origin, f.offset, f.bounds); }
template<class S> void item(S& s, world::Transform& t) { all(s, t.position, t.rotation.x, t.rotation.y, t.rotation.z, t.rotation.w, t.scale); }
template<class S> void item(S& s, Joint& j) { all(s, j.name, j.parent, j.rest); }
template<class S> void item(S& s, Rig& r) { all(s, r.base, r.joints, r.morphs, r.morphRest); }
template<class S> void item(S& s, Track& t) { all(s, t.of, t.between, t.index, t.times, t.values); }
template<class S> void item(S& s, Clip& c) { all(s, c.name, c.seconds, c.tracks); }
template<class S> void item(S& s, ModelAsset& m) { all(s, m.nodes, m.meshes, m.materials, m.images, m.facts, m.rig, m.clips); }
template<class S> void item(S& s, ContourSet& c) { all(s, c.rings, c.closed); }
template<class S> void item(S& s, SoundAsset& a) { all(s, a.sampleRate, a.channels, a.frames, a.seconds, a.sourceFormat, a.loop, a.samples); }
template<class S> void item(S& s, DataAsset& d) { all(s, d.bytes, d.type); }
template<class S> void item(S& s, FontAsset& f) { all(s, f.bytes, f.face, f.faces, f.sourceFormat, f.family); }
template<class S> void item(S& s, SurfaceTexture& t) { all(s, t.name, t.ofShader, t.image); }
template<class S> void item(S& s, SurfaceAsset& a) { all(s, a.data, a.data.textures, a.textures); }
template<class S> void item(S& s, PlacedObject& o) {
    all(s, o.key, o.parent, o.local, o.model, o.mesh, o.materials, static_cast<ObjectData&>(o), o.location);
}
template<class S> void item(S& s, SceneAsset& a) { all(s, a.assets, a.objects, a.automatic); }
template<class S, class Tag> void item(S& s, base::Id<Tag>& v) {
    auto text = S::reads ? std::string{} : v.text();
    item(s, text);
    if constexpr (S::reads) {
        const auto id = base::Id<Tag>::decode(text);
        if (!id) throw Damaged{};
        v = *id;
    }
}
template<class S, class Tag> void item(S& s, std::optional<base::Id<Tag>>& v) {
    bool has = v.has_value();
    flat(s, has);
    if (!has) return v.reset();
    if (!v) v = base::Id<Tag>::decode("ffffffffffffffffffffffffffffffff");
    item(s, *v);
}
template<class S> void item(S& s, schema::Value& v) { variant(s, v); }
template<class S> void item(S& s, FileObject& o) { all(s, o.id, o.name, o.parent, o.flat, o.local, o.asset, o.content, o.only, o.visible, o.camera, o.light); }
template<class S> void item(S& s, MemberEdit& e) { all(s, e.field, e.base, e.edited, e.pinned); }
template<class S, class V> void item(S& s, std::map<MemberKey, V>& v) {
    const V fresh = [] { if constexpr (std::is_default_constructible_v<V>) return V{}; else return *V::decode("ffffffffffffffffffffffffffffffff"); }();
    if constexpr (S::reads) {
        for (auto n = s.count(1); n; --n) {
            MemberKey key{FileObject{}.id, {}};
            all(s, key.first, key.second);
            item(s, v.try_emplace(std::move(key), fresh).first->second);
        }
    } else {
        s.size(v);
        for (auto& [key, value] : v) {
            auto name = key;
            all(s, name.first, name.second);
            item(s, value);
        }
    }
}
template<class S> void item(S& s, SceneFile& f) { all(s, f.id, f.path, f.digest, f.objects, f.edits, f.extracted); }
template<class S> void item(S& s, Node& n) {
    all(s, n.key, n.op, n.params, n.inputs, n.lifetime, n.seed, n.location, n.rings, n.options, n.arrays, n.declaredFiles, n.memberPath,
        n.internal, n.blobs, n.onDemand);
}
template<class S> void item(S& s, render::ShaderUniform& u) { all(s, u.name, u.type); }
template<class S> void item(S& s, render::ShaderTexture& t) { all(s, t.name, t.kind); }
template<class S> void item(S& s, render::ShaderOutput& o) { all(s, o.name, o.type); }
template<class S> void item(S& s, render::ShaderSource& p) {
    all(s, p.name, p.code, p.params, p.mode, p.hooks, p.uniforms, p.textures, p.buffers, p.attributes, p.storageTextures, p.outputs, p.levels);
}
template<class S> void item(S& s, BakeJob& j) {
    all(s, j.kind, j.shader, j.uniforms, j.textures, j.picture, j.usage, j.map, j.fields, j.material, j.onMesh, j.secondUv, j.sharedUv, j.slot, j.sunDirection, j.sunColor, j.ambient);
}
template<class S> void item(S& s, Value& v) { variant(s, v); }
template<class S> void item(S& s, Packed& p) { all(s, p.node, p.fingerprint, p.made, p.chunk); }
template<class S, class T> void item(S& s, std::vector<T>& v) {
    if constexpr (block<T>) {
        static_assert(std::is_trivially_copyable_v<T>);
        // Large blocks can lie outside of the rest, so that each is read straight into its place.
        if constexpr (S::parts) {
            if (s.part(v)) return;
        }
        if constexpr (S::reads) v.resize(s.count(sizeof(T)));
        else s.size(v);
        s.raw(v.data(), v.size() * sizeof(T));
    } else {
        if constexpr (S::reads) v.resize(s.count(1));
        else s.size(v);
        for (auto& each : v) item(s, each);
    }
}

inline constexpr char magic[4] = {'H', 'N', 'Y', 'C'};
enum class Holds : std::uint32_t { Value = 1, Nodes, Archive, Bake };
}  // namespace haniya::content::layout
