#include "PlayerHud.hpp"
#include "PlayerSession.hpp"
#include "ViewportSize.hpp"
#include <haniya/text/Labels.hpp>

#include <array>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace haniya {
namespace {
[[noreturn]] void fail(const base::Error& error) {
    throw std::runtime_error(std::string(base::codeName(error.code)) + " " + error.path + ": " + error.message);
}

void check(render::Status status) {
    if (status) fail(*status);
}

template<class T> T get(base::Result<T> result) {
    if (auto* error = std::get_if<base::Error>(&result)) fail(*error);
    return std::get<T>(std::move(result));
}

render::Color color(int r, int g, int b, int a = 255) {
    auto linear = [](float c) {
        c /= 255;
        return c <= .04045f ? c / 12.92f : std::pow((c + .055f) / 1.055f, 2.4f);
    };
    return {linear(float(r)), linear(float(g)), linear(float(b)), float(a) / 255};
}
}

struct PlayerHud::Impl {
    render::Resources& resources;
    std::filesystem::path fontPath;
    std::unique_ptr<text::Library> library;
    std::unique_ptr<text::Labels> labels;
    text::FontId font{};
    render::MeshHandle quad;
    render::MaterialHandle material;
    render::World* scene = nullptr;
    render::EntityHandle root{};
    enum Item { Header, Footer, Stripe, State, Count, Timer, Controls, Hint, TapePanel, TapeText, End };
    std::array<render::EntityHandle, End> items{};

    Impl(render::Resources& store, const std::filesystem::path& path) : resources(store), fontPath(path) {}

    ~Impl() {
        if (scene && scene->alive(root)) (void)scene->destroy(root);
        if (quad) (void)resources.release(quad);
        if (material) (void)resources.release(material);
    }

    void open(render::World& world, render::EntityHandle camera) {
        std::ifstream input(fontPath, std::ios::binary);
        if (!input) throw std::runtime_error("Cannot read player HUD font: " + fontPath.string());
        std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(input)), {});
        library = get(text::Library::create(512));
        font = get(library->load(std::move(bytes), "player HUD"));
        labels = get(text::Labels::create(*library, resources));
        if (!world.typeNamed("core.Label")) check(text::install(world));

        render::MeshData mesh;
        mesh.positions = {{0,0,0}, {0,-1,0}, {1,-1,0}, {1,0,0}};
        mesh.normals.resize(4, {0,0,1});
        mesh.indices = {0,1,2, 0,2,3};
        render::MaterialData data;
        data.unlit = true;
        data.alpha = render::AlphaMode::Blend;
        auto tx = resources.begin();
        quad = get(tx.mesh(std::move(mesh), "player.panel"));
        material = get(tx.material(data, "player.panel"));
        check(tx.commit());
        scene = &world;
        root = get(world.create());
        check(world.setParent(root, camera, false));
    }

    render::EntityHandle place(Item item, int order, float x, float y, float w = 1, float h = 1) {
        auto& entity = items[item];
        if (!scene->alive(entity)) {
            entity = get(scene->create());
            check(scene->setParent(entity, root, false));
            check(scene->setTransform(entity, {{x,-y,0}, {}, {w,h,1}}));
            check(scene->add(entity, render::Canvas{1, order}));
        }
        return entity;
    }

    void hide(Item first, Item end) {
        for (int i = first; i < end; ++i)
            if (scene->alive(items[i])) check(scene->destroy(items[i]));
    }

    void panel(Item item, float x, float y, float w, float h, render::Color tint) {
        const auto entity = place(item, item == Stripe ? 1 : 0, x, y, w, h);
        render::MeshInstance draw;
        draw.mesh = quad;
        draw.materials[0] = material;
        draw.tint = tint;
        draw.castShadows = draw.pickable = false;
        if (auto* existing = scene->find<render::MeshInstance>(entity)) *existing = draw;
        else check(scene->add(entity, draw));
    }

    void label(Item item, float x, float baseline, float size, std::string value, render::Color tint,
               text::Align align = text::Align::Left) {
        const auto entity = place(item, 2, x, baseline);
        text::Label line;
        line.text = std::move(value);
        line.size = size;
        line.align = align;
        line.color = tint;
        line.font = font;
        line.pickable = false;
        if (auto* existing = scene->find<text::Label>(entity)) *existing = std::move(line);
        else check(scene->add(entity, std::move(line)));
    }

    void update(render::World& world, render::EntityHandle camera, const Simulation& game, PlayerOverlay overlay) {
        const auto& objectives = game.objectives();
        if (!scene && !objectives.active() && !overlay.mode) return;
        if (!scene) open(world, camera);

        // Camera-local top left of the v1 surface, one unit in front of the eye.
        const auto& lens = *world.find<render::Lens>(camera);
        const float unit = (lens.orthographic ? lens.height : 2 * std::tan(lens.fovY * .5f)) / height;
        const world::Transform pose{{-width * .5f * unit, height * .5f * unit, -1}, {}, {unit,unit,1}};
        const auto* previous = std::as_const(world).find<world::Transform>(root);
        if (!previous || *previous != pose) check(world.setTransform(root, pose));

        if (objectives.active()) {
            const auto outcome = objectives.outcome();
            const bool ended = outcome != Outcome::Playing;
            const auto tick = ended ? objectives.events().back().tick : game.ticks();
            const auto accent = outcome == Outcome::Lost ? color(255,114,110) : color(95,229,189);
            const auto muted = color(151,189,222), background = color(13,22,39,247);
            panel(Header, 0, 0, width, 52, background);
            panel(Footer, 0, height-50, width, 50, background);
            panel(Stripe, 64, 17, 4, 18, accent);
            label(State, 80, 33, 20, outcome == Outcome::Won ? "COMPLETE" :
                  outcome == Outcome::Lost ? "TRY AGAIN" : "IN PLAY", accent);
            label(Count, 396, 32, 16, "COLLECTED   " + std::to_string(objectives.collected()) +
                  " / " + std::to_string(objectives.required()), color(245,245,245));
            char time[32];
            std::snprintf(time, sizeof time, "%07.2f s", tick * tickSeconds);
            label(Timer, 796, 33, 20, time, muted);
            label(Controls, 64, height-19, 16, "WASD   MOVE       R   RESTART", muted);
            const auto hint = ended ? "R   PLAY AGAIN" :
                objectives.collected() < objectives.required() ? "COLLECT ALL ITEMS" : "REACH THE GOAL";
            label(Hint, width-64, height-19, 16, hint, accent, text::Align::Right);
        } else hide(Header, TapePanel);

        if (overlay.mode) {
            panel(TapePanel, 8, 56, 218, 26, color(13,22,39,240));
            label(TapeText, 16, 75, 16, std::string(overlay.mode) + "   " + std::to_string(game.ticks()) +
                  " / " + std::to_string(overlay.length),
                  std::string_view(overlay.mode) == "REC" ? color(255,161,0) : render::Color{});
        } else hide(TapePanel, End);

        check(labels->update(world));
        if (!labels->skipped().empty()) fail(labels->skipped().front().error);
    }
};

PlayerHud::PlayerHud(render::Resources& resources, const std::filesystem::path& font)
    : impl_(std::make_unique<Impl>(resources, font)) {}
PlayerHud::~PlayerHud() = default;

void PlayerHud::update(render::World& world, render::EntityHandle camera, const Simulation& game, PlayerOverlay overlay) {
    impl_->update(world, camera, game, overlay);
}
}
