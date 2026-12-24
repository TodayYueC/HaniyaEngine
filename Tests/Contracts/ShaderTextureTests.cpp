// M3-H: every texture format, and textures that are cubes, arrays, volumes or whole numbers, in materials and passes.
#include "ShadingSupport.hpp"

#include <haniya/render/Half.hpp>
#include <haniya/render/Names.hpp>

namespace {
using namespace m2btest;
using r::PixelFormat;
using r::TextureDimension;
using r::TextureKind;

rr::ShaderSource surface(std::string name, std::vector<r::ShaderTexture> textures, std::string code) {
    rr::ShaderSource s;
    s.name = std::move(name);
    s.code = std::move(code);
    s.mode = rr::ShaderMode::Hooks;
    s.hooks = rr::ShaderHook::Surface;
    s.textures = std::move(textures);
    return s;
}

template<class T> void put(std::vector<std::uint8_t>& out, T value) {
    const auto at = out.size();
    out.resize(at + sizeof value);
    std::memcpy(out.data() + at, &value, sizeof value);
}

// A block of one colour, written down bit by bit as the format describes it, and that colour.
std::pair<std::vector<std::uint8_t>, std::array<float, 4>> block(PixelFormat format) {
    std::vector<std::uint8_t> out;
    std::uint64_t word = 0;
    int used = 0;
    const auto bits = [&](std::uint64_t v, int count) {
        for (int i = 0; i < count; ++i) {
            word |= (v >> i & 1) << used;
            if (++used == 64) put(out, word), word = 0, used = 0;
        }
    };
    const auto colour = [&] { bits(31 << 11 | 21 << 5, 16), bits(31 << 11 | 21 << 5, 16), bits(0, 32); };  // 1, 1/3, 0
    const auto channel = [&](int v) { bits(std::uint8_t(v), 8), bits(std::uint8_t(v), 8), bits(0, 48); };
    const bool negative = format == PixelFormat::BC6HS;
    switch (format) {
    case PixelFormat::BC1: colour(); return {out, {1, 1 / 3.f, 0, 1}};
    case PixelFormat::BC2: bits(0x6666666666666666, 64), colour(); return {out, {1, 1 / 3.f, 0, .4f}};
    case PixelFormat::BC3: channel(51), colour(); return {out, {1, 1 / 3.f, 0, .2f}};
    case PixelFormat::BC4: channel(51); return {out, {.2f, 0, 0, 1}};
    case PixelFormat::BC4S: channel(-127); return {out, {-1, 0, 0, 1}};
    case PixelFormat::BC5: channel(51), channel(204); return {out, {.2f, .8f, 0, 1}};
    case PixelFormat::BC5S: channel(-127), channel(127); return {out, {-1, 1, 0, 1}};
    case PixelFormat::BC6H: case PixelFormat::BC6HS: {  // Mode 11: two colours with 10 bits for each channel.
        bits(3, 5);
        std::array<float, 4> want{0, 0, 0, 1};
        const int ends[]{negative ? -256 : 512, 0, negative ? 300 : 700};
        for (int twice = 0; twice < 2; ++twice) for (const int v : ends) bits(std::uint64_t(v) & 1023, 10);
        bits(0, 63);
        for (int c = 0; c < 3; ++c) {
            if (!ends[c]) continue;
            const int size = std::abs(ends[c]), whole = negative ? ((size << 15) + 0x4000) >> 9 : ((size << 16) + 0x8000) >> 10;
            want[c] = r::fromHalf(std::uint16_t(negative ? whole * 31 >> 5 : whole * 31 >> 6)) * (ends[c] < 0 ? -1.f : 1.f);
        }
        return {out, want};
    }
    default: {  // Mode 6 of BC7: two colours with 7 bits for each channel and one more for all.
        bits(1 << 6, 7);
        for (const int v : {100, 40, 20, 60}) bits(std::uint64_t(v), 7), bits(std::uint64_t(v), 7);
        bits(0, 2 + 63);
        return {out, {200 / 255.f, 80 / 255.f, 40 / 255.f, 120 / 255.f}};
    }
    }
}

// One texel whose channels are 1/2, 1/4, 1 and 0, or 3, 5, 7 and 9 as whole numbers, negative where possible.
std::pair<r::TextureData, std::array<float, 4>> texel(PixelFormat format) {
    const auto traits = r::traits(format);
    r::TextureData t;
    t.width = t.height = 1;
    t.format = format;
    t.srgb = false;
    t.filter = r::Filter::Nearest;
    if (traits.compressed()) {
        auto [bytes, colour] = block(format);
        t.pixels = std::move(bytes);
        return {t, colour};
    }
    constexpr double parts[]{0.5, 0.25, 1, 0};
    std::array<float, 4> want{0, 0, 0, 1};
    if (traits.integer()) {
        const int sign = traits.values == r::PixelValues::Int ? -1 : 1, size = traits.bytes / traits.channels;
        for (int c = 0; c < traits.channels; ++c) {
            const int v = sign * (3 + 2 * c);
            want[c] = float(v);
            if (size == 1) put(t.pixels, std::int8_t(v));
            else if (size == 2) put(t.pixels, std::int16_t(v));
            else put(t.pixels, v);
        }
        return {t, want};
    }
    for (int c = 0; c < traits.channels; ++c) want[c] = float(parts[c]);
    if (format == PixelFormat::R8) want = {0.5f, 0.5f, 0.5f, 1};  // Shown as grey.
    if (format == PixelFormat::RGB10A2) {
        put(t.pixels, std::uint32_t(512u | 256u << 10 | 1023u << 20));
    } else if (format == PixelFormat::RG11B10F) {
        put(t.pixels, std::uint32_t(r::toHalf(0.5f) >> 4) | std::uint32_t(r::toHalf(0.25f) >> 4) << 11 | std::uint32_t(r::toHalf(1.f) >> 5) << 22);
    } else {
        for (int c = 0; c < traits.channels; ++c) {
            const int size = traits.bytes / traits.channels;
            if (size == 4) put(t.pixels, float(parts[c]));
            else if (traits.values == r::PixelValues::Float) put(t.pixels, r::toHalf(float(parts[c])));
            else if (size == 2) put(t.pixels, std::uint16_t(parts[c] * 65535 + .5));
            else put(t.pixels, std::uint8_t(parts[c] * 255 + .5));
        }
    }
    return {t, want};
}

// Draws one square for each material, green where the shader found what it expects.
struct Row {
    r::World world;
    r::Resources resources;
    r::Resources::Transaction tx = resources.begin();
    r::MeshHandle quad;
    int count = 0;

