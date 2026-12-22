// M2-A Vulkan contract tests (VVL 0 errors): custom VertexLayout render + ID pick, exact-byte
// partial updateVertices / updateIndices / updateBuffer, float/multi-channel texture readback &
// sampling, Cube/2DArray/empty RT/Storage/D32F, and in-place replace(Texture/Material).
#include "GpuSupport.hpp"

#include <haniya/render/Components.hpp>
#include <haniya/renderer/Renderer.hpp>

#include <cmath>
#include <cstring>
#include <iostream>
#include <vector>

namespace r = haniya::render;
namespace rr = haniya::renderer;
using namespace gputest;

namespace {
std::uint16_t f32ToF16(float f) {
    std::uint32_t bits = 0;
    std::memcpy(&bits, &f, 4);
    const std::uint32_t sign = (bits >> 16) & 0x8000u;
    const int exp = int((bits >> 23) & 0xffu) - 127 + 15;
    const std::uint32_t mant = (bits >> 13) & 0x3ffu;
    if (exp <= 0) return static_cast<std::uint16_t>(sign);
    if (exp >= 31) return static_cast<std::uint16_t>(sign | 0x7c00u);
    return static_cast<std::uint16_t>(sign | (exp << 10) | mant);
}

r::MeshData makeCustomLayoutMesh(std::uint32_t extraQuads = 0) {
    // Stream 0: position(F32x3, 0) + color(U8Normx4, 12) = 16B stride.
    // Stream 1: aPhase(F16x2, 0) + aTag(U16x2, 4) = 8B stride.
    r::MeshData m;
    m.layout.streams = {{16}, {8}};
    m.layout.attributes = {
        {"position", r::AttributeFormat::F32, 3, 0, 0},
        {"color", r::AttributeFormat::U8Norm, 4, 12, 0},
        {"aPhase", r::AttributeFormat::F16, 2, 0, 1},
        {"aTag", r::AttributeFormat::U16, 2, 4, 1},
    };
    struct V0 { float x, y, z; std::uint8_t r, g, b, a; };
    struct V1 { std::uint16_t p0, p1, t0, t1; };
    const std::uint32_t totalVerts = 4 + extraQuads * 4;
    std::vector<V0> s0(totalVerts, {0, 0, -5, 255, 255, 255, 255});
    std::vector<V1> s1(totalVerts, {f32ToF16(0.5f), f32ToF16(1.0f), 7, 9});
    s0[0] = {-1.f, -1.f, 0.f, 255, 0, 0, 255};
    s0[1] = { 1.f, -1.f, 0.f, 255, 0, 0, 255};
    s0[2] = { 1.f,  1.f, 0.f, 255, 0, 0, 255};
    s0[3] = {-1.f,  1.f, 0.f, 255, 0, 0, 255};
    m.vertexStreams.resize(2);
    m.vertexStreams[0].resize(s0.size() * sizeof(V0));
    std::memcpy(m.vertexStreams[0].data(), s0.data(), m.vertexStreams[0].size());
    m.vertexStreams[1].resize(s1.size() * sizeof(V1));
    std::memcpy(m.vertexStreams[1].data(), s1.data(), m.vertexStreams[1].size());
    m.indices = {0, 1, 2, 0, 2, 3};
    for (std::uint32_t q = 0; q < extraQuads; ++q) {
        const std::uint32_t b = 4 + q * 4;
        m.indices.insert(m.indices.end(), {b, b + 1, b + 2, b, b + 2, b + 3});
    }
    return m;
}

void drawAndRead(Device& dev, rr::Renderer& renderer, r::DeviceCache& cache, const r::Resources& res,
                 const r::Frame& frame, TextureHandle color, TextureHandle ids,
                 std::vector<std::uint8_t>& outColor, std::vector<std::uint8_t>& outIds) {
    ok(cache.prepare(frame));
    auto list = dev.commands();
    rr::Options opt;
    opt.clear = {0, 0, 0, 1};
    value(renderer.draw(frame, list, color, opt));
    value(renderer.drawIds(frame, list, ids, opt));
    const auto ticket = value(dev.submit(std::move(list)));
    ok(dev.wait(ticket));
    cache.complete(frame.key.frame, res);
    outColor = value(dev.read(color));
    outIds = value(dev.read(ids));
}

void testCustomLayoutAndPartialUpdates(Device& dev, rr::Materials& materials) {
    r::World w;
    ok(r::install(w));
    r::Resources res;
    auto tx = res.begin();
    // 64 extra quads -> > 4 KiB mesh so partial update byte savings are huge and unmistakable.
    const auto mh = value(tx.mesh(makeCustomLayoutMesh(64), "bigCustom"));
    r::MaterialData md;
    md.unlit = true;
    const auto mat = value(tx.material(md, "unlit"));
    ok(tx.commit());

    auto cam = value(w.create());
    ok(w.setTransform(cam, {{0, 0, 5}, {}, {1, 1, 1}}));
    r::Lens lens; lens.orthographic = true; lens.height = 4;
    ok(w.add(cam, lens));
    auto ent = value(w.create());
    r::MeshInstance inst; inst.mesh = mh; inst.materials[0] = mat;
    ok(w.add(ent, inst));

    rr::GpuDevice objects(dev);
    r::DeviceCache cache(objects);
    rr::Renderer renderer(dev, objects, cache, materials);
    const std::uint32_t W = 64, H = 64;
    auto color = value(dev.createTexture({W, H, Format::RGBA8Unorm, RenderTarget | CopySource, "c"}));
    auto ids = value(dev.createTexture({W, H, Format::R32Uint, RenderTarget | CopySource, "id"}));

    r::FrameExtractor ext;
    auto f1 = value(ext.extract(w, res, 1));
    std::vector<std::uint8_t> c1, id1;
    drawAndRead(dev, renderer, cache, res, *f1, color, ids, c1, id1);
    const auto afterFull = objects.uploadedBytes();
    CHECK(afterFull > 4000);
    // Center pixel is red (255, 0, 0) and pick id is 1.
    CHECK(near(pixel(c1, W, W / 2, H / 2), {255, 0, 0, 255}));
    std::uint32_t pid = 0;
    std::memcpy(&pid, id1.data() + ((H / 2) * W + (W / 2)) * 4, 4);
    CHECK(pid == 1);

    // Partial vertex update: change color of all 4 vertices of quad 0 to green (64 bytes only!).
    {
        struct V0 { float x, y, z; std::uint8_t r, g, b, a; };
        const V0 green[4] = {
            {-1, -1, 0, 0, 255, 0, 255}, {1, -1, 0, 0, 255, 0, 255},
            { 1,  1, 0, 0, 255, 0, 255}, {-1, 1, 0, 0, 255, 0, 255},
        };
        auto t2 = res.begin();
        ok(t2.updateVertices(mh, 0, std::as_bytes(std::span(green)), 0));
        ok(t2.commit());
    }
    auto f2 = value(ext.extract(w, res, 2));
    std::vector<std::uint8_t> c2, id2;
    drawAndRead(dev, renderer, cache, res, *f2, color, ids, c2, id2);
    const auto afterVertPatch = objects.uploadedBytes();
    CHECK(afterVertPatch - afterFull == 64);  // Exact patched bytes only!
    CHECK(objects.partialUploads() == 1);
    CHECK(near(pixel(c2, W, W / 2, H / 2), {0, 255, 0, 255}));

    // Partial index update: flip winding of quad 0 so it's back-face culled (12 bytes narrow indices).
    {
        const std::uint32_t flipped[6] = {0, 2, 1, 0, 3, 2};
        auto t3 = res.begin();
        ok(t3.updateIndices(mh, 0, std::as_bytes(std::span(flipped))));
        ok(t3.commit());
    }
    auto f3 = value(ext.extract(w, res, 3));
    std::vector<std::uint8_t> c3, id3;
    drawAndRead(dev, renderer, cache, res, *f3, color, ids, c3, id3);
    CHECK(objects.uploadedBytes() - afterVertPatch == 12);  // 6 * uint16_t = 12 bytes!
    CHECK(objects.partialUploads() == 2);
    CHECK(near(pixel(c3, W, W / 2, H / 2), {0, 0, 0, 255}));

    // Partial buffer update directly via GpuDevice.
    r::BufferData bd;
    bd.size = 1024;
    bd.usage = r::BufferUsage::Storage | r::BufferUsage::TransferDst;
    bd.data.assign(1024, 0);
    const auto bObj = value(objects.upload(bd));
    const auto beforeBufPatch = objects.uploadedBytes();
    bd.data[16] = 0xAA; bd.data[17] = 0xBB; bd.data[18] = 0xCC; bd.data[19] = 0xDD;
    const r::ByteRange br{16, 4};
    CHECK(value(objects.updateBuffer(bObj, bd, std::span(&br, 1))));
    CHECK(objects.uploadedBytes() - beforeBufPatch == 4);
    objects.destroy(bObj);

    ok(dev.destroy(color));
    ok(dev.destroy(ids));
}

void testFloatTexturesDimensionsAndInPlaceReplace(Device& dev, rr::Materials& materials) {
    // 1. gpu::Device::read round-trip on RGBA16Float, RGBA32Float, R16Float, R32Float, RG8Unorm.
    auto checkReadback = [&](Format fmt, std::span<const std::byte> data) {
        auto t = value(dev.createTexture({2, 2, fmt, Sampled | CopySource | CopyDestination, "rb"}));
        auto tk = value(dev.upload(t, data));
        ok(dev.wait(tk));
        auto got = value(dev.read(t));
        CHECK(got.size() == data.size() && std::memcmp(got.data(), data.data(), data.size()) == 0);
        ok(dev.destroy(t));
    };
    const std::uint8_t rg[8] = {10, 20, 30, 40, 50, 60, 70, 80};
    checkReadback(Format::RG8Unorm, std::as_bytes(std::span(rg)));
    const std::uint16_t r16[4] = {f32ToF16(0.25f), f32ToF16(0.5f), f32ToF16(0.75f), f32ToF16(1.0f)};
    checkReadback(Format::R16Float, std::as_bytes(std::span(r16)));
    const float r32[4] = {0.125f, 0.5f, 1.5f, 2.5f};
    checkReadback(Format::R32Float, std::as_bytes(std::span(r32)));
    const std::uint16_t rgba16[16] = {
        f32ToF16(1), f32ToF16(0), f32ToF16(0), f32ToF16(1),
        f32ToF16(0), f32ToF16(1), f32ToF16(0), f32ToF16(1),
        f32ToF16(0), f32ToF16(0), f32ToF16(1), f32ToF16(1),
        f32ToF16(1), f32ToF16(1), f32ToF16(1), f32ToF16(1),
    };
    checkReadback(Format::RGBA16Float, std::as_bytes(std::span(rgba16)));
    const float rgba32[16] = {1, 0, 0, 1,  0, 1, 0, 1,  0, 0, 1, 1,  1, 1, 1, 1};
    checkReadback(Format::RGBA32Float, std::as_bytes(std::span(rgba32)));

    // 2. Sample an RGBA16F texture in Renderer::draw + in-place replace(TextureHandle/MaterialHandle).
    r::World w; ok(r::install(w));
    r::Resources res;
    r::MeshData quad;
    quad.positions = {{-1, -1, 0}, {1, -1, 0}, {1, 1, 0}, {-1, 1, 0}};
    quad.uvs = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
    quad.indices = {0, 1, 2, 0, 2, 3};

    r::TextureData tex16;
    tex16.width = 2; tex16.height = 2; tex16.format = r::PixelFormat::RGBA16F; tex16.srgb = false;
    tex16.filter = r::Filter::Nearest;
    const std::uint16_t cyan16[16] = {
        f32ToF16(0), f32ToF16(1), f32ToF16(1), f32ToF16(1), f32ToF16(0), f32ToF16(1), f32ToF16(1), f32ToF16(1),
        f32ToF16(0), f32ToF16(1), f32ToF16(1), f32ToF16(1), f32ToF16(0), f32ToF16(1), f32ToF16(1), f32ToF16(1),
    };
    tex16.pixels.resize(sizeof(cyan16));
    std::memcpy(tex16.pixels.data(), cyan16, sizeof(cyan16));

    auto tx = res.begin();
    const auto mh = value(tx.mesh(quad, "q"));
    const auto th = value(tx.texture(tex16, "hdr"));
    r::MaterialData md; md.unlit = true; md.baseTexture = th;
    const auto mat = value(tx.material(md, "m"));
    ok(tx.commit());

    auto cam = value(w.create()); ok(w.setTransform(cam, {{0, 0, 5}, {}, {1, 1, 1}}));
    r::Lens lens; lens.orthographic = true; lens.height = 4; ok(w.add(cam, lens));
    auto ent = value(w.create()); r::MeshInstance mi; mi.mesh = mh; mi.materials[0] = mat; ok(w.add(ent, mi));

    rr::GpuDevice objects(dev);
    r::DeviceCache cache(objects);
    rr::Renderer renderer(dev, objects, cache, materials);
    auto color = value(dev.createTexture({32, 32, Format::RGBA8Unorm, RenderTarget | CopySource, "c"}));
    auto ids = value(dev.createTexture({32, 32, Format::R32Uint, RenderTarget | CopySource, "id"}));

    r::FrameExtractor ext;
    auto f1 = value(ext.extract(w, res, 1));
    std::vector<std::uint8_t> c1, id1;
    drawAndRead(dev, renderer, cache, res, *f1, color, ids, c1, id1);
    CHECK(near(pixel(c1, 32, 16, 16), {0, 255, 255, 255}));

    // Replace texture in place with R32F (red = 1.0 -> (255, 0, 0) when sampled as RGBA).
    r::TextureData texR32;
    texR32.width = 2; texR32.height = 2; texR32.format = r::PixelFormat::R32F; texR32.srgb = false;
    texR32.filter = r::Filter::Nearest;
    const float ones[4] = {1.f, 1.f, 1.f, 1.f};
    texR32.pixels.resize(sizeof(ones));
    std::memcpy(texR32.pixels.data(), ones, sizeof(ones));
    {
        auto tr = res.begin();
        ok(tr.replace(th, texR32));
        ok(tr.commit());
    }
    auto f2 = value(ext.extract(w, res, 2));
    std::vector<std::uint8_t> c2, id2;
    drawAndRead(dev, renderer, cache, res, *f2, color, ids, c2, id2);
    CHECK(near(pixel(c2, 32, 16, 16), {255, 0, 0, 255}));

    // 3. Upload & destroy Cube (6 layers), Tex2DArray (3 layers), empty RT, empty Storage, empty D32F.
    r::TextureData cube; cube.width = 4; cube.height = 4; cube.dimension = r::TextureDimension::Cube;
    cube.layers = 6; cube.pixels.assign(4 * 4 * 6 * 4, 200);
    const auto cubeObj = value(objects.upload(cube));
    r::TextureData arr; arr.width = 4; arr.height = 4; arr.dimension = r::TextureDimension::Tex2DArray;
    arr.layers = 3; arr.pixels.assign(4 * 4 * 3 * 4, 150);
    const auto arrObj = value(objects.upload(arr));
    r::TextureData rt; rt.width = 8; rt.height = 8; rt.format = r::PixelFormat::RGBA16F; rt.srgb = false;
    rt.usage = r::TextureUsage::RenderTarget | r::TextureUsage::Sampled;
    const auto rtObj = value(objects.upload(rt));
    r::TextureData st; st.width = 8; st.height = 8; st.format = r::PixelFormat::RGBA8; st.srgb = false;
    st.usage = r::TextureUsage::Storage | r::TextureUsage::Sampled;
    const auto stObj = value(objects.upload(st));
    // Linear RGBA8 + Storage with initial pixels must upload cleanly with VVL (mips == 1).
    r::TextureData stPix; stPix.width = 4; stPix.height = 4; stPix.format = r::PixelFormat::RGBA8;
    stPix.srgb = false; stPix.filter = r::Filter::Linear;
    stPix.usage = r::TextureUsage::Storage | r::TextureUsage::Sampled;
    stPix.pixels.assign(4 * 4 * 4, 128);
    const auto stPixObj = value(objects.upload(stPix));
    r::TextureData dp; dp.width = 8; dp.height = 8; dp.format = r::PixelFormat::D32F; dp.srgb = false;
    dp.usage = r::TextureUsage::RenderTarget;
    const auto dpObj = value(objects.upload(dp));

    // Cube / Tex2DArray textures must be rejected when bound to 2D material texture slots.
    for (const auto& non2d : {cube, arr}) {
        auto tb = res.begin();
        const auto hNon2d = value(tb.texture(non2d, "non2d"));
        r::MaterialData badMat; badMat.unlit = true; badMat.baseTexture = hNon2d;
        const auto badMh = value(tb.material(badMat, "bad_non2d"));
        ok(tb.commit());
        r::World bw; ok(r::install(bw));
        auto bc = value(bw.create()); ok(bw.setTransform(bc, {{0, 0, 5}, {}, {1, 1, 1}})); ok(bw.add(bc, lens));
        auto be = value(bw.create()); r::MeshInstance bmi; bmi.mesh = mh; bmi.materials[0] = badMh; ok(bw.add(be, bmi));
        auto bf = value(ext.extract(bw, res, 10));
        ok(cache.prepare(*bf));
        auto blist = dev.commands();
        auto bres = renderer.draw(*bf, blist, color);
        CHECK(std::holds_alternative<Error>(bres) && std::get<Error>(bres).code == ErrorCode::InvalidValue);
        cache.complete(bf->key.frame, res);
        ok(res.release(badMh));
        ok(res.release(hNon2d));
    }

    // Colored legacy SoA mesh with omitted normals: updateVertices must fall back to full upload and preserve smooth normal (+X).
    ok(materials.compile(rr::ShaderSource{"check_nrm_x",
        "float4 shade(Surface s) { return float4((s.normal.x > 0.99 && abs(s.normal.z) < 0.05) ? 1.0 : 0.0, s.normal.z > 0.2 ? 1.0 : 0.0, 0.0, 1.0); }\n", {}}));
    r::MeshData yz;
    yz.positions = {{0, -2, -2}, {0, 2, -2}, {0, 0, 2}};  // CCW from +X -> normal = (+1, 0, 0)
    yz.colors = {{1, 1, 1, 1}, {1, 1, 1, 1}, {1, 1, 1, 1}};
    yz.indices = {0, 1, 2};
    auto tN = res.begin();
    const auto yzH = value(tN.mesh(yz, "yz_nrm"));
    r::MaterialData nMat; nMat.shader = "check_nrm_x";
    const auto nMatH = value(tN.material(nMat, "nrm_mat"));
    ok(tN.commit());
    r::World nw; ok(r::install(nw));
    auto nc = value(nw.create());
    const float qy = std::sin(3.14159265f * 0.25f);
    ok(nw.setTransform(nc, {{5, 0, 0}, {0, qy, 0, qy}, {1, 1, 1}}));  // +90 deg around Y -> looks along -X
    ok(nw.add(nc, lens));
    auto ne = value(nw.create()); r::MeshInstance nmi; nmi.mesh = yzH; nmi.materials[0] = nMatH; ok(nw.add(ne, nmi));
    auto nf1 = value(ext.extract(nw, res, 20));
    std::vector<std::uint8_t> nc1, nid1;
    drawAndRead(dev, renderer, cache, res, *nf1, color, ids, nc1, nid1);
    CHECK(near(pixel(nc1, 32, 16, 16), {255, 0, 0, 255}));
    const auto partialsBefore = objects.partialUploads();
    {
        auto tu = res.begin();
        const float p0[3] = {0.0f, -2.0f, -1.99f};
        ok(tu.updateVertices(yzH, 0, std::as_bytes(std::span(p0)), 0));
        ok(tu.commit());
    }
    auto nf2 = value(ext.extract(nw, res, 21));
    std::vector<std::uint8_t> nc2, nid2;
    drawAndRead(dev, renderer, cache, res, *nf2, color, ids, nc2, nid2);
    CHECK(near(pixel(nc2, 32, 16, 16), {255, 0, 0, 255}));
    CHECK(objects.partialUploads() == partialsBefore);

    ok(dev.waitIdle());
    for (auto o : {cubeObj, arrObj, rtObj, stObj, stPixObj, dpObj}) objects.destroy(o);
    ok(dev.destroy(color));
    ok(dev.destroy(ids));
}
}  // namespace

