// Shadows of lamps: where they fall, that the maps kept from frame to frame show what a new renderer would draw, and what happens
// when there is no room for all of them.
#include "SceneSupport.hpp"

#include <random>

namespace {
using namespace m2btest;
constexpr std::uint32_t wide = 160, high = 120;

r::MeshData cube() {
    r::MeshData m;
    for (int axis = 0; axis < 3; ++axis)
        for (const float side : {-1.f, 1.f}) {
            const auto first = std::uint32_t(m.positions.size());
            for (int k = 0; k < 4; ++k) {
                float p[3];
                p[axis] = side * .5f;
                p[(axis + 1) % 3] = ((k == 1 || k == 2) == (side > 0) ? .5f : -.5f);
                p[(axis + 2) % 3] = k >= 2 ? .5f : -.5f;
                float n[3]{};
                n[axis] = side;
                m.positions.push_back({p[0], p[1], p[2]}), m.normals.push_back({n[0], n[1], n[2]}), m.uvs.push_back({});
            }
            for (const auto i : {0u, 1u, 2u, 0u, 2u, 3u}) m.indices.push_back(first + i);
        }
    return m;
}

// A room of ten meters with boxes in it, and a camera in one corner.
struct Room {
    r::World world;
    r::Resources resources;
    rr::Options options;
    r::EntityHandle camera;
    r::MeshHandle box;
    r::MaterialHandle white;
    std::vector<r::EntityHandle> boxes;
    std::uint64_t frames = 0;

