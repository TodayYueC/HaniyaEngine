// M2-A CPU contract tests: custom VertexLayout, partial mesh/buffer updates, multi-format/dimension
// textures, generic GpuBuffer, and in-place replace(TextureHandle/MaterialHandle) without a GPU.
#include <haniya/render/Device.hpp>

#include <cmath>
#include <cstring>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

using namespace haniya::render;
using haniya::world::Transform;

#define CHECK(...) do { if (!(__VA_ARGS__)) throw std::runtime_error(std::string(#__VA_ARGS__) + " @ line " + std::to_string(__LINE__)); } while(false)

namespace {
template<class T> T value(Result<T> r) {
    if (auto* e = std::get_if<Error>(&r)) throw std::runtime_error(e->path + ": " + e->message);
    return std::get<T>(std::move(r));
}
void ok(const Status& s) {
    if (s) throw std::runtime_error(s->path + ": " + s->message);
}

struct MockDevice final : Device {
    std::uint64_t next = 1;
    std::size_t meshUploads{}, texUploads{}, bufUploads{}, meshPatches{}, bufPatches{}, destroyed{};
    std::vector<VertexPatch> lastVertPatches;
    std::vector<ByteRange> lastIdxPatches, lastBufPatches;
    bool failPatch = false;
    bool unsupportedPatch = false;