void testMaterialFeatures(Device& dev, rr::Materials& materials);

int main(int argc, char** argv) try {
    const bool requireValidation = argc == 2 && std::string(argv[1]) == "--require-validation";
    CHECK(argc == 1 || requireValidation);
    auto created = Instance::create(testInstance());
    if (auto* error = std::get_if<Error>(&created); error && error->code == ErrorCode::GpuUnavailable) {
        std::cout << "SKIP: " << describe(*error) << '\n';
        return 77;
    }
    auto instance = value(std::move(created));
    int tested = 0;
    for (const auto& adapter : instance->adapters()) {
        if (!adapter.usable()) continue;
        CHECK(!requireValidation || instance->validating());
        std::cout << "adapter " << adapter.index << ": " << adapter.name << '\n';
        auto compiler = value(ShaderCompiler::create());
        auto materials = value(rr::Materials::create(*compiler));
        {
            auto device = value(instance->createDevice(adapter.index));
            testCustomLayoutAndPartialUpdates(*device, *materials);
            testFloatTexturesDimensionsAndInPlaceReplace(*device, *materials);
            testMaterialFeatures(*device, *materials);
        }
        ++tested;
    }
    if (!tested) {
        std::cout << "SKIP: no usable Vulkan adapter\n";
        return 77;
    }
    requireClean(*instance);
    std::cout << "OpenRendererTests: " << tested << " adapter(s) passed\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr << "FAIL: " << e.what() << '\n';
    return 1;
}
