#include "LoadingPicture.hpp"
#include <haniya/render/Frame.hpp>
#include <haniya/renderer/Baked.hpp>
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace haniya {
namespace {
void check(const world::Status& error) {
    if (error) throw std::runtime_error("window.loading: " + error->path + ": " + error->message);
}
template<class T> T get(base::Result<T> result) {
    if (auto* error = std::get_if<base::Error>(&result)) check(*error);
    return std::get<T>(std::move(result));
}
}  // namespace

// A canvas with one image.
struct LoadingPicture::Scene {
    std::unique_ptr<renderer::Materials> materials = get(renderer::bakedMaterials());
    render::Resources resources;
    world::World world;
    renderer::GpuDevice objects;
    render::DeviceCache cache;
    renderer::Renderer renderer;
    world::EntityHandle quad;
    float aspect;
    std::uint64_t frame = 0;

    Scene(gpu::Device& device, render::TextureData image) : objects(device), cache(objects), renderer(device, objects, cache, *materials), aspect(float(image.width) / float(image.height)) {
        render::MeshData mesh;
        mesh.positions = {{-1, -1, 0}, {1, -1, 0}, {1, 1, 0}, {-1, 1, 0}};
        mesh.normals.resize(4, {0, 0, 1});
        mesh.uvs = {{0, 1}, {1, 1}, {1, 0}, {0, 0}};
        mesh.indices = {0, 1, 2, 0, 2, 3};
        auto tx = resources.begin();
        render::MaterialData material;
        material.unlit = true;
        material.alpha = render::AlphaMode::Blend;
        material.baseTexture = get(tx.texture(std::move(image), "loading"));
        render::MeshInstance shown;
        shown.mesh = get(tx.mesh(std::move(mesh), "loading"));
        shown.materials[0] = get(tx.material(std::move(material), "loading"));
        check(tx.commit());
        check(render::install(world));
        const auto camera = get(world.create());
        check(world.setTransform(camera, {{0, 0, 5}, {}, {1, 1, 1}}));
        render::Lens lens;
        lens.orthographic = true;
        lens.height = 2;
        check(world.add(camera, lens));
        quad = get(world.create());
        check(world.setTransform(quad, {}));
        check(world.add(quad, shown));
        check(world.add(quad, render::Canvas{}));
    }
    std::shared_ptr<const render::Frame> show(float window, bool cover) {
        const bool wide = aspect > window;
        const float height = wide == cover ? 1 : window / aspect;
        check(world.setTransform(quad, {{}, {}, {height * aspect, height, 1}}));
        return get(render::extract(world, resources, ++frame));
    }
};

LoadingPicture::LoadingPicture(gpu::Device& device, const runtime::ProjectManifest& manifest) : device_(device), settings_(manifest.window.loading) {
    if (!settings_.image.empty()) image_ = std::async(std::launch::async, [manifest] { return runtime::loadingImage(manifest); });
}

void LoadingPicture::receive() {
    auto image = image_.get();
    if (auto* error = std::get_if<base::Error>(&image)) wrong_ = std::move(*error);
    else scene_ = std::make_shared<Scene>(device_, std::get<0>(std::move(image)));
}

world::Status LoadingPicture::problem() {
    if (image_.valid()) receive();
    return wrong_;
}

void LoadingPicture::draw(gpu::CommandList& list, gpu::TextureHandle target, gpu::Format format, std::uint32_t width, std::uint32_t height, const std::optional<Bar>& bar) {
    if (image_.valid() && image_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) receive();
    const auto& back = settings_.background;
    gpu::RenderPass pass;
    pass.colors.push_back({target, std::array<float, 4>{back[0], back[1], back[2], 1}});
    if (scene_) {
        renderer::Options how;
        how.threeD = false;
        how.resources = &scene_->resources;
        how.clear = {back[0], back[1], back[2], 1};
        const auto frame = scene_->show(float(width) / float(height), settings_.cover);
        check(scene_->cache.prepare(*frame));
        if (scene_->renderer.ready(*frame, format, how)) {
            (void)get(scene_->renderer.draw(*frame, list, target, how));
            pass.colors[0].clear.reset();
        }
        scene_->cache.complete(frame->key.frame, scene_->resources);
    }
    list.beginPass(pass);
    if (settings_.bar && bar) {
        const auto& c = *settings_.bar;
        const auto w = std::int32_t(width), h = std::int32_t(height), thick = std::max(2, h / 160), length = w * 2 / 5;
        const auto x = (w - length) / 2, y = h * 7 / 8;
        const auto fill = [&](double from, double to, float strength) {
            const auto mix = [&](int i) { return back[i] + (c[i] - back[i]) * strength; };
            const auto left = std::int32_t(length * from), right = std::int32_t(length * to);
            if (right > left) list.clearRect(std::array{mix(0), mix(1), mix(2), 1.f}, {}, x + left, y, right - left, thick);
        };
        fill(0, 1, .25f);
        const double place = .5 - .5 * std::cos(bar->seconds * 2);
        if (bar->part) fill(0, *bar->part, 1);
        else fill(place * .8, place * .8 + .2, 1);
    }
    list.endPass();
}
}  // namespace haniya
