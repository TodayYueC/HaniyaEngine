// Skeletons, weights, shapes and animations: one character as Blender wrote it in three formats, .glb and back, and small
// files put together by hand.
#include "ModelSupport.hpp"
#include <haniya/render/Pose.hpp>
#include <iostream>

namespace {
using namespace modeltest;
using content::Track;
fs::path folder;

const content::Clip& clipOf(const ModelAsset& m, const std::string& name) {
    for (const auto& c : m.clips) if (c.name == name || c.name.ends_with("|" + name)) return c;
    std::string all;
    for (const auto& c : m.clips) all += " " + c.name;
    throw std::runtime_error("no clip " + name + ", only" + all);
}
std::uint32_t jointOf(const ModelAsset& m, std::string name) {
    for (std::uint32_t i = 0; i < m.rig.joints.size(); ++i) if (m.rig.joints[i].name == name) return i;
    throw std::runtime_error("no joint " + name);
}
render::PoseData poseAt(const ModelAsset& m, const content::Clip& clip, float time) {
    std::vector<world::Transform> local;
    for (const auto& j : m.rig.joints) local.push_back(j.rest);
    render::PoseData out{{}, m.rig.morphRest};
    for (const auto& t : clip.tracks) {
        float v[4];
        content::sample(t, time, v);
        if (t.of == Track::Of::Position) local[t.index].position = {v[0], v[1], v[2]};
        else if (t.of == Track::Of::Scale) local[t.index].scale = {v[0], v[1], v[2]};
        else if (t.of == Track::Of::Rotation) local[t.index].rotation = {v[0], v[1], v[2], v[3]};
        else out.morphs[t.index] = v[0];
    }
    for (std::size_t i = 0; i < local.size(); ++i) {
        const auto parent = m.rig.joints[i].parent;
        out.joints.push_back((parent < 0 ? m.rig.base : out.joints[std::size_t(parent)]) * local[i].matrix());
    }
    return out;
}
// Centre and size of all bent meshes.
Shape bentShape(const ModelAsset& m, const render::PoseData& pose) {
    Shape out;
    for (const auto& mesh : m.meshes) {
        const auto p = render::bent(mesh.data, pose);
        for (std::size_t k = 0; k < mesh.data.indices.size(); k += 3) {
            const auto a = p[mesh.data.indices[k]], b = p[mesh.data.indices[k + 1]], c = p[mesh.data.indices[k + 2]];
            const float area = base::length(base::cross(b - a, c - a)) / 2;
            out.area += area;
            for (const auto& q : {a, b, c}) {
                out.centre = out.centre + q * (area / 3);
                out.low = {std::min(out.low.x, q.x), std::min(out.low.y, q.y), std::min(out.low.z, q.z)}, out.high = {std::max(out.high.x, q.x), std::max(out.high.y, q.y), std::max(out.high.z, q.z)};
            }
        }
    }
    out.centre = out.centre * float(1 / out.area);
    return out;
}

void walker() {
    std::vector<Read> all;
    for (const char* name : {"walker.glb", "walker.fbx", "walker.dae"}) {
        all.push_back(good(name, {{name, slurp(folder / "models" / name)}}));
        const auto& m = all.back().model;
        for (const auto& l : all.back().losses) std::cout << name << ": " << l.where << ": " << l.what << '\n';
        check(all.back().losses.empty(), std::string(name) + ": nothing is lost");
        check(m.clips.size() == 3 && m.rig.morphs == std::vector<std::string>{"Blink"}, std::string(name) + ": three clips and a shape");
        const auto still = shapeOf(m), rest = bentShape(m, restPose(m.rig));
        check(near(still.low, rest.low, 1e-3f) && near(still.high, rest.high, 1e-3f) && still.high.y - still.low.y > 1.75f && still.high.y < 1.95f,
              std::string(name) + ": at rest it is as tall as it looks: " + say(still.low) + ", " + say(still.high) + "; " + say(rest.low) + ", " + say(rest.high));
        std::size_t vertices = 0;
        for (const auto& mesh : m.meshes) vertices += mesh.data.positions.size(), check(!mesh.data.skin.empty() && mesh.data.skin.perVertex <= 4, "a skin");
        check(vertices < 5000, std::string(name) + ": vertices stay joined, " + std::to_string(vertices));
    }
    for (const char* clip : {"Walk", "Idle", "Wave"})
        for (const float share : {0.f, .13f, .4f, .77f, 1.f}) {
            const auto& a = all[0].model;
            const auto& first = clipOf(a, clip);
            const auto pose = poseAt(a, first, share * first.seconds);
            const auto shape = bentShape(a, pose);
            for (std::size_t i = 1; i < all.size(); ++i) {
                const auto& b = all[i].model;
                const auto& other = clipOf(b, clip);
                const auto what = std::string(i == 1 ? "FBX " : "COLLADA ") + clip + " at " + std::to_string(share);
                check(near(first.seconds, other.seconds, 2e-3f), what + ": as long, " + std::to_string(first.seconds) + " and " + std::to_string(other.seconds));
                const auto same = poseAt(b, other, share * other.seconds);
                for (const char* joint : {"Root", "Hips", "Head", "Hand.R", "Foot.L", "Toe.R"}) {
                    const auto x = pose.joints[jointOf(a, joint)].origin, y = same.joints[jointOf(b, joint)].origin;
                    check(near(x, y, 2e-3f), what + ": " + joint + " is at " + say(y) + ", not " + say(x));
                }
                const auto s = bentShape(b, same);
                check(near(shape.low, s.low, 3e-3f) && near(shape.high, s.high, 3e-3f) && near(shape.centre, s.centre, 2e-3f), what + ": bends alike: " + say(s.low) + ", " + say(s.high) + " and " + say(shape.low) + ", " + say(shape.high) + "; around " + say(s.centre) + " and " + say(shape.centre) + ", " + std::to_string(s.area) + " and " + std::to_string(shape.area));
            }
        }
    // While a foot stands, the root moves over it.
    const auto& m = all[0].model;
    const auto& walk = clipOf(m, "Walk");
    const auto foot = jointOf(m, "Foot.L"), root = jointOf(m, "Root");
    const auto a = poseAt(m, walk, .1f), b = poseAt(m, walk, .4f);
    check(near(a.joints[foot].origin, b.joints[foot].origin, 5e-3f) && near(b.joints[root].origin.z - a.joints[root].origin.z, .36f, 5e-3f), "the foot stands still at " + say(a.joints[foot].origin) + " and " + say(b.joints[foot].origin));
    auto blink = restPose(m.rig);
    blink.morphs[0] = 1;
    double moved = 0;
    for (const auto& mesh : m.meshes) {
        const auto open = render::bent(mesh.data, restPose(m.rig)), closed = render::bent(mesh.data, blink);
        for (std::size_t i = 0; i < open.size(); ++i) moved = std::max(moved, double(base::length(open[i] - closed[i])));
    }
    check(near(float(moved), .032f, 1e-3f), "the shape moves the brow by 3 cm: " + std::to_string(moved));

    // Larger, on the ground, and out to .glb and back.
    const auto big = good("walker.glb", {{"walker.glb", slurp(folder / "models/walker.glb")}}, {{"scale", "2"}, {"origin", "bottom"}});
    check(near(bentShape(big.model, restPose(big.model.rig)).high.y, big.model.facts.bounds.high.y, 1e-3f) && near(big.model.facts.bounds.low.y, 0) && big.model.facts.bounds.high.y > 3.5f, "scale and origin go for the pose as well");
    for (const auto* from : std::initializer_list<const ModelAsset*>{&all[0].model, &all[1].model, &big.model}) {
        std::vector<content::Loss> losses;
        const auto written = importers::writeGlb(*from, losses);
        check(std::holds_alternative<std::vector<std::uint8_t>>(written) && losses.empty(), "written");
        const auto& bytes = std::get<0>(written);
        const auto back = good("back.glb", {{"back.glb", std::string(bytes.begin(), bytes.end())}});
        for (const auto& l : back.losses) throw std::runtime_error("back: " + l.where + ": " + l.what);
        if (from == &all[0].model) {
            check(back.model.rig.base == from->rig.base && back.model.rig.morphs == from->rig.morphs && back.model.rig.morphRest == from->rig.morphRest, "a .glb keeps shapes");
            for (std::size_t i = 0; i < from->rig.joints.size(); ++i) {
                const auto &x = from->rig.joints[i], &y = back.model.rig.joints[i];
                check(x == y, "a .glb keeps joint " + x.name + " as " + y.name + ": " + std::to_string(x.rest.rotation.x - y.rest.rotation.x) + " " + say(x.rest.position - y.rest.position) + " " + say(x.rest.scale - y.rest.scale));
            }
            for (std::size_t i = 0; i < from->clips.size(); ++i) {
                const auto &x = from->clips[i], &y = back.model.clips[i];
                check(x.name == y.name && x.seconds == y.seconds && x.tracks.size() == y.tracks.size(), "a .glb keeps clip " + x.name);
                for (std::size_t k = 0; k < x.tracks.size(); ++k) check(x.tracks[k] == y.tracks[k], "a .glb keeps track " + std::to_string(k) + " of " + x.name);
            }
            for (std::size_t i = 0; i < from->meshes.size(); ++i) check(back.model.meshes[i].data == from->meshes[i].data, "a .glb keeps skins and shapes of " + from->meshes[i].key);
        }
        for (const char* clip : {"Walk", "Wave"}) {
            const auto x = bentShape(*from, poseAt(*from, clipOf(*from, clip), .3f)), y = bentShape(back.model, poseAt(back.model, clipOf(back.model, clip), .3f));
            check(near(x.low, y.low, 1e-4f) && near(x.high, y.high, 1e-4f) && near(x.centre, y.centre, 1e-4f), "a .glb bends as before: " + say(x.high) + ", " + say(y.high));
        }
    }
}

const std::string square = raw<float>({0, 0, 0, 1, 0, 0, 1, 1, 0, 0, 1, 0});
void small() {
    Buffer b;
    b.add(square, 4, 5126, "VEC3", R"(,"min":[0,0,0],"max":[1,1,0])");
    b.add(raw<std::uint16_t>({0, 1, 2, 0, 2, 3}), 6, 5123, "SCALAR");
    b.add(raw<float>({0, 0, 0, 0, 0, 0, 0, 0, 2, 0, 0, 0}), 4, 5126, "VEC3", R"(,"min":[0,0,0],"max":[0,0,2])");
    b.add(raw<float>({0, 1, 2}), 3, 5126, "SCALAR", R"(,"min":[0],"max":[2])");
    b.add(raw<float>({0, 0, 0, 1, 0, 0}), 6, 5126, "SCALAR");
    b.add(raw<float>({0, 1, 0, 3, 0, 0}), 6, 5126, "SCALAR");
    b.add(raw<float>({0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 2, 0, 0, 0, 0, 0, 0, 0, 0}), 9, 5126, "VEC3");
    const std::string shapes = R"("meshes":[{"name":"face","weights":[0.5,0],"extras":{"targetNames":["smile","frown"]},"primitives":[{"attributes":{"POSITION":0},"indices":1,"targets":[{"POSITION":2},{"POSITION":2}]}]},
        {"name":"teeth","weights":[0.5,0],"extras":{"targetNames":["smile","frown"]},"primitives":[{"attributes":{"POSITION":0},"indices":1,"targets":[{"POSITION":2},{"POSITION":2}]}]}],
        "nodes":[{"name":"a","mesh":0},{"name":"b","mesh":1},{"name":"lid"}],"scenes":[{"nodes":[0,1,2]}],
        "animations":[{"name":"talk","samplers":[{"input":3,"output":4},{"input":3,"output":5},{"input":3,"output":6,"interpolation":"CUBICSPLINE"}],
            "channels":[{"sampler":0,"target":{"node":0,"path":"weights"}},{"sampler":1,"target":{"node":1,"path":"weights"}},{"sampler":2,"target":{"node":2,"path":"translation"}}]}])";
    const auto read = good("face.gltf", {{"face.gltf", b.embedded(shapes)}});
    const auto& m = read.model;
    // Both meshes smile alike, but frown in their own ways.
    check(m.rig.morphs == std::vector<std::string>{"smile", "frown", "teeth/frown"} && m.rig.morphRest[0] == .5f && m.meshes[1].data.morphs[0].channel == 0, "shapes that move differently stay apart");
    const auto half = poseAt(m, m.clips.at(0), .5f);
    check(near(half.morphs[0], 0) && near(half.morphs[1], .5f) && near(half.morphs[2], 2), "their own weights: " + std::to_string(half.morphs[2]));
    // By the formula of glTF halfway: half of the value 1, and (s^3 - s^2) = -1/8 of the slope 1 that arrives.
    check(m.rig.joints.size() == 1 && near(half.joints[0].origin, {.375f, 0, 0}), "a cubic track of a node: " + say(half.joints[0].origin));
    const auto p = render::bent(m.meshes[0].data, restPose(m.rig));
    check(near(p[2], {1, 1, 1}) && near(p[1], {1, 0, 0}), "half a smile");

    // Weights that do not add up, a vertex without any, and joints that do not exist.
    Buffer s;
    s.add(square, 4, 5126, "VEC3", R"(,"min":[0,0,0],"max":[1,1,0])");
    s.add(raw<std::uint16_t>({0, 1, 2, 0, 2, 3}), 6, 5123, "SCALAR");
    s.add(raw<std::uint8_t>({0, 1, 0, 0, 1, 0, 0, 0, 1, 1, 0, 0, 0, 0, 0, 0}), 4, 5121, "VEC4");
    s.add(raw<float>({1, 1, 0, 0, 3, 0, 0, 0, .25f, .25f, 0, 0, 0, 0, 0, 0}), 4, 5126, "VEC4");
    const auto skin = [&](const std::string& joints) {
        return R"("meshes":[{"primitives":[{"attributes":{"POSITION":0,"JOINTS_0":2,"WEIGHTS_0":3},"indices":1}]}],"skins":[{"joints":[)" + joints + R"(]}],
            "nodes":[{"mesh":0,"skin":0,"translation":[9,9,9]},{"name":"one","children":[2]},{"name":"two","translation":[0,0,1]}],"scenes":[{"nodes":[0,1]}])";
    };
    const auto bent = good("s.gltf", {{"s.gltf", s.embedded(skin("1,2"))}});
    const auto& data = bent.model.meshes.at(0).data.skin;
    check(bent.lost("1 vertices have no joint") && data.perVertex == 2 && near(data.weights[0], .5f) && near(data.weights[2], 1) && data.binds.size() == 2, "weights add up to 1");
    bad(import("s.gltf", {{"s.gltf", s.embedded(skin("1"))}}), ErrorCode::OutOfRange, "names joint 1 of 1", "a joint that does not exist");
}
}

int main(int argc, char** argv) try {
    folder = argc > 1 ? argv[1] : "Tests/Fixtures/Formats";
    walker();
    small();
    std::cout << "Rigs passed\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr << "Rigs: " << e.what() << '\n';
    return 1;
}
