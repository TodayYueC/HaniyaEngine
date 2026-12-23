// Antialiasing and render scale against pictures drawn at eight times the size and averaged, which is what a
// smooth edge should look like, at rest and in motion.
#include "SmoothingTestSupport.hpp"

using namespace smoothingtest;

namespace {
void testEdges(Device& dev, rr::Materials& materials) {
    Scene s(dev, materials);
    buildEdges(s);
    const auto truth = s.reference(blendedLinearly());
    const auto plain = s.draw(blendedLinearly()), direct = s.draw({});
    // Of the whole picture, and of the left part, where every surface is wider than a pixel.
    struct Error { std::string name; double all, wide; };
    std::vector<Error> errors;
    const auto add = [&](std::string name, const Image& image) {
        errors.push_back({std::move(name), difference(image, truth), difference(image, truth, 30, 20, 75, 70)});
        std::cout << "  edges " << errors.back().name << " " << errors.back().all << " wide " << errors.back().wide << '\n';
    };
    add("off", plain);
    const auto counts = dev.adapter().sampleCounts;
    for (std::uint32_t n : {2u, 4u, 8u}) {
        if (!(counts & n)) {
            rr::Options o = with(n, false, false);
            auto f = s.frame();
            auto target = value(dev.createTexture({W, H, Format::RGBA8Unorm, RenderTarget, "unsupported"}));
            ok(s.cache.prepare(*f));
            auto list = dev.commands();
            CHECK(codeOf(s.renderer.draw(*f, list, target, o)) == ErrorCode::GpuFeature);
            dev.destroy(target);
            continue;
        }
        rr::Stats stats;
        add("msaa" + std::to_string(n), s.draw(with(n, false, false), 1, {}, &stats));
        CHECK((stats.passes == std::vector<std::string>{"scene", "tonemap"}));
    }
    add("post", s.draw(with(1, false, true)));
    Image image;
    for (int i = 0; i < 16; ++i) image = s.draw(with(1, true, false));
    add("temporal", image);
    for (int i = 0; i < 16; ++i) image = s.draw(with(4, true, true));
    add("all", image);
    auto large = blendedLinearly();
    large.renderScale = 2;
    add("scale2", s.draw(large));
    const auto& off = errors[0];
    const auto of = [&](const char* name) { return *std::find_if(errors.begin(), errors.end(), [&](auto& e) { return e.name == name; }); };
    CHECK(of("msaa4").all < .5 * off.all && of("msaa4").wide < .5 * off.wide);
    CHECK(of("post").all < off.all && of("post").wide < .75 * off.wide);
    CHECK(of("temporal").all < .7 * off.all && of("temporal").wide < .5 * off.wide);
    CHECK(of("all").all < .7 * off.all && of("all").wide < .5 * off.wide);
    CHECK(of("scale2").all < .7 * off.all && of("scale2").wide < .7 * off.wide);
    // Turning everything off again gives exactly the picture from before.
    CHECK(s.draw({}) == direct);
    CHECK(s.ids(with(4, true, true)) == s.ids({}));
    auto scaled = with(1, false, false);
    scaled.renderScale = .5f;
    CHECK(s.ids(scaled) == s.ids({}));
    CHECK(codeOf([&] {
        auto f = s.frame();
        ok(s.cache.prepare(*f));
        auto target = value(dev.createTexture({W, H, Format::RGBA8Unorm, RenderTarget, "bad"}));
        auto list = dev.commands();
        auto drawn = s.renderer.draw(*f, list, target, with(3, false, false));
        dev.destroy(target);
        return drawn;
    }()) == ErrorCode::GpuFeature);
}

// Things that move leave no trail, whether their transform, their vertex hook or the camera moves,
// and what jumps or cuts starts clean.
void testMotion(Device& dev, rr::Materials& materials) {
    rr::ShaderSource wave;
    wave.name = "smoothing_wave";
    wave.mode = rr::ShaderMode::Hooks;
    wave.hooks = rr::ShaderHook::Vertex;
    wave.uniforms = {{"offset", r::UniformType::Float}};
    wave.code = "void vertex(inout VertexInput v, DrawContext ctx) { v.position.x += u.offset + ctx.time; }\n";
    ok(materials.compile(wave));
    const auto run = [&](const char* name, double limit, bool hook, auto&& advance) {
        Scene s(dev, materials);
        const auto back = s.colour({.1f, .25f, .45f, 1}, "back"), stripes = s.colour({.2f, .5f, .3f, 1}, "stripes");
        s.item(back, {{0, 0, -4}, {}, {30, 30, 1}});
        for (int i = -4; i <= 4; ++i) s.item(stripes, {{float(i), 0, -3.9f}, turned(.1f), {.3f, 30, 1}});
        r::MaterialData bright;
        bright.baseColor = {1, .9f, .3f, 1};
        bright.unlit = true;
        if (hook) {
            bright.shader = "smoothing_wave";
            bright.uniforms["offset"] = r::UniformValue::fromFloat(0);
        }
        const auto material = s.material(bright, "bright");
        const auto mover = s.item(material, {{-2, 0, 0}, turned(.2f), {1, 1, 1}});
        auto options = with(1, true, false);
        rr::Stats stats;
        Image image;
        std::shared_ptr<r::Frame> f;
        for (int i = 0; i < 12; ++i) {
            f = s.frame();
            advance(s, mover, material, i, options, *f);
            image = s.draw(options, 1, f, &stats);
        }
        const auto truth = [&] {
            auto o = options;
            o.antialias = {};
            return reduced(s.draw(o, 8, f), 8);
        }();
        auto o = options;
        o.antialias = {};
        const double off = difference(s.draw(o, 1, f), truth), error = difference(image, truth);
        std::cout << "  motion " << name << " " << error << " off " << off << (std::count(stats.passes.begin(), stats.passes.end(), "motion") ? " motion pass" : "") << '\n';
        CHECK(error < limit * off);
    };
    const auto moveTo = [](Scene& s, r::EntityHandle e, float x) { ok(s.world.setTransform(e, {{x, 0, 0}, turned(.2f), {1, 1, 1}})); };
    run("transform", 1., false, [&](Scene& s, auto mover, auto, int i, auto&, r::Frame& f) {
        moveTo(s, mover, -2 + .25f * float(i));
        f = *s.frame();
    });
    run("time hook", 1., true, [&](Scene&, auto, auto, int i, rr::Options& o, r::Frame&) { o.time = .25f * float(i); });
    run("uniform hook", 1., true, [&](Scene& s, auto, auto material, int i, auto&, r::Frame& f) {
        auto tx = s.res.begin();
        r::MaterialData m;
        m.baseColor = {1, .9f, .3f, 1};
        m.unlit = true;
        m.shader = "smoothing_wave";
        m.uniforms["offset"] = r::UniformValue::fromFloat(.25f * float(i));
        ok(tx.replace(material, m));
        ok(tx.commit());
        f = *s.frame();
    });
    run("camera", 1., false, [&](Scene& s, auto, auto, int i, auto&, r::Frame& f) {
        ok(s.world.setTransform(s.camera, {{.2f * float(i), 0, 6}, {}, {1, 1, 1}}));
        f = *s.frame();
    });
    run("jump", 1.3, false, [&](Scene& s, auto mover, auto, int i, auto&, r::Frame& f) {
        moveTo(s, mover, i < 11 ? -2.f : 2.f);
        f = *s.frame();
        if (i == 11)
            for (std::uint32_t k = 0; k < f.items.size(); ++k)
                if (f.items[k].entity == mover) f.jumps.push_back(k);
    });
    run("cut", 1.3, false, [&](Scene& s, auto, auto, int i, auto&, r::Frame& f) {
        ok(s.world.setTransform(s.camera, {{i < 11 ? 0.f : 3.f, 0, 6}, {}, {1, 1, 1}}));
        f = *s.frame();
        f.cut = i == 11;
    });
}

}  // namespace


int main(int argc, char** argv) {
    return run(argc, argv, "SmoothingTests", [](Device& device, rr::Materials& materials) {
        testEdges(device, materials);
        testMotion(device, materials);
    });
}