    Row() {
        ok(r::install(world));
        quad = value(tx.mesh(makeQuad(0.9f), "quad"));
    }
    void add(r::MaterialData m) {
        m.unlit = true;
        const auto e = value(world.create());
        ok(world.setTransform(e, {{float(count) * 2, 0, 0}, {}, {1, 1, 1}}));
        ok(world.add(e, makeInst(quad, value(tx.material(m, "m" + std::to_string(count))))));
        ++count;
    }
    void draw(Device& dev, rr::Materials& materials, const std::vector<std::string>& names, rr::Options options = {}) {
        ok(tx.commit());
        const auto cam = value(world.create());
        ok(world.setTransform(cam, {{float(count - 1), 0, 5}, {}, {1, 1, 1}}));
        r::Lens lens;
        lens.orthographic = true;
        lens.height = 2;
        ok(world.add(cam, lens));
        const std::uint32_t width = 16u * count;
        options.resources = &resources;
        const auto drawn = renderFrame(dev, materials, world, resources, width, 16, options);
        CHECK(drawn.stats.fallbacks.empty());
        int wrong = 0;
        for (int i = 0; i < count; ++i) {
            const auto p = pxAt(drawn.rgba, width, 8 + 16 * i, 8);
            if (p[1] < 250 || p[0] > 5) std::cerr << "  wrong: " << names[i] << " shows " << int(p[0]) << ' ' << int(p[1]) << ' ' << int(p[2]) << '\n';
            wrong += p[1] < 250 || p[0] > 5;
        }
        CHECK(!wrong);
    }
};

const std::string judge = "void judge(inout Surface s, bool right) { s.albedo = float4(right ? float3(0, 1, 0) : float3(1, 0, 0), 1); }\n";

void testFormats(Device& dev, rr::Materials& materials) {
    for (const auto& [name, kind] : {std::pair{"floats", TextureKind::Flat}, {"uints", TextureKind::UintFlat}, {"ints", TextureKind::IntFlat}}) {
        auto s = surface(name, {{"t", kind}}, judge + "void surface(inout Surface s, SurfaceContext ctx) { judge(s, all(abs(float4(load_t(int2(0, 0))) - u.want) < 0.003) && all(extent_t() == 1)); }");
        s.uniforms = {{"want", r::UniformType::Vec4}};
        ok(materials.compile(s));
    }
    Row row;
    std::vector<std::string> names;
    for (const auto& [name, format] : r::names<PixelFormat>()) {
        if (format == PixelFormat::D32F) continue;
        const auto [data, want] = texel(format);
        r::MaterialData m;
        const auto traits = r::traits(format);
        m.shader = !traits.integer() ? "floats" : traits.values == r::PixelValues::Uint ? "uints" : "ints";
        m.textures["t"].texture = value(row.tx.texture(data, std::string(name)));
        m.uniforms["want"] = r::UniformValue::fromVec4(want[0], want[1], want[2], want[3]);
        row.add(m);
        names.emplace_back(name);
    }
    CHECK(names.size() == r::names<PixelFormat>().size() - 1);
    row.draw(dev, materials, names);
}

// Each layer, face or slice has a value of its own; the smallest level holds their average.
r::TextureData stack(TextureDimension dimension, std::uint32_t side, std::uint32_t layers, PixelFormat format) {
    r::TextureData t;
    t.width = t.height = side;
    t.dimension = dimension;
    t.layers = layers;
    t.format = format;
    t.srgb = false;
    t.mipmaps = true;
    for (std::uint32_t layer = 0; layer < layers; ++layer)
        for (std::uint32_t i = 0; i < side * side; ++i)
            for (std::uint32_t c = 0; c < r::traits(format).channels; ++c) {
                const double v = c == 3 ? 1 : (layer + 1) / 10.0;
                if (format == PixelFormat::RGBA8) t.pixels.push_back(std::uint8_t(v * 255 + .5));
                else if (format == PixelFormat::RGBA16) put(t.pixels, std::uint16_t(v * 65535 + .5));
                else put(t.pixels, r::toHalf(float(v)));
            }
    return t;
}

void testShapes(Device& dev, rr::Materials& materials) {
    const auto shader = [&](const char* name, TextureKind kind, const char* right) {
        ok(materials.compile(surface(name, {{"t", kind}}, judge + "bool near(float4 v, float want) { return abs(v.r - want) < 0.008; }\n"  // Two levels of 8-bit rounding.
                                                                  "void surface(inout Surface s, SurfaceContext ctx) { judge(s, " + right + "); }")));
    };
    // +X, -X, +Y, -Y, +Z, -Z.
    shader("cube", TextureKind::Cube, "near(sample_t(float3(1, 0, 0)), 0.1) && near(sample_t(float3(0, -1, 0)), 0.4) && near(sampleLevel_t(float3(0, 0, -1), 2), 0.6) && all(extent_t() == uint2(4, 4))");
    shader("array", TextureKind::Array, "near(sample_t(float3(s.uv, 0)), 0.1) && near(load_t(int3(1, 1, 2)), 0.3) && near(sampleLevel_t(float3(0.5, 0.5, 1), 2), 0.2) && all(extent_t(1) == uint3(2, 2, 3))");
    shader("volume", TextureKind::Volume, "near(sample_t(float3(s.uv, 0.125)), 0.1) && near(sampleLevel_t(float3(0.5, 0.5, 0.5), 0), 0.25) && near(load_t(int3(0, 0, 3)), 0.4) && near(sampleLevel_t(float3(0.5, 0.5, 0.5), 2), 0.25) && near(load_t(int3(0, 0, 1), 1), 0.35) && all(extent_t(1) == uint3(2, 2, 2))");
    shader("grad", TextureKind::Volume, "near(sampleGrad_t(float3(0.5, 0.5, 0.125), float3(0, 0, 0), float3(0, 0, 0)), 0.1) && near(sampleGrad_t(float3(0.5, 0.5, 0.5), float3(1, 0, 0), float3(0, 1, 0)), 0.25) && near(texture_t.SampleLevel(sampler_t, float3(0.5, 0.5, 0.875), 0), 0.4)");
    Row row;
    std::vector<std::string> names;
    for (const auto format : {PixelFormat::RGBA8, PixelFormat::RGBA16, PixelFormat::RGBA16F})
        for (const auto& [name, dimension, layers] : {std::tuple{"cube", TextureDimension::Cube, 6u}, {"array", TextureDimension::Tex2DArray, 3u}, {"volume", TextureDimension::Tex3D, 4u}, {"grad", TextureDimension::Tex3D, 4u}}) {
            auto t = stack(dimension, 4, layers, format);
            t.wrap = r::Wrap::Clamp;
            r::MaterialData m;
            m.shader = name;
            m.textures["t"].texture = value(row.tx.texture(t, name));
            row.add(m);
            names.push_back(std::string(name) + " " + std::string(r::nameOf(format)));
        }
    row.draw(dev, materials, names);
}

// A compute shader fills a volume and an integer image, which a material and another pass then read.
void testStorage(Device& dev, rr::Materials& materials) {
    rr::ShaderSource fill;
    fill.name = "fill";
    fill.mode = rr::ShaderMode::Compute;
    fill.storageTextures = {{"volume", TextureKind::Volume}, {"ids", TextureKind::UintFlat}, {"layer", TextureKind::Flat}};
    fill.code = R"([shader("compute")] [numthreads(4, 4, 4)] void csMain(uint3 id : SV_DispatchThreadID) {
        storage_volume[id] = float4(float3(id) / 4.0, 1.0);
        if (id.z == 0) { storage_ids[id.xy] = uint4(id.x + 100000 * id.y, 7, 0, 0); storage_layer[id.xy] = float4(0.5, 0, 0, 1); }
    })";
    ok(materials.compile(fill));
    ok(materials.compile(surface("reads", {{"volume", TextureKind::Volume}, {"ids", TextureKind::UintFlat}, {"layers", TextureKind::Array}}, judge + R"(
void surface(inout Surface s, SurfaceContext ctx) {
    bool right = all(abs(load_volume(int3(1, 2, 3)).rgb - float3(0.25, 0.5, 0.75)) < 0.01) && all(load_ids(int2(3, 2)).xy == uint2(200003, 7)) &&
                 abs(load_layers(int3(2, 2, 1)).r - 0.5) < 0.01;
    judge(s, right);
})")));
    Row row;
    const auto target = [&](TextureDimension dimension, std::uint32_t layers, PixelFormat format, const char* name) {
        r::TextureData t;
        t.width = t.height = 4;
        t.dimension = dimension;
        t.layers = layers;
        t.format = format;
        t.srgb = false;
        t.usage = r::TextureUsage::Sampled | r::TextureUsage::Storage;
        t.filter = r::traits(format).integer() ? r::Filter::Nearest : r::Filter::Linear;
        return value(row.tx.texture(t, name));
    };
    const auto volume = target(TextureDimension::Tex3D, 4, PixelFormat::RGBA16F, "volume"), ids = target(TextureDimension::Tex2D, 1, PixelFormat::RG32UI, "ids"),
               layers = target(TextureDimension::Tex2DArray, 2, PixelFormat::RGBA8, "layers");
    r::MaterialData m;
    m.shader = "reads";
    m.textures["volume"].texture = volume;
    m.textures["ids"].texture = ids;
    m.textures["layers"].texture = layers;
    row.add(m);
    rr::Options o;
    rr::RenderPassDesc pass;
    pass.name = "fill";
    pass.kind = rr::PassKind::Compute;
    pass.slot = rr::PassSlot::Offscreen;
    pass.shader = "fill";
    pass.dispatch = {1, 1, 1};
    pass.storageTextures["volume"].texture = volume;
    pass.storageTextures["ids"].texture = ids;
    pass.storageTextures["layer"].texture = layers;
    pass.storageTextures["layer"].layer = 1;
    o.pipeline.passes = {pass};
    row.draw(dev, materials, {"storage"}, o);
}

// The wrong kind names what the texture is instead of showing something else.
void testMismatch(Device& dev, rr::Materials& materials) {
    ok(materials.compile(surface("flat", {"t"}, "void surface(inout Surface s, SurfaceContext ctx) { s.albedo = sample_t(s.uv); }")));
    Row row;
    r::MaterialData m;
    m.shader = "flat";
    m.textures["t"].texture = value(row.tx.texture(stack(TextureDimension::Tex3D, 4, 4, PixelFormat::RGBA8), "volume"));
    row.add(m);
    ok(row.tx.commit());
    const auto cam = value(row.world.create());
    ok(row.world.setTransform(cam, {{0, 0, 5}, {}, {1, 1, 1}}));
    ok(row.world.add(cam, r::Lens{}));
    std::string said;
    try {
        renderFrame(dev, materials, row.world, row.resources, 16, 16);
    } catch (const std::exception& e) { said = e.what(); }
    CHECK(said.find("the shader declares '2d', this is a 3d texture of format rgba8; declare it as '3d'") != said.npos);

    auto bad = surface("ids", {{"t", TextureKind::UintFlat}}, "void surface(inout Surface s, SurfaceContext ctx) { s.albedo = sample_t(s.uv); }");
    CHECK(materials.compile(bad).has_value());  // Whole numbers cannot be filtered.
    // A hook that would do nothing says how to write it.
    const auto idle = materials.compile(surface("idle", {}, "\nSurface surface(Surface s, SurfaceContext ctx) { return s; }"));
    CHECK(idle && idle->message.find("line 2: write the hook as `void surface(inout Surface s") != std::string::npos);
    rr::ShaderSource cube;
    cube.name = "cube";
    cube.mode = rr::ShaderMode::Compute;
    cube.storageTextures = {{"t", TextureKind::Cube}};
    cube.code = "[shader(\"compute\")] [numthreads(1, 1, 1)] void csMain() {}";
    const auto refused = materials.compile(cube);
    CHECK(refused && refused->message.find("choose the layer") != std::string::npos);
}
}  // namespace

int main(int argc, char** argv) {
    return onEveryAdapter("ShaderTextureTests", argc, argv, [](Device& dev, rr::Materials& materials) {
        testFormats(dev, materials);
        testShapes(dev, materials);
        testStorage(dev, materials);
        testMismatch(dev, materials);
    });
}