    Room() {
        ok(r::install(world));
        camera = value(world.create());
        ok(world.add(camera, r::Lens{.fovY = 1.4f, .nearPlane = .05f, .farPlane = 40}));
        look({4.4f, 3.8f, 4.6f}, .8f, -.5f);
        auto tx = resources.begin();
        box = value(tx.mesh(cube(), "box"));
        r::MaterialData m;
        m.roughness = 1;
        white = value(tx.material(m, "white"));
        ok(tx.commit());
        for (int k = 0; k < 6; ++k) {
            const float side = k & 1 ? 5.25f : -5.25f;
            const auto on = [&](int axis, float yes, float no) { return k / 2 == axis ? yes : no; };
            put({on(0, side, 0), on(1, side, 0), on(2, side, 0)}, {on(0, .5f, 11), on(1, .5f, 11), on(2, .5f, 11)});
        }
        options.resources = &resources;
        options.clear = {0, 0, 0, 1};
        options.ambient = {0, 0, 0};
    }
    void look(r::Vec3 from, float yaw, float pitch) {
        const float sy = std::sin(yaw / 2), cy = std::cos(yaw / 2), sp = std::sin(pitch / 2), cp = std::cos(pitch / 2);
        ok(world.setTransform(camera, {from, {cy * sp, sy * cp, -sy * sp, cy * cp}, {1, 1, 1}}));
    }
    r::EntityHandle put(r::Vec3 at, r::Vec3 size) {
        const auto e = value(world.create());
        ok(world.setTransform(e, {at, {}, size}));
        ok(world.add(e, makeInst(box, white)));
        boxes.push_back(e);
        return e;
    }
    r::EntityHandle lamp(r::Vec3 at, r::Light light) {
        const auto e = value(world.create());
        ok(world.setTransform(e, {at, {}, {1, 1, 1}}));
        ok(world.add(e, light));
        return e;
    }
};

bool between(r::Vec3 a, r::Vec3 b, const r::Bounds& box) {
    float from = 0, to = 1;
    for (int i = 0; i < 3; ++i) {
        const float o = (&a.x)[i], d = (&b.x)[i] - o, low = (&box.low.x)[i], high_ = (&box.high.x)[i];
        if (std::abs(d) < 1e-9f) {
            if (o < low || o > high_) return false;
            continue;
        }
        const float x = (low - o) / d, y = (high_ - o) / d;
        from = std::max(from, std::min(x, y)), to = std::min(to, std::max(x, y));
    }
    return from < to;
}

// Every pixel is dark where a box is between the surface and the lamp, and bright where there is none.
void testPlaces(Device& dev, rr::Materials& materials) {
    for (const auto kind : {r::LightKind::Point, r::LightKind::Spot, r::LightKind::Directional}) {
        std::size_t lit = 0, dark = 0, wrong = 0;
        for (int turn = 0; turn < 6; ++turn) {
            Room room;
            std::mt19937 random(turn + 1);
            const auto pick = [&](float a, float b) { return a + (b - a) * float(random() % 10000) / 10000; };
            for (int i = 0; i < 14; ++i) room.put({pick(-4, 4), pick(-4, 4), pick(-4, 4)}, {pick(.3f, 1.5f), pick(.3f, 1.5f), pick(.3f, 1.5f)});
            room.look({(turn & 1 ? 1 : -1) * 4.5f, turn & 2 ? 4.5f : -4.5f, 4.5f}, (turn & 1 ? 1 : -1) * .75f, turn & 2 ? -.5f : .5f);
            r::Light light{.kind = kind, .intensity = 3, .range = 40, .inner = 1.2f, .outer = 1.25f, .castShadows = true};
            if (kind == r::LightKind::Directional)
                for (int k = 0; k < 6; ++k) room.world.find<r::MeshInstance>(room.boxes[k])->castShadows = false;
            const r::Vec3 at = turn < 3 ? r::Vec3{0, .2f, .1f} : r::Vec3{pick(-2, 2), pick(-2, 2), pick(-2, 2)};
            room.lamp(at, light);
            room.options.shadowDistance = 20;
            const auto drawn = renderFrame(dev, materials, room.world, room.resources, wide, high, room.options, 1);
            const auto frame = value(r::extract(room.world, room.resources, 1));
            const auto shadowed = [&](r::Vec3 p, r::Vec3 lampAt) {
                for (const auto& item : frame->items)
                    if (item.castShadows && between(p, lampAt, item.bounds)) return true;
                return false;
            };
            for (std::uint32_t y = 0; y < high; y += 2)
                for (std::uint32_t x = 0; x < wide; x += 2) {
                    const auto hit = frame->pick(0, (x + .5f) / wide * 2 - 1, 1 - (y + .5f) / high * 2, float(wide) / high);
                    if (!std::holds_alternative<r::Hit>(hit)) continue;
                    const auto& h = std::get<r::Hit>(hit);
                    const auto& b = frame->item(h.pick)->bounds;
                    r::Vec3 normal{};
                    float closest = 1e9f;
                    for (int i = 0; i < 3; ++i)
                        for (const float side : {-1.f, 1.f})
                            if (const float d = std::abs((&h.position.x)[i] - (&(side < 0 ? b.low : b.high).x)[i]); d < closest) closest = d, normal = {}, (&normal.x)[i] = side;
                    const auto p = h.position + normal * .02f;
                    const r::Vec3 source = kind == r::LightKind::Directional ? p + r::Vec3{0, 0, 50} : at;
                    auto l = source - p;
                    l = l * (1 / std::hypot(l.x, l.y, l.z));
                    const float facing = l.x * normal.x + l.y * normal.y + l.z * normal.z;
                    if (std::abs(facing) < .15f || (kind == r::LightKind::Spot && l.z < std::cos(1.1f))) continue;
                    // Only where a step of some centimeters makes no difference.
                    const bool expected = facing < 0 || shadowed(p, source);
                    bool edge = false;
                    for (int k = 0; k < 27 && !edge && facing > 0; ++k) {
                        const r::Vec3 o{.15f * float(k % 3 - 1), .15f * float(k / 3 % 3 - 1), .15f * float(k / 9 - 1)};
                        if (normal.x * o.x + normal.y * o.y + normal.z * o.z == 0) edge = shadowed(p + o, source) != expected;
                    }
                    if (edge) continue;
                    const int seen = pxAt(drawn.rgba, wide, x, y)[0];
                    ++(expected ? dark : lit);
                    wrong += expected ? seen > 8 : seen < 25;
                }
        }
        std::cout << "  " << r::kindName(kind) << ": " << lit << " lit, " << dark << " dark, " << wrong << " wrong\n";
        CHECK(lit > 3000 && dark > 500 && wrong * 500 < lit + dark);
    }
}

// Whatever happens in the room, the maps that were kept show the same as new ones.
void testKept(Device& dev, rr::Materials& materials) {
    Room room;
    for (int i = 0; i < 10; ++i) room.put({float(i % 5) - 2, float(i % 3) - 1, float(i % 4) - 2}, {.6f, .6f, .6f});
    std::vector<r::EntityHandle> lamps;
    for (int i = 0; i < 4; ++i)
        lamps.push_back(room.lamp({i * 2.f - 3, i % 2 ? 2.f : -2.f, 1}, {.kind = i == 3 ? r::LightKind::Spot : r::LightKind::Point, .color = {i == 0 ? 1.f : .3f, i == 1 ? 1.f : .3f, .5f}, .range = 7, .outer = .9f, .castShadows = true}));
    rr::GpuDevice gdev(dev);
    r::DeviceCache cache(gdev);
    rr::Renderer renderer(dev, gdev, cache, materials);
    room.options.lampShadowSize = 32;  // So that a map does not keep the size it had when its lamp was larger in the picture.
    std::size_t kept = 0;
    const auto compare = [&](const char* what) {
        rr::Stats stats;
        const auto frame = value(r::extract(room.world, room.resources, ++room.frames));
        ok(cache.prepare(*frame));
        const auto target = value(dev.createTexture({wide, high, Format::RGBA8Unorm, RenderTarget | CopySource, "kept"}));
        auto list = dev.commands();
        stats = value(renderer.draw(*frame, list, target, room.options));
        ok(dev.submit(std::move(list)));
        ok(dev.waitIdle());
        const auto a = value(dev.read(target));
        cache.complete(room.frames, room.resources);
        dev.destroy(target);
        const auto b = renderFrame(dev, materials, room.world, room.resources, wide, high, room.options, room.frames).rgba;
        int most = 0;
        for (std::size_t i = 0; i < a.size(); ++i) most = std::max(most, std::abs(int(a[i]) - int(b[i])));
        std::cout << "  " << what << ": " << stats.lampMaps << " maps drawn, differs by " << most << '\n';
        CHECK(most <= 1);
        kept = stats.lampMaps;
    };
    compare("first");
    CHECK(kept >= 19);
    compare("nothing new");
    CHECK(kept == 0);
    ok(room.world.setTransform(room.boxes[8], {{1.5f, -1.5f, .5f}, {}, {.6f, .6f, .6f}}));
    compare("a box moved");
    CHECK(kept > 0 && kept < 19);
    ok(room.world.setTransform(room.boxes[9], {{2.5f, 1.5f, -.5f}, {}, {1.6f, .2f, .6f}}));
    room.world.find<r::Light>(lamps[1])->range = 5;
    compare("a box moved and a lamp reaches less far");
    room.world.find<r::MeshInstance>(room.boxes[10])->castShadows = false;
    compare("a box without a shadow");
    CHECK(kept > 0);
    ok(room.world.destroy(room.boxes[11]));
    compare("a box is gone");
    CHECK(kept > 0);
    room.put({0, 0, 0}, {.4f, 1.4f, .4f});
    compare("a new box");
    CHECK(kept > 0);
    ok(room.world.destroy(lamps[0]));
    compare("a lamp is gone");
    lamps[0] = room.lamp({0, 1, 3}, {.kind = r::LightKind::Point, .range = 6, .castShadows = true});
    compare("a new lamp");
    ok(room.world.setTransform(lamps[2], {{.4f, -2.2f, 1.4f}, {}, {1, 1, 1}}));
    compare("a lamp moved");
    room.look({-4.4f, 3.8f, 4.6f}, -.8f, -.5f);
    compare("seen from elsewhere");
    {
        auto tx = room.resources.begin();
        auto mesh = cube();
        for (auto& p : mesh.positions) p.y *= 1.5f;
        ok(tx.replace(room.box, mesh));
        ok(tx.commit());
    }
    compare("another shape");
    CHECK(kept >= 13);
    room.options.shadowAtlas = 2048;
    compare("another atlas");
    // A list that never runs leaves nothing behind to rely on.
    {
        ok(room.world.setTransform(room.boxes[8], {{-1.5f, 1.5f, .5f}, {}, {.9f, .6f, .6f}}));
        const auto frame = value(r::extract(room.world, room.resources, ++room.frames));
        ok(cache.prepare(*frame));
        const auto target = value(dev.createTexture({wide, high, Format::RGBA8Unorm, RenderTarget | CopySource, "unused"}));
        auto list = dev.commands();
        (void)value(renderer.draw(*frame, list, target, room.options));
        dev.destroy(target);
    }
    compare("after a list that never ran");
}

// The atlas holds what fits, at smaller sizes, and says what is left.
void testRoom(Device& dev, rr::Materials& materials) {
    Room room;
    for (int i = 0; i < 24; ++i) room.lamp({float(i % 6) * 1.4f - 3.5f, float(i / 6) * 2 - 3, 0}, {.kind = r::LightKind::Point, .intensity = .3f, .range = 6, .castShadows = true});
    CHECK(renderFrame(dev, materials, room.world, room.resources, wide, high, room.options, 1).stats.limits.empty());
    room.options.shadowAtlas = 512;  // Room for 256 maps of 32 pixels.
    const auto tight = renderFrame(dev, materials, room.world, room.resources, wide, high, room.options, 2);
    CHECK(tight.stats.limits.empty() && tight.stats.lampMaps == 144);
    room.options.shadowAtlas = 256;
    const auto full = renderFrame(dev, materials, room.world, room.resources, wide, high, room.options, 3);
    CHECK(full.stats.lampMaps == 60 && full.stats.limits.size() == 1 && full.stats.limits[0].starts_with("14 lamps have no room"));
    room.options.shadowAtlas = 16;
    CHECK(refused([&] { renderFrame(dev, materials, room.world, room.resources, wide, high, room.options, 4); }).find("at least 32 pixels") != std::string::npos);
}

// A shader that moves its vertices moves their shadow, and nothing that casts none costs a map.
void testHook(Device& dev, rr::Materials& materials) {
    rr::ShaderSource s;
    s.name = "lamp_shift", s.mode = rr::ShaderMode::Hooks, s.hooks = rr::ShaderHook::Vertex;
    s.code = "void vertex(inout VertexInput v, DrawContext ctx) { v.position.x += 1.25; }";
    ok(materials.compile(s));
    std::array<std::vector<std::uint8_t>, 2> pictures;
    for (int k = 0; k < 2; ++k) {
        Room room;
        const auto box = room.put({k ? 0.f : 1.f, 0, 0}, {.8f, .8f, .8f});
        if (k) {
            auto tx = room.resources.begin();
            r::MaterialData m;
            m.roughness = 1, m.shader = "lamp_shift", m.displacementBounds = {2, 0, 0};
            room.world.find<r::MeshInstance>(box)->materials[0] = value(tx.material(m, "moves"));
            ok(tx.commit());
        }
        room.lamp({0, 1.5f, 1}, {.kind = r::LightKind::Point, .range = 12, .castShadows = true});
        pictures[k] = renderFrame(dev, materials, room.world, room.resources, wide, high, room.options, 1).rgba;
    }
    std::size_t differ = 0;
    for (std::size_t i = 0; i < pictures[0].size(); ++i) differ += std::abs(int(pictures[0][i]) - int(pictures[1][i])) > 2;
    std::cout << "  moved by a shader: " << differ << " of " << pictures[0].size() << " values differ\n";
    CHECK(differ * 1000 < pictures[0].size());
}

// The edge of a shadow is as wide as the light is large, and sharp for a light without size.
void testSoft(Device& dev, rr::Materials& materials) {
    for (const auto kind : {r::LightKind::Point, r::LightKind::Spot, r::LightKind::Directional}) {
        std::array<int, 3> between{};
        for (int k = 0; k < 3; ++k) {
            Room room;
            ok(room.world.destroy(room.boxes[5]));
            room.look({0, 0, 0}, 0, 0);
            room.put({-10, 0, -2.5f}, {20, 20, .01f});  // Its edge is before the middle of the wall.
            const float size = kind == r::LightKind::Directional ? .05f : .1f;
            room.lamp({0, 0, 0}, {.kind = kind, .range = 40, .inner = 1.2f, .outer = 1.3f, .castShadows = true, .radius = size * float(k)});
            room.options.shadowSamples = 64;
            room.options.shadowSize = room.options.lampShadowSize = 2048;
            room.options.shadowDistance = 8;
            // Seen from the side, past the box.
            room.look({3, 0, 1}, .4636f, 0);
            room.world.find<r::Lens>(room.camera)->fovY = .3f;
            const auto picture = renderFrame(dev, materials, room.world, room.resources, wide, high, room.options, 1).rgba;
            int lit = 0;
            for (std::uint32_t x = 0; x < wide; ++x) lit = std::max(lit, int(pxAt(picture, wide, x, high / 2)[0]));
            CHECK(lit > 100);
            for (std::uint32_t x = 0; x < wide; ++x) {
                const int v = pxAt(picture, wide, x, high / 2)[0];
                between[k] += v > lit / 4 && v < lit * 9 / 10;
            }
        }
        std::cout << "  edge of a " << r::kindName(kind) << " light: " << between[0] << ", " << between[1] << ", " << between[2] << " pixels\n";
        CHECK(between[0] <= 4 && between[1] > between[0] + 3 && between[2] > between[1] * 3 / 2);
    }
}

// Two suns cast two shadows, each only that of what it lights.
void testSuns(Device& dev, rr::Materials& materials) {
    const auto draw = [&](bool first, bool second) {
        Room room;
        for (int k = 0; k < 6; ++k) room.world.find<r::MeshInstance>(room.boxes[k])->castShadows = false;
        room.put({0, 1, -1}, {1.5f, 1.5f, 1.5f});
        const auto sun = [&](bool on, float yaw, r::Vec3 color) {
            const auto e = value(room.world.create());
            ok(room.world.setTransform(e, {{}, {0, std::sin(yaw / 2), 0, std::cos(yaw / 2)}, {1, 1, 1}}));
            ok(room.world.add(e, r::Light{.color = color, .intensity = on ? 1.f : 0.f, .castShadows = true}));
        };
        sun(first, .5f, {1, 0, 0}), sun(second, -.5f, {0, 1, 0});
        room.look({0, 1, 4}, 0, 0);
        room.options.shadowDistance = 15;
        return renderFrame(dev, materials, room.world, room.resources, wide, high, room.options, 1).rgba;
    };
    const auto one = draw(true, false), other = draw(false, true), both = draw(true, true);
    int most = 0, red = 0, green = 0;
    for (std::size_t i = 0; i < both.size(); i += 4) {
        most = std::max({most, std::abs(both[i] - one[i]), std::abs(both[i + 1] - other[i + 1])});
        red += both[i] > 60 && both[i + 1] < 5, green += both[i + 1] > 60 && both[i] < 5;
    }
    std::cout << "  two suns: differs by " << most << " from each alone, " << red << " and " << green << " pixels with one of them\n";
    CHECK(most <= 1 && red > 100 && green > 100);
}
}  // namespace

int main(int argc, char** argv) {
    return onEveryAdapter("ShadowTests", argc, argv, [](Device& dev, rr::Materials& materials) {
        testPlaces(dev, materials);
        testKept(dev, materials);
        testRoom(dev, materials);
        testHook(dev, materials);
        testSoft(dev, materials);
        testSuns(dev, materials);
    });
}
