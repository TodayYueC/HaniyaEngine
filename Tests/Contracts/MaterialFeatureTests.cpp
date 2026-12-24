// Mirrored and per-axis wrapping, texture transforms, second texture coordinates, lines and points,
// dielectric reflection, clear coat and mipmaps of float textures, all drawn on the GPU.
#include "GpuSupport.hpp"

#include <haniya/render/Components.hpp>
#include <haniya/render/Half.hpp>
#include <haniya/renderer/Renderer.hpp>

#include <algorithm>
#include <cstring>
#include <functional>

namespace r = haniya::render;
namespace rr = haniya::renderer;
using namespace gputest;

namespace {
constexpr std::uint32_t side = 64;
using Texel = std::array<std::uint8_t, 4>;
constexpr Texel red{255, 0, 0, 255}, green{0, 255, 0, 255}, blue{0, 0, 255, 255}, white{255, 255, 255, 255}, black{0, 0, 0, 255};

struct Rig {
    Device& dev;
    rr::GpuDevice objects;
    r::DeviceCache cache;
    rr::Renderer renderer;
    r::World world;
    r::Resources resources;
    TextureHandle color, ids;
    std::vector<std::uint8_t> picture, picked;
    std::uint64_t frame = 0;
    std::vector<haniya::world::EntityHandle> drawn;

    Rig(Device& d, rr::Materials& materials) : dev(d), objects(d), cache(objects), renderer(d, objects, cache, materials) {
        ok(r::install(world));
        auto camera = value(world.create());
        ok(world.setTransform(camera, {{0, 0, 5}, {}, {1, 1, 1}}));
        r::Lens lens;
        lens.orthographic = true;
        lens.height = 2;
        ok(world.add(camera, lens));
        color = value(dev.createTexture({side, side, Format::RGBA8Unorm, RenderTarget | CopySource, "color"}));
        ids = value(dev.createTexture({side, side, Format::R32Uint, RenderTarget | CopySource, "ids"}));
    }
    ~Rig() {
        dev.destroy(color);
        dev.destroy(ids);
    }

