// Meshes that bend on the GPU: their picture, shadows and picks are those of the same mesh bent beforehand, and what a joint
// moves is as smooth over the frames as what an entity moves.
#include "SmoothingTestSupport.hpp"
#include <haniya/render/Pose.hpp>

namespace {
using namespace smoothingtest;
namespace base = haniya::base;

constexpr int kRings = 12, kSides = 10;

// A tube along y that three joints bend, with a shape that makes it thick in the middle.
r::MeshData tube() {
    r::MeshData m;
    r::MeshMorph thick;
    thick.name = "thick";
    auto& skin = m.skin;
    skin.perVertex = 2;
    for (std::uint32_t j = 0; j < 3; ++j) skin.binds.push_back({j}), skin.binds.back().inverse.origin.y = -float(j);
    for (int ring = 0; ring <= kRings; ++ring)
        for (int side = 0; side < kSides; ++side) {
            const float up = 3.f * float(ring) / kRings, angle = 6.2831853f * float(side) / kSides, middle = std::max(0.f, 1 - std::abs(up - 1.5f));
            const base::Vec3 out{std::cos(angle), 0, std::sin(angle)};
            m.positions.push_back(out * .3f + base::Vec3{0, up, 0});
            m.normals.push_back(out);
            thick.positions.push_back(out * (.3f * middle));
            thick.normals.push_back({0, up < 1.5f ? -.3f * middle : .3f * middle, 0});
            const auto lower = std::uint16_t(std::min(int(up), 1));
            const float share = std::clamp(up - float(lower), 0.f, 1.f);
            for (const auto [joint, weight] : {std::pair{std::uint16_t(lower + (share > .5f)), std::max(share, 1 - share)}, {std::uint16_t(lower + (share <= .5f)), std::min(share, 1 - share)}})
                skin.joints.push_back(joint), skin.weights.push_back(weight);
        }
    for (std::uint32_t ring = 0; ring < kRings; ++ring)
        for (std::uint32_t side = 0; side < kSides; ++side) {
            const std::uint32_t a = ring * kSides + side, b = ring * kSides + (side + 1) % kSides;
            for (const auto i : {a, a + kSides, b, b, a + kSides, b + kSides}) m.indices.push_back(i);
        }
    m.morphs.push_back(std::move(thick));
    return m;
}

r::PoseData pose(float bend) {
    r::PoseData p;
    base::Affine at;
    for (int j = 0; j < 3; ++j) {
        p.joints.push_back(at);
        const auto turn = haniya::world::Transform{{0, 1, 0}, turned(bend), {1, 1, 1}}.matrix();
        at = at * turn;
    }
    p.morphs = {.8f};
    return p;
}

// The same by the rules of the shader, on the CPU.
r::MeshData bentBefore(const r::MeshData& mesh, const r::PoseData& p) {
    auto out = mesh;
    out.positions = r::bent(mesh, p);
    for (std::size_t v = 0; v < mesh.positions.size(); ++v) {
        base::Affine sum;
        sum.axis = {};
        for (std::size_t k = v * 2; k < v * 2 + 2; ++k) {
            const auto& bind = mesh.skin.binds[mesh.skin.joints[k]];
            const auto each = p.joints[bind.joint] * bind.inverse;
            for (std::size_t a = 0; a < 3; ++a) sum.axis[a] = sum.axis[a] + each.axis[a] * mesh.skin.weights[k];
        }
        const auto n = mesh.normals[v] + mesh.morphs[0].normals[v] * p.morphs[0];
        const auto turned = base::cross(sum.axis[1], sum.axis[2]) * n.x + base::cross(sum.axis[2], sum.axis[0]) * n.y + base::cross(sum.axis[0], sum.axis[1]) * n.z;
        out.normals[v] = turned * (1 / base::length(turned));
    }
    out.skin = {}, out.morphs.clear();
    return out;
}

// A floor and a sun that casts shadows on it.
struct Stage : Scene {
    r::MaterialHandle skin;
    Stage(Device& d, rr::Materials& m) : Scene(d, m) {
        r::Light sun;
        sun.kind = r::LightKind::Directional, sun.intensity = 2, sun.castShadows = true;
        const auto e = value(world.create());
        ok(world.setTransform(e, {{0, 0, 0}, base::axisAngle({1, 0, 0}, -.9f), {1, 1, 1}}));
        ok(world.add(e, sun));
        r::MaterialData grey, warm;
        grey.baseColor = {.6f, .6f, .6f, 1}, warm.baseColor = {.9f, .5f, .3f, 1}, warm.doubleSided = true;
        item(material(grey, "grey"), {{0, -1.5f, -1}, base::axisAngle({1, 0, 0}, -1.2f), {9, 6, 1}});
        skin = material(warm, "warm");
    }
    r::MeshHandle mesh(r::MeshData data) {
        auto tx = res.begin();
        const auto m = value(tx.mesh(std::move(data), "tube"));
        ok(tx.commit());
        return m;
    }
    r::EntityHandle place(r::MeshHandle m, haniya::world::Transform at, std::shared_ptr<const r::PoseData> p = {}) {
        const auto e = value(world.create());
        ok(world.setTransform(e, at));
        ok(world.add(e, makeInst(m, skin)));
        if (p) ok(world.add(e, r::Pose{std::move(p)}));
        return e;
    }
};

void testSame(Device& dev, rr::Materials& materials) {
    const auto mesh = tube();
    const auto now = pose(.55f);
    const haniya::world::Transform left{{-1.1f, -1.4f, 0}, turned(.1f), {.8f, .8f, .8f}}, right{{1.2f, -1.4f, .3f}, base::axisAngle({0, 1, 0}, 1.f), {.7f, .9f, .7f}};
    Stage bends(dev, materials), before(dev, materials), rest(dev, materials);
    const auto shared = std::make_shared<const r::PoseData>(now), other = std::make_shared<const r::PoseData>(pose(-.4f));
    const auto m = bends.mesh(mesh);  // One mesh in two poses.
    bends.place(m, left, shared), bends.place(m, right, other);
    before.place(before.mesh(bentBefore(mesh, *shared)), left), before.place(before.mesh(bentBefore(mesh, *other)), right);
    auto straight = mesh;
    straight.skin = {}, straight.morphs.clear();
    const auto s = rest.mesh(straight);
    rest.place(s, left), rest.place(s, right);

    for (const bool shadows : {true, false}) {
        auto look = with(1, false, false);
        look.shadows = shadows;
        const auto a = bends.draw(look), b = before.draw(look);
        std::cout << "bent before or by the GPU" << (shadows ? ", with shadows: " : ": ") << difference(a, b) << ", at rest " << difference(a, rest.draw(look)) << "\n";
        CHECK(difference(a, b) < .6 && difference(a, rest.draw(look)) > 8);
    }
    auto look = with(1, false, false), dark = look;
    dark.shadows = false;
    CHECK(difference(bends.draw(look), bends.draw(dark)) > 2);  // There are shadows to compare.

    const auto a = bends.ids(look), b = before.ids(look);
    std::size_t covered = 0, wrong = 0;
    for (std::size_t i = 0; i < a.size(); i += 4) {
        covered += a[i] > 1;
        wrong += std::memcmp(&a[i], &b[i], 4) != 0;
    }
    CHECK(covered > 500 && wrong <= 4);
}

// A joint that moves, and an entity that does: over the frames their pictures stay the same.
void testMotion(Device& dev, rr::Materials& materials) {
    const auto mesh = tube();
    const auto at = pose(.3f);
    Stage joints(dev, materials), entities(dev, materials);
    const auto one = joints.place(joints.mesh(mesh), {{0, -1.4f, 0}, {}, {1, 1, 1}}, std::make_shared<const r::PoseData>(at));
    const auto two = entities.place(entities.mesh(mesh), {{0, -1.4f, 0}, {}, {1, 1, 1}}, std::make_shared<const r::PoseData>(at));
    const auto look = with(1, true, false);
    Image a, b, still;
    for (int i = 0; i < 12; ++i) {
        const float x = .06f * float(i);
        auto moved = at;
        for (auto& j : moved.joints) j.origin.x += x;
        joints.world.find<r::Pose>(one)->data = std::make_shared<const r::PoseData>(moved);
        ok(entities.world.setTransform(two, {{x, -1.4f, 0}, {}, {1, 1, 1}}));
        a = joints.draw(look), b = entities.draw(look);
    }
    const auto sharp = entities.reference(look);
    std::cout << "moved by joints or as a whole: " << difference(a, b) << ", from the sharp picture " << difference(a, sharp) << " and " << difference(b, sharp) << "\n";
    CHECK(difference(a, b) < .6);
}
}  // namespace

int main(int argc, char** argv) {
    return run(argc, argv, "BendTests", [](Device& device, rr::Materials& materials) {
        testSame(device, materials);
        testMotion(device, materials);
    });
}
