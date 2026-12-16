#include "Graphics/GlCompat.hpp"

#include <cmath>
#include <iostream>
#include <stdexcept>

namespace {
using namespace haniya::render;
namespace gl = haniya::glcompat;
namespace platform = haniya::platform;

#define CHECK(...) do { if (!(__VA_ARGS__)) throw std::runtime_error(std::string(#__VA_ARGS__) + " @ line " + std::to_string(__LINE__)); } while(false)

void ok(const Status& status) {
    if (status) throw std::runtime_error(status->path + ": " + status->message);
}
template<class T> T value(Result<T> result) {
    if (auto* error = std::get_if<Error>(&result)) ok(*error);
    return std::get<T>(std::move(result));
}

void contracts() {
    Frame frame;
    CHECK(gl::checkFrame(frame));
    frame.views.emplace_back();
    auto& m = frame.materials.emplace_back().second;
    ok(gl::checkFrame(frame));
    m.shader = "unsupported.slang";
    const auto error = gl::checkFrame(frame);
    CHECK(error && error->code == ErrorCode::Unsupported && error->message.find(m.shader) != std::string::npos);
    m.shader.clear();
    m.metallic = .2f;
    CHECK(gl::checkFrame(frame));
    m.metallic = 0;
    m.roughness = .75f;
    CHECK(gl::checkFrame(frame));
    m = {};
    m.normalTexture = {0,1};
    CHECK(gl::checkFrame(frame));
    m = {};
    m.unlit = m.distanceField = true;
    m.alpha = AlphaMode::Blend;
    CHECK(gl::checkFrame(frame));
    m.baseTexture = {1,1};
    CHECK(gl::checkFrame(frame));
    auto atlas = std::make_shared<TextureData>();
    atlas->width = atlas->height = 1;
    atlas->format = PixelFormat::R8;
    atlas->srgb = false;
    atlas->pixels = {255};
    frame.textures.emplace_back(m.baseTexture, atlas);
    frame.lights.resize(4);
    ok(gl::checkFrame(frame));
    frame.lights.emplace_back();
    CHECK(gl::checkFrame(frame));
    frame.lights.resize(1);
    frame.lights.front().light.castShadows = true;
    CHECK(gl::checkFrame(frame));
    frame.lights.clear();
    frame.views.front().world.axis[0] = {};
    CHECK(gl::checkFrame(frame));
}

void pixels() {
    ok(platform::initialize());
    struct Shutdown { ~Shutdown() { platform::shutdown(); } } shutdown;
    gl::requestContext();
    auto window = value(platform::Window::create({"GL contracts", 128, 128, false, true,
                                                  platform::WindowSurface::OpenGL}));
    gl::Renderer renderer(*window);
    World world;
    Resources resources;
    ok(install(world));
    auto tx = resources.begin();
    MeshData quad;
    quad.positions = {{-1,1,0},{-1,-1,0},{1,-1,0},{1,1,0}};
    quad.uvs = {{0,0},{0,1},{1,1},{1,0}};
    quad.indices = {0,1,2,0,2,3};
    const auto mesh = value(tx.mesh(std::move(quad)));
    MaterialData m;
    m.unlit = true;
    const auto solid = value(tx.material(m));
    m.alpha = AlphaMode::Blend;
    const auto glass = value(tx.material(m));
    TextureData sprite;
    sprite.width = sprite.height = 2;
    sprite.filter = Filter::Nearest;
    sprite.wrap = Wrap::Clamp;
    sprite.pixels = {0,180,0,255, 0,0,255,255, 255,255,255,0, 255,255,255,128};
    m.baseTexture = value(tx.texture(std::move(sprite)));
    m.alpha = AlphaMode::Mask;
    const auto mask = value(tx.material(m));
    TextureData atlas;
    atlas.width = 3;
    atlas.height = 2;
    atlas.filter = Filter::Nearest;
    atlas.format = PixelFormat::R8;
    atlas.srgb = false;
    atlas.pixels = {0,0,0, 0,0,255};
    m.baseTexture = value(tx.texture(std::move(atlas)));
    m.alpha = AlphaMode::Blend;
    m.distanceField = true;
    const auto sdf = value(tx.material(m));
    ok(tx.commit());

    const auto camera = value(world.create());
    Lens lens;
    lens.orthographic = true;
    lens.height = 2;
    ok(world.add(camera, lens));
    auto place = [&](float z, MaterialHandle material, Color color) {
        const auto entity = value(world.create());
        ok(world.setTransform(entity, haniya::world::Transform{{0,0,z}}));
        MeshInstance draw;
        draw.mesh = mesh;
        draw.materials[0] = material;
        draw.tint = color;
        ok(world.add(entity, draw));
        return entity;
    };
    auto expect = [&](float x, float y, int r, int g, int b) {
        const auto pixel = renderer.pixel(int(x * window->pixelWidth()), int(y * window->pixelHeight()));
        CHECK(std::abs(int(pixel[0])-r) <= 3 && std::abs(int(pixel[1])-g) <= 3 && std::abs(int(pixel[2])-b) <= 3);
    };
    place(-2, solid, {1,0,0,1});
    place(-3, glass, {0,1,0,.75f}); // occluded
    place(-1, glass, {0,0,1,.5f});
    renderer.draw(*value(extract(world, resources, 1)), resources);
    expect(.5f,.5f, 128,0,128);
    CHECK(renderer.pixel(window->pixelWidth() / 2, window->pixelHeight() / 2)[3] == 255);
    world.find<Lens>(camera)->orthographic = false;
    renderer.draw(*value(extract(world, resources, 2)), resources);
    expect(.5f,.5f, 128,0,128);
    world.find<Lens>(camera)->orthographic = true;
    ok(world.add(place(-4, mask, {}), Canvas{0,0}));
    renderer.draw(*value(extract(world, resources, 3)), resources);
    expect(.25f,.25f, 0,180,0);
    expect(.75f,.25f, 0,0,255);
    expect(.25f,.75f, 128,0,128);
    expect(.75f,.75f, 192,128,192);
    ok(world.add(place(-5, sdf, {1,1,0,1}), Canvas{1,0}));
    renderer.draw(*value(extract(world, resources, 4)), resources);
    expect(.25f,.25f, 0,180,0);
    expect(.75f,.75f, 255,255,0);
    renderer.present();
}
}

int main(int argc, char** argv) try {
    contracts();
    if (argc == 2 && std::string_view(argv[1]) == "--pixels") pixels();
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