    r::TextureHandle texture(r::TextureData data) {
        auto tx = resources.begin();
        auto handle = value(tx.texture(std::move(data), {}));
        ok(tx.commit());
        return handle;
    }
    void add(r::MeshData mesh, r::MaterialData material, haniya::base::Vec3 at = {}) {
        auto tx = resources.begin();
        r::MeshInstance instance;
        instance.mesh = value(tx.mesh(std::move(mesh), {}));
        instance.materials[0] = value(tx.material(std::move(material), {}));
        ok(tx.commit());
        auto entity = value(world.create());
        ok(world.setTransform(entity, {at, {}, {1, 1, 1}}));
        ok(world.add(entity, instance));
        drawn.push_back(entity);
    }
    void clear() {
        for (auto e : drawn) ok(world.destroy(e));
        drawn.clear();
    }
    std::optional<Error> tryDraw() {
        r::FrameExtractor extractor;
        auto f = value(extractor.extract(world, resources, ++frame));
        ok(cache.prepare(*f));
        auto list = dev.commands();
        rr::Options options;
        options.clear = {0, 0, 0, 1};
        auto stats = renderer.draw(*f, list, color, options);
        if (auto* error = std::get_if<Error>(&stats)) return *error;
        value(renderer.drawIds(*f, list, ids, options));
        ok(dev.wait(value(dev.submit(std::move(list)))));
        cache.complete(f->key.frame, resources);
        picture = value(dev.read(color));
        picked = value(dev.read(ids));
        return {};
    }
    void draw() { ok(tryDraw()); }
    Texel at(std::uint32_t x, std::uint32_t y) const { return pixel(picture, side, x, y); }
    std::uint32_t id(std::uint32_t x, std::uint32_t y) const {
        std::uint32_t v;
        std::memcpy(&v, picked.data() + (y * side + x) * 4, 4);
        return v;
    }
    std::size_t lit() const {
        std::size_t n = 0;
        for (std::size_t i = 0; i < picture.size(); i += 4) n += picture[i] || picture[i + 1] || picture[i + 2];
        return n;
    }
};

r::MeshData quad() {  // Fills the view; (0, 0) is the top left.
    r::MeshData m;
    m.positions = {{-1, 1, 0}, {1, 1, 0}, {1, -1, 0}, {-1, -1, 0}};
    m.normals.assign(4, {0, 0, 1});
    m.uvs = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
    m.indices = {0, 3, 2, 0, 2, 1};
    return m;
}

r::TextureData colors(std::uint32_t width, std::uint32_t height, const std::vector<Texel>& texels) {
    r::TextureData t;
    t.width = width;
    t.height = height;
    t.filter = r::Filter::Nearest;
    t.srgb = false;
    for (auto c : texels) t.pixels.insert(t.pixels.end(), c.begin(), c.end());
    return t;
}

r::MaterialData textured(r::TextureHandle texture, r::TextureUv uv = {}) {
    r::MaterialData m;
    m.unlit = true;
    m.baseTexture = texture;
    if (uv != r::TextureUv{}) m.uv[r::MaterialTexture::Base] = uv;
    return m;
}

void wrapping(Rig& rig) {
    auto t = colors(2, 2, {red, green, blue, white});
    t.wrap = r::Wrap::Mirror;
    t.wrapV = r::Wrap::Clamp;
    rig.add(quad(), textured(rig.texture(t), {.scale = {4, 4}}));
    rig.draw();
    const Texel row[] = {red, green, green, red, red, green, green, red};
    for (std::uint32_t i = 0; i < 8; ++i) CHECK(near(rig.at(i * 8 + 4, 4), row[i]));
    CHECK(near(rig.at(4, 60), blue) && near(rig.at(12, 60), white) && near(rig.at(4, 12), blue));
    rig.clear();
    t.wrap = r::Wrap::Repeat;
    t.wrapV = r::Wrap::Mirror;
    rig.add(quad(), textured(rig.texture(t), {.scale = {4, 4}}));
    rig.draw();
    CHECK(near(rig.at(4, 4), red) && near(rig.at(20, 4), red) && near(rig.at(28, 4), green));
    CHECK(near(rig.at(4, 12), blue) && near(rig.at(4, 20), blue) && near(rig.at(4, 28), red));
    rig.clear();
}

void coordinates(Rig& rig) {
    const auto t = rig.texture(colors(2, 2, {red, green, blue, white}));
    const auto expect = [&](Texel a, Texel b, Texel c, Texel d) {
        rig.draw();
        CHECK(near(rig.at(16, 16), a) && near(rig.at(48, 16), b) && near(rig.at(16, 48), c) && near(rig.at(48, 48), d));
        rig.clear();
    };
    // Coordinates turn a quarter counter-clockwise, so the picture turns clockwise.
    rig.add(quad(), textured(t, {.offset = {0, 1}, .rotation = 1.57079633f}));
    expect(blue, red, white, green);
    // The second set turns the picture upside down; the first only sees one corner.
    auto mesh = quad();
    mesh.uvs1 = {{0, 1}, {1, 1}, {1, 0}, {0, 0}};
    mesh.uvs.assign(4, {.25f, .25f});
    rig.add(mesh, textured(t));
    expect(red, red, red, red);
    rig.add(mesh, textured(t, {.set = 1}));
    expect(blue, white, red, green);
    mesh.colors.assign(4, {1, 1, 0, 1});
    rig.add(mesh, textured(t, {.set = 1}));
    expect(black, {255, 255, 0, 255}, red, green);
    // The same through a layout of the caller's own.
    r::MeshData custom;
    custom.layout.streams = {{28}};
    custom.layout.attributes = {{"position", r::AttributeFormat::F32, 3, 0, 0}, {"uv", r::AttributeFormat::F32, 2, 12, 0},
                                {"uv1", r::AttributeFormat::F32, 2, 20, 0}};
    std::vector<float> values;
    for (int i = 0; i < 4; ++i)
        values.insert(values.end(), {mesh.positions[i].x, mesh.positions[i].y, 0, .25f, .25f, mesh.uvs1[i].x, mesh.uvs1[i].y});
    custom.vertexStreams.resize(1);
    custom.vertexStreams[0].resize(values.size() * 4);
    std::memcpy(custom.vertexStreams[0].data(), values.data(), values.size() * 4);
    custom.indices = mesh.indices;
    rig.add(custom, textured(t, {.set = 1}));
    expect(blue, white, red, green);
}

void linesAndPoints(Rig& rig) {
    r::MaterialData flat;
    flat.unlit = true;
    r::MeshData line;
    line.topology = r::Topology::Lines;
    line.positions = {{-.75f, .01f, 0}, {.75f, .01f, 0}};
    line.indices = {0, 1};
    rig.add(line, flat);
    rig.draw();
    CHECK(near(rig.at(32, 31), white) && rig.id(32, 31) == 1 && rig.lit() >= 47 && rig.lit() <= 49);
    rig.clear();
    flat.lineWidth = 4;
    rig.add(line, flat);
    rig.draw();
    const int wide = int(std::min(4.f, rig.dev.adapter().maxLineWidth));
    CHECK(rig.lit() >= wide * 47 && rig.lit() <= wide * 49);
    rig.clear();
    flat.lineWidth = .5f;
    CHECK(r::validate(flat).has_value());
    flat.lineWidth = 1;

    r::MeshData points;
    points.topology = r::Topology::Points;
    points.positions = {{-.5f, .5f, 0}, {.5f, -.5f, 0}};
    points.indices = {0, 1};
    flat.pointSize = 8;
    rig.add(points, flat);
    flat.pointSize = 2;
    flat.baseColor = {1, 0, 0, 1};
    points.positions = {{.5f, .5f, 0}};
    points.indices = {0};
    rig.add(points, flat);
    rig.draw();
    CHECK(rig.lit() == 2 * 64 + 4);
    CHECK(near(rig.at(13, 13), white) && near(rig.at(18, 18), white) && near(rig.at(48, 48), white));
    CHECK(near(rig.at(47, 15), red) && rig.id(13, 13) == 1 && rig.id(47, 15) == 2);
    rig.clear();

    auto bad = line;
    bad.indices = {0, 1, 0};
    CHECK(r::validate(bad)->message.find("multiple of 2") != std::string::npos);
}

int brightness(const Rig& rig) {
    const auto c = rig.at(32, 32);
    return c[0] + c[1] + c[2];
}

void reflection(Rig& rig) {
    auto sun = value(rig.world.create());  // Shines along the view, so the highlight covers the quad.
    ok(rig.world.setTransform(sun, {}));
    r::Light light;
    light.kind = r::LightKind::Directional;
    light.intensity = .4f;
    ok(rig.world.add(sun, light));
    const auto shade = [&](const std::function<void(r::MaterialData&)>& change) {
        r::MaterialData m;
        m.baseColor = {.5f, .5f, .5f, 1};
        m.roughness = .7f;
        change(m);
        rig.add(quad(), m);
        rig.draw();
        rig.clear();
        return brightness(rig);
    };
    const int plain = shade([](auto&) {});
    const auto before = rig.picture;
    // The long way round gives the same bytes.
    CHECK(shade([](auto& m) { m.uv[r::MaterialTexture::Base] = {}; }) == plain && rig.picture == before);
    CHECK(shade([](auto& m) { m.specular = 0; }) < plain);
    CHECK(shade([](auto& m) { m.ior = 2.4f; }) > plain);
    CHECK(shade([](auto& m) { m.specularColor = {4, 4, 4}; }) > plain);
    const int coated = shade([](auto& m) { m.clearcoat = 1; m.clearcoatRoughness = .4f; });
    CHECK(coated > plain + 5);
    const auto none = rig.texture(colors(1, 1, {black})), full = rig.texture(colors(1, 1, {white}));
    CHECK(std::abs(shade([&](auto& m) { m.clearcoat = 1; m.clearcoatRoughness = .4f; m.clearcoatTexture = none; }) - plain) <= 1);
    CHECK(shade([&](auto& m) { m.clearcoat = 1; m.clearcoatRoughness = .4f; m.clearcoatTexture = full; }) == coated);
    // A coat that leans away keeps its own normal.
    const auto tilted = rig.texture(colors(1, 1, {{255, 128, 128, 255}}));
    CHECK(shade([&](auto& m) { m.clearcoat = 1; m.clearcoatRoughness = .4f; m.clearcoatNormalTexture = tilted; }) < coated);
    const auto dull = rig.texture(colors(1, 1, {{255, 255, 255, 0}}));
    CHECK(shade([&](auto& m) { m.specularTexture = dull; }) == shade([](auto& m) { m.specular = 0; }));
    ok(rig.world.destroy(sun));
}

// Cloth, brushed metal and thin films.
void layers(Rig& rig) {
    auto sun = value(rig.world.create());
    ok(rig.world.add(sun, r::Light{.intensity = .4f}));
    // Turned around y by an angle, so that the highlight moves along x.
    const auto turn = [&](float angle) { ok(rig.world.setTransform(sun, {{}, {0, std::sin(angle / 2), 0, std::cos(angle / 2)}, {1, 1, 1}})); };
    const auto shade = [&](const std::function<void(r::MaterialData&)>& change, r::MeshData mesh = quad()) {
        r::MaterialData m;
        m.baseColor = {.5f, .5f, .5f, 1};
        m.roughness = .4f;
        change(m);
        rig.add(std::move(mesh), m);
        rig.draw();
        rig.clear();
        return rig.at(32, 32);
    };
    const auto sum = [](Texel t) { return t[0] + t[1] + t[2]; };
    turn(.9f);
    const auto metal = [](r::MaterialData& m) { m.metallic = 1, m.roughness = .35f; };
    const auto stretched = [&](float rotation) { return [&metal, rotation](r::MaterialData& m) { metal(m), m.anisotropy = .8f, m.anisotropyRotation = rotation; }; };
    const auto round = shade(metal), along = shade(stretched(0)), across = shade(stretched(1.5707963f));
    CHECK(sum(along) > sum(round) + 30 && sum(across) <= sum(round));
    // The direction comes from the texture, too, and from the tangents of the mesh.
    const auto up = rig.texture(colors(1, 1, {{128, 255, 255, 255}})), right = rig.texture(colors(1, 1, {{255, 128, 255, 255}})), none = rig.texture(colors(1, 1, {{255, 128, 0, 255}}));
    const auto painted = [&](r::TextureHandle t) { return [&, t](r::MaterialData& m) { stretched(0)(m), m.anisotropyTexture = t; }; };
    CHECK(near(shade(painted(up)), across, 2) && near(shade(painted(right)), along, 2) && near(shade(painted(none)), round, 1));
    auto turned = quad();
    for (std::size_t i = 0; i < turned.positions.size(); ++i) turned.tangents.push_back({0, 1, 0, 1});
    CHECK(near(shade(stretched(0), turned), across, 2) && near(shade(stretched(1.5707963f), turned), along, 2));
    for (const bool second : {false, true}) {  // However the vertices are packed.
        auto packed = turned;
        packed.colors.assign(packed.positions.size(), {1, 1, 1, 1});
        if (second) packed.uvs1 = packed.uvs;
        CHECK(near(shade(stretched(0), packed), across, 2));
        packed.colors.clear();
        CHECK(near(shade(stretched(0), packed), across, 2));
    }
    // A normal map leans along the tangents as well.
    const auto lean = rig.texture(colors(1, 1, {{200, 128, 232, 255}}));
    const auto leaning = [&](r::MaterialData& m) { m.normalTexture = lean; };
    CHECK(std::abs(sum(shade(leaning)) - sum(shade(leaning, turned))) > 10);

    const auto plain = shade([](auto&) {});
    const auto cloth = [](r::MaterialData& m) { m.sheenColor = {0, 0, 1}, m.sheenRoughness = .8f; };
    const auto velvet = shade(cloth);
    CHECK(velvet[2] > plain[2] + 3 && velvet[0] < plain[0]);  // Blue is added, and what it takes is missing below.
    CHECK(near(shade([&](auto& m) { cloth(m), m.sheenColorTexture = rig.texture(colors(1, 1, {black})); }), plain, 1));
    CHECK(near(shade([&](auto& m) { cloth(m), m.sheenRoughness = 1, m.sheenRoughnessTexture = rig.texture(colors(1, 1, {{255, 255, 255, 204}})); }), velvet, 1));

    turn(0);
    const auto mirror = [](r::MaterialData& m) { m.metallic = 1, m.roughness = .6f; };
    const auto film = [&](float nanometres) { return [&mirror, nanometres](r::MaterialData& m) { mirror(m), m.iridescence = 1, m.iridescenceThickness = {nanometres, nanometres}; }; };
    const auto gray = shade(mirror), thin = shade(film(0)), one = shade(film(250)), two = shade(film(400));
    CHECK(near(thin, gray, 3));
    // Light goes 2 x 1.3 x the thickness further: 650 nm adds up and 433 nm cancels out, then 520 nm adds up while 693 and 416 nm cancel out.
    CHECK(one[0] > one[1] + 10 && one[1] > one[2] + 10 && one[0] > gray[0] && one[2] < gray[2] - 20);
    CHECK(two[1] > two[0] + 15 && two[1] > two[2] + 15 && two[0] < gray[0] - 15 && two[2] < gray[2] - 15);
    const auto half = rig.texture(colors(1, 1, {{255, 0, 0, 255}}));
    CHECK(near(shade([&](auto& m) { film(400)(m), m.iridescenceThickness = {250, 900}, m.iridescenceThicknessTexture = half; }), one, 1));
    CHECK(near(shade([&](auto& m) { film(400)(m), m.iridescenceTexture = rig.texture(colors(1, 1, {black})); }), gray, 1));
    ok(rig.world.destroy(sun));

    r::MaterialData bad;
    bad.anisotropy = 1.5f;
    CHECK(r::validate(bad)->path == "material.anisotropy");
    bad = {}, bad.iridescenceIor = .5f;
    CHECK(r::validate(bad)->path == "material.iridescence_ior");
}

void floatMipmaps(Rig& rig) {
    for (const auto format : {r::PixelFormat::RGBA16F, r::PixelFormat::RGBA32F}) {
        r::TextureData t;  // A checkerboard far finer than the picture.
        t.width = t.height = 1024;
        t.format = format;
        t.srgb = false;
        t.mipmaps = true;
        const bool half = format == r::PixelFormat::RGBA16F;
        t.pixels.resize(std::size_t(t.width) * t.height * (half ? 8 : 16));
        for (std::uint32_t y = 0; y < t.height; ++y)
            for (std::uint32_t x = 0; x < t.width; ++x)
                for (int c = 0; c < 4; ++c) {
                    const float v = c == 3 || (x + y) % 2 ? 1.f : 0.f;
                    const auto h = r::toHalf(v);
                    std::memcpy(&t.pixels[((y * std::size_t(t.width) + x) * 4 + c) * (half ? 2 : 4)], half ? static_cast<const void*>(&h) : &v, half ? 2 : 4);
                }
        rig.add(quad(), textured(rig.texture(t)));
        rig.draw();
        for (std::uint32_t i = 3; i < side; i += 7) CHECK(near(rig.at(i, i), {188, 188, 188, 255}, 2));  // Half the light, encoded for the screen.
        rig.clear();
    }
}
}

void testMaterialFeatures(Device& dev, rr::Materials& materials) {
    Rig rig(dev, materials);
    const std::pair<const char*, void (*)(Rig&)> tests[] = {{"wrapping", wrapping}, {"coordinates", coordinates},
        {"lines and points", linesAndPoints}, {"reflection", reflection}, {"layers", layers}, {"float mipmaps", floatMipmaps}};
    for (const auto& [name, test] : tests) {
        try {
            test(rig);
        } catch (const std::exception& e) {
            throw std::runtime_error(std::string(name) + ": " + e.what());
        }
    }
}