    Result<std::uint64_t> upload(const MeshData&) override { ++meshUploads; return next++; }
    Result<std::uint64_t> upload(const TextureData&) override { ++texUploads; return next++; }
    Result<std::uint64_t> upload(const BufferData&) override { ++bufUploads; return next++; }
    Result<bool> updateMesh(std::uint64_t, const MeshData&, std::span<const VertexPatch> v,
                            std::span<const ByteRange> idx) override {
        if (unsupportedPatch) return Error{ErrorCode::Unsupported, "mock", "unsupported"};
        if (failPatch) return false;
        ++meshPatches;
        lastVertPatches.assign(v.begin(), v.end());
        lastIdxPatches.assign(idx.begin(), idx.end());
        return true;
    }
    Result<bool> updateBuffer(std::uint64_t, const BufferData&, std::span<const ByteRange> r) override {
        if (unsupportedPatch) return Error{ErrorCode::Unsupported, "mock", "unsupported"};
        if (failPatch) return false;
        ++bufPatches;
        lastBufPatches.assign(r.begin(), r.end());
        return true;
    }
    void destroy(std::uint64_t) override { ++destroyed; }
};

MeshData makeCustomQuad() {
    // Stream 0: interleaved position(F32x3, 12B) + color(U8Normx4, 4B) = 16B stride.
    // Stream 1: aPhase(F16x2, 4B) + aTag(U16x2, 4B) + aMask(U32x1, 4B) = 12B stride.
    MeshData m;
    m.layout.streams = {{16}, {12}};
    m.layout.attributes = {
        {"position", AttributeFormat::F32, 3, 0, 0},
        {"color", AttributeFormat::U8Norm, 4, 12, 0},
        {"aPhase", AttributeFormat::F16, 2, 0, 1},
        {"aTag", AttributeFormat::U16, 2, 4, 1},
        {"aMask", AttributeFormat::U32, 1, 8, 1},
    };
    struct V0 { float x, y, z; std::uint8_t r, g, b, a; };
    struct V1 { std::uint16_t p0, p1, t0, t1; std::uint32_t mask; };
    const V0 s0[4] = {
        {-1, -1, 0, 255, 0, 0, 255},
        {1, -1, 0, 0, 255, 0, 255},
        {1, 1, 0, 0, 0, 255, 255},
        {-1, 1, 0, 255, 255, 255, 255},
    };
    const V1 s1[4] = {
        {0x3c00, 0, 1, 2, 10}, {0x3c00, 0, 3, 4, 20},
        {0x3c00, 0, 5, 6, 30}, {0x3c00, 0, 7, 8, 40},
    };
    m.vertexStreams.resize(2);
    m.vertexStreams[0].resize(sizeof(s0));
    std::memcpy(m.vertexStreams[0].data(), s0, sizeof(s0));
    m.vertexStreams[1].resize(sizeof(s1));
    std::memcpy(m.vertexStreams[1].data(), s1, sizeof(s1));
    m.indices = {0, 1, 2, 0, 2, 3};
    // Leave vertexCount == 0 to verify inference from stream 0.
    return m;
}

void testVertexLayoutAndPicking() {
    auto m = makeCustomQuad();
    ok(validate(m));
    CHECK(vertexCount(m) == 4);
    const auto b = bounds(m);
    CHECK(b.low.x == -1 && b.high.x == 1 && b.low.y == -1 && b.high.y == 1);

    // Rejections.
    {
        auto bad = m;
        bad.positions = {{0, 0, 0}};
        CHECK(validate(bad)->code == ErrorCode::InvalidValue);
    }
    {
        auto bad = m;
        bad.layout.streams.clear();
        CHECK(validate(bad)->code == ErrorCode::InvalidValue);
    }
    {
        auto bad = m;
        bad.layout.streams[0].stride = 0;
        CHECK(validate(bad)->code == ErrorCode::InvalidValue);
    }
    {
        auto bad = m;
        bad.layout.attributes[0].offset = 2;  // F32 misaligned
        CHECK(validate(bad)->code == ErrorCode::InvalidValue);
    }
    {
        auto bad = m;
        bad.layout.attributes[0].offset = 12;  // 12 + 12 > 16
        CHECK(validate(bad)->code == ErrorCode::OutOfRange);
    }
    {
        auto bad = m;
        bad.layout.attributes[0].name = "aOther";  // missing position
        CHECK(validate(bad)->code == ErrorCode::InvalidValue);
    }
    {
        auto bad = m;
        bad.layout.attributes[0].components = 2;  // position needs 3 or 4
        CHECK(validate(bad)->code == ErrorCode::InvalidValue);
    }
    {
        auto bad = m;
        bad.layout.attributes.push_back(bad.layout.attributes[1]);  // duplicate name
        CHECK(validate(bad)->code == ErrorCode::InvalidValue);
    }
    {
        auto bad = m;
        bad.vertexStreams[1].resize(24);  // 2 verts != 4 verts
        CHECK(validate(bad)->code == ErrorCode::InvalidValue);
    }
    {
        auto bad = m;
        const float nan = std::numeric_limits<float>::quiet_NaN();
        std::memcpy(bad.vertexStreams[0].data(), &nan, sizeof(nan));
        CHECK(validate(bad)->code == ErrorCode::InvalidValue);
    }

    // CPU picking works with custom VertexLayout.
    World w;
    ok(install(w));
    Resources res;
    auto tx = res.begin();
    const auto mh = value(tx.mesh(m, "custom"));
    const auto mat = value(tx.material({}, "std"));
    ok(tx.commit());
    auto cam = value(w.create());
    ok(w.setTransform(cam, Transform{{0, 0, 5}}));
    Lens lens; lens.orthographic = true; lens.height = 4;
    ok(w.add(cam, lens));
    auto ent = value(w.create());
    MeshInstance inst; inst.mesh = mh; inst.materials[0] = mat;
    ok(w.add(ent, inst));
    auto frame = value(extract(w, res, 1));
    CHECK(value(frame->pick(0, 0, 0, 1)).entity == ent);
}

void testPartialMeshUpdatesAndDeviceCache() {
    World w;
    ok(install(w));
    Resources res;
    auto tx = res.begin();
    const auto mh = value(tx.mesh(makeCustomQuad(), "quad"));
    const auto mat = value(tx.material({}, "std"));
    ok(tx.commit());
    auto cam = value(w.create());
    ok(w.setTransform(cam, Transform{{0, 0, 5}}));
    ok(w.add(cam, Lens{}));
    auto ent = value(w.create());
    MeshInstance inst; inst.mesh = mh; inst.materials[0] = mat;
    ok(w.add(ent, inst));

    // Rollback must not mutate bytes or version.
    const auto v1 = res.version(mh);
    {
        auto rb = res.begin();
        const float moved[3] = {5, 5, 0};
        ok(rb.updateVertices(mh, 0, std::as_bytes(std::span(moved)), 0));
        // Out of range, misaligned index, NaN rejected.
        CHECK(rb.updateVertices(mh, 60, std::as_bytes(std::span(moved)), 0)->code == ErrorCode::OutOfRange);
        CHECK(rb.updateIndices(mh, 2, std::as_bytes(std::span(moved, 1)))->code == ErrorCode::InvalidValue);
        const float nan = std::numeric_limits<float>::quiet_NaN();
        CHECK(rb.updateVertices(mh, 0, std::as_bytes(std::span(&nan, 1)), 0)->code == ErrorCode::InvalidValue);
        rb.rollback();
    }
    CHECK(res.version(mh) == v1);
    CHECK(res.meshDeltas(mh).empty());
    CHECK(vertexPosition(*res.mesh(mh), 0).x == -1.f);

    // Prepare frame 1 -> full upload.
    MockDevice dev;
    DeviceCache cache(dev);
    auto f1 = value(extract(w, res, 1));
    ok(cache.prepare(*f1));
    CHECK(dev.meshUploads == 1 && dev.meshPatches == 0);
    cache.complete(1, res);

    // Two commits before prepare -> chained deltas merge per stream!
    {
        auto t2 = res.begin();
        const float p0[3] = {-2, -1, 0};
        ok(t2.updateVertices(mh, 0, std::as_bytes(std::span(p0)), 0));
        ok(t2.commit());
    }
    {
        auto t3 = res.begin();
        const float p0b[3] = {-3, -1, 0};
        ok(t3.updateVertices(mh, 0, std::as_bytes(std::span(p0b)), 0));
        const std::uint32_t idx[3] = {0, 2, 1};
        ok(t3.updateIndices(mh, 0, std::as_bytes(std::span(idx))));
        ok(t3.commit());
    }
    auto f2 = value(extract(w, res, 2));
    ok(cache.prepare(*f2));
    CHECK(dev.meshUploads == 1 && dev.meshPatches == 1);
    CHECK(dev.lastVertPatches.size() == 1 && dev.lastVertPatches[0].stream == 0 &&
          dev.lastVertPatches[0].range.offset == 0 && dev.lastVertPatches[0].range.size == 12);
    CHECK(dev.lastIdxPatches.size() == 1 && dev.lastIdxPatches[0].offset == 0 && dev.lastIdxPatches[0].size == 12);

    // While f2 is in-flight, another update cannot patch in-place -> falls back to full upload!
    {
        auto t4 = res.begin();
        const float p1[3] = {2, -1, 0};
        ok(t4.updateVertices(mh, 16, std::as_bytes(std::span(p1)), 0));
        ok(t4.commit());
    }
    auto f3 = value(extract(w, res, 3));
    ok(cache.prepare(*f3));
    CHECK(dev.meshUploads == 2 && dev.meshPatches == 1);
    cache.complete(2, res);
    cache.complete(3, res);
    CHECK(dev.destroyed == 1);

    // Unsupported fallback triggers full upload without error.
    dev.unsupportedPatch = true;
    {
        auto t5 = res.begin();
        const float p2[3] = {2, 2, 0};
        ok(t5.updateVertices(mh, 32, std::as_bytes(std::span(p2)), 0));
        ok(t5.commit());
    }
    auto f4 = value(extract(w, res, 4));
    ok(cache.prepare(*f4));
    CHECK(dev.meshUploads == 3);
    cache.complete(4, res);
}

void testTexturesBuffersAndInPlaceReplace() {
    CHECK(bytesPerTexel(PixelFormat::R8) == 1);
    CHECK(bytesPerTexel(PixelFormat::RG8) == 2 && bytesPerTexel(PixelFormat::R16F) == 2);
    CHECK(bytesPerTexel(PixelFormat::RGBA8) == 4 && bytesPerTexel(PixelFormat::R32F) == 4 && bytesPerTexel(PixelFormat::D32F) == 4);
    CHECK(bytesPerTexel(PixelFormat::RGBA16F) == 8 && bytesPerTexel(PixelFormat::RGBA32F) == 16);

    // Valid textures across formats, dimensions, and empty RT/Storage/D32F.
    TextureData r8; r8.width = 2; r8.height = 2; r8.format = PixelFormat::R8; r8.srgb = true; r8.pixels.assign(4, 128);
    ok(validate(r8));
    TextureData f16; f16.width = 2; f16.height = 2; f16.format = PixelFormat::RGBA16F; f16.srgb = false; f16.pixels.assign(32, 0);
    ok(validate(f16));
    f16.srgb = true;
    CHECK(validate(f16)->code == ErrorCode::InvalidValue);  // float cannot be sRGB

    TextureData cube; cube.width = 4; cube.height = 4; cube.format = PixelFormat::RGBA8; cube.dimension = TextureDimension::Cube;
    cube.layers = 6; cube.pixels.assign(4 * 4 * 6 * 4, 255);
    ok(validate(cube));
    cube.layers = 5;
    CHECK(validate(cube)->code == ErrorCode::InvalidValue);
    cube.layers = 6; cube.width = 8;
    CHECK(validate(cube)->code == ErrorCode::InvalidValue);

    TextureData arr; arr.width = 2; arr.height = 2; arr.format = PixelFormat::R32F; arr.srgb = false;
    arr.dimension = TextureDimension::Tex2DArray; arr.layers = 3; arr.pixels.assign(2 * 2 * 3 * 4, 0);
    ok(validate(arr));

    TextureData rt; rt.width = 8; rt.height = 8; rt.format = PixelFormat::RGBA16F; rt.srgb = false;
    rt.usage = TextureUsage::RenderTarget | TextureUsage::Sampled;
    ok(validate(rt));  // empty pixels allowed
    CHECK(rt.bytes() == 8u * 8u * 8u);

    // sRGB support rules: RG8, non-expanded R8 (Cube/2DArray/Storage/RT), and RGBA8+Storage must reject srgb=true.
    TextureData rg; rg.width = 2; rg.height = 2; rg.format = PixelFormat::RG8; rg.pixels.assign(8, 0);
    CHECK(validate(rg)->code == ErrorCode::InvalidValue);  // default srgb=true rejected
    rg.srgb = false; ok(validate(rg));
    TextureData r8c; r8c.width = 2; r8c.height = 2; r8c.format = PixelFormat::R8;
    r8c.dimension = TextureDimension::Cube; r8c.layers = 6; r8c.pixels.assign(24, 0);
    CHECK(validate(r8c)->code == ErrorCode::InvalidValue);
    r8c.srgb = false; ok(validate(r8c));
    TextureData r8s; r8s.width = 2; r8s.height = 2; r8s.format = PixelFormat::R8; r8s.usage = TextureUsage::Storage;
    CHECK(validate(r8s)->code == ErrorCode::InvalidValue);
    r8s.srgb = false; ok(validate(r8s));
    TextureData rgbaS; rgbaS.width = 2; rgbaS.height = 2; rgbaS.format = PixelFormat::RGBA8; rgbaS.usage = TextureUsage::Storage;
    CHECK(validate(rgbaS)->code == ErrorCode::InvalidValue);
    rgbaS.srgb = false; ok(validate(rgbaS));
    CHECK(rgbaS.bytes() == 16u);

    TextureData depth; depth.width = 8; depth.height = 8; depth.format = PixelFormat::D32F; depth.srgb = false;
    depth.usage = TextureUsage::RenderTarget;
    ok(validate(depth));
    depth.usage = TextureUsage::Storage;
    CHECK(validate(depth)->code == ErrorCode::InvalidValue);
    depth.usage = TextureUsage::RenderTarget; depth.pixels.assign(8 * 8 * 4, 0);
    CHECK(validate(depth)->code == ErrorCode::InvalidValue);

    // Buffers + updateBuffer + rollback + release.
    Resources res;
    auto tx = res.begin();
    BufferData bd; bd.size = 64; bd.usage = BufferUsage::Storage | BufferUsage::TransferDst; bd.data.assign(64, 1);
    const auto bh = value(tx.buffer(bd, "ssbo"));
    ok(tx.commit());
    CHECK(res.stats().buffers == 1 && res.version(bh) == 1);
    {
        auto rb = res.begin();
        const std::uint32_t v = 42;
        ok(rb.updateBuffer(bh, 8, std::as_bytes(std::span(&v, 1))));
        CHECK(rb.updateBuffer(bh, 62, std::as_bytes(std::span(&v, 1)))->code == ErrorCode::OutOfRange);
        rb.rollback();
    }
    CHECK(res.version(bh) == 1 && res.buffer(bh)->data[8] == 1);
    {
        auto u = res.begin();
        const std::uint32_t v = 0x11223344u;
        ok(u.updateBuffer(bh, 8, std::as_bytes(std::span(&v, 1))));
        ok(u.commit());
    }
    CHECK(res.version(bh) == 2 && res.bufferDeltas(bh).size() == 1);
    CHECK(res.bufferDeltas(bh)[0].ranges[0] == (ByteRange{8, 4}));
    ok(res.release(bh));
    CHECK(res.stats().buffers == 0 && res.check(bh)->code == ErrorCode::StaleHandle);

    // In-place replace(TextureHandle) & replace(MaterialHandle) keep handles & bump versions.
    World w; ok(install(w));
    auto t0 = res.begin();
    TextureData red; red.width = 1; red.height = 1; red.pixels = {255, 0, 0, 255};
    const auto th = value(t0.texture(red, "albedo"));
    MaterialData md; md.baseTexture = th; md.baseColor = {1, 0, 0, 1};
    const auto mh = value(t0.material(md, "mat"));
    const auto meshH = value(t0.mesh(makeCustomQuad(), "q"));
    ok(t0.commit());
    auto cam = value(w.create()); ok(w.setTransform(cam, Transform{{0, 0, 5}})); ok(w.add(cam, Lens{}));
    auto ent = value(w.create()); MeshInstance mi; mi.mesh = meshH; mi.materials[0] = mh; ok(w.add(ent, mi));

    FrameExtractor ext;
    auto fa = value(ext.extract(w, res, 1));
    CHECK(fa->textureVersions.size() == 1 && fa->textureVersions[0] == 1);
    CHECK(fa->materialVersions.size() == 1 && fa->materialVersions[0] == 1);
    MockDevice dev;
    DeviceCache cache(dev);
    ok(cache.prepare(*fa));
    const auto obj1 = cache.object(th, 1);
    CHECK(obj1 != 0);

    {
        auto tr = res.begin();
        TextureData blue = red; blue.pixels = {0, 0, 255, 255};
        ok(tr.replace(th, blue));
        md.baseColor = {0, 0, 1, 1};
        ok(tr.replace(mh, md));
        ok(tr.commit());
    }
    CHECK(res.version(th) == 2 && res.version(mh) == 2);
    auto fb = value(ext.extract(w, res, 2));
    CHECK(fb->textureVersions[0] == 2 && fb->materialVersions[0] == 2);
    CHECK(fb->materials[0].second.baseColor.b == 1.f);
    ok(cache.prepare(*fb));
    CHECK(cache.object(th, 2) != 0 && cache.object(th, 2) != obj1);
    cache.complete(1, res);
    CHECK(dev.destroyed == 1);  // old texture version retired once f1 completes
    cache.complete(2, res);
}

// Several systems may change the same thing in one step, also one made in that step: the last change counts.
void testRepeatedReplace() {
    Resources res;
    const auto start = res.stats().bytes;
    TextureData dot; dot.width = 1; dot.height = 1; dot.pixels = {9, 9, 9, 255};
    for (const bool keep : {false, true}) {
        auto made = res.begin();
        const auto th = value(made.texture(dot, "dot"));
        const auto mh = value(made.material({}, "paint"));
        const auto bh = value(made.buffer({.size = 8, .usage = BufferUsage::Storage}, "numbers"));
        for (std::uint8_t i = 1; i <= 3; ++i) {
            auto next = dot; next.pixels[0] = i;
            ok(made.replace(th, next));
            MaterialData md; md.baseTexture = th; md.metallic = 0.25f * i;
            ok(made.replace(mh, md));
            CHECK(res.staged(mh)->metallic == 0.25f * i);
            const std::byte b{i};
            ok(made.updateBuffer(bh, i, {&b, 1}));
        }
        if (!keep) {
            made.rollback();
            CHECK(res.stats().bytes == start && !res.known(mh) && !res.known(th));
            continue;
        }
        ok(made.commit());
        CHECK(res.texture(th)->pixels[0] == 3 && res.material(mh)->metallic == 0.75f);
        CHECK(res.buffer(bh)->data[1] == 1 && res.buffer(bh)->data[3] == 3);
        const auto settled = res.stats().bytes;
        auto again = res.begin(), other = res.begin();
        ok(again.replace(th, dot));
        CHECK(other.replace(th, dot)->code == ErrorCode::Conflict);
        ok(again.replace(th, dot));
        again.rollback();
        CHECK(res.stats().bytes == settled && res.texture(th)->pixels[0] == 3);
        CHECK(!other.replace(mh, {}) && !other.commit() && res.material(mh)->metallic == 0);
    }
}
}  // namespace

int main() {
    try {
        testVertexLayoutAndPicking();
        testPartialMeshUpdatesAndDeviceCache();
        testTexturesBuffersAndInPlaceReplace();
        testRepeatedReplace();
        std::cout << "OpenRenderTests: all passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "FAIL: " << e.what() << "\n";
        return 1;
    }
}
