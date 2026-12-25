// Skins, morphs and animations of COLLADA. Its nodes are moved by elements such as <rotate>, which follow each other; the
// engine's joints have one rotation, scale and position, so animations of these elements are worked out together.
#include "Dae.hpp"
#include <algorithm>
#include <charconv>
#include <cmath>

namespace haniya::formats::dae {
namespace {
using content::Clip;
using content::Track;

struct Curve {
    enum class Way : std::uint8_t { Linear, Step, Bezier };
    std::vector<float> times;
    Stream values, in, out;
    std::vector<Way> ways;
    // Which numbers of the element it moves; by default all from the first on.
    std::vector<std::size_t> to;

    std::size_t before(float time) const { return std::size_t(std::max<std::ptrdiff_t>(1, std::upper_bound(times.begin(), times.end(), time) - times.begin())) - 1; }
    float at(float time, std::size_t part) const {
        const auto i = before(time);
        const float a = values.at(i, part);
        if (i + 1 >= times.size() || time <= times[i] || ways[i] == Way::Step) return a;
        const float b = values.at(i + 1, part), t0 = times[i], t1 = times[i + 1];
        if (ways[i] == Way::Linear) return a + (b - a) * ((time - t0) / (t1 - t0));
        // Handles are pairs of a time and a value for each number, or in old files only values, a third of the way apart.
        const bool pairs = out.parts.size() >= 2 * values.parts.size();
        const float x1 = pairs ? std::clamp(out.at(i, part * 2), t0, t1) : t0 + (t1 - t0) / 3, y1 = pairs ? out.at(i, part * 2 + 1) : out.at(i, part);
        const float x2 = pairs ? std::clamp(in.at(i + 1, part * 2), t0, t1) : t1 - (t1 - t0) / 3, y2 = pairs ? in.at(i + 1, part * 2 + 1) : in.at(i + 1, part);
        const auto bezier = [](float p0, float p1, float p2, float p3, float s) { const float r = 1 - s; return r * r * r * p0 + 3 * r * r * s * p1 + 3 * r * s * s * p2 + s * s * s * p3; };
        float low = 0, high = 1;
        for (int k = 0; k < 24; ++k) (bezier(t0, x1, x2, t1, (low + high) / 2) < time ? low : high) = (low + high) / 2;
        return bezier(a, y1, y2, b, (low + high) / 2);
    }
};

struct Builder {
    ModelAsset& model;
    const File& file;
    const Places& places;
    float meters;
    const Settings& settings;
    std::vector<Loss>& losses;
    std::map<Node, std::map<Node, std::vector<Curve>>> moved{};     // By node: its elements and what moves them.
    std::map<Node, std::vector<std::pair<std::size_t, Curve>>> weighed{};  // By morph: which weight.
    std::set<std::string> said{};

    void lose(const std::string& where, std::string what) { if (said.insert(what).second) losses.push_back({where, std::move(what)}); }

    std::optional<Curve> curve(Node sampler) {
        Curve c;
        const auto input = inputOf(file, sampler, "INPUT"), output = inputOf(file, sampler, "OUTPUT");
        if (!input || !output) fail(ErrorCode::Corrupt, file.at(sampler), "a sampler needs INPUT and OUTPUT");
        const auto times = readStream(file, input);
        c.values = readStream(file, output);
        if (!times.count) return {};
        if (c.values.count < times.count) fail(ErrorCode::OutOfRange, file.at(sampler), "has fewer values than times");
        for (std::size_t i = 0; i < times.count; ++i) {
            c.times.push_back(times.at(i, 0));
            if (i && c.times[i] < c.times[i - 1]) fail(ErrorCode::Corrupt, file.at(sampler), "the times of an animation must grow");
        }
        if (const auto in = inputOf(file, sampler, "IN_TANGENT")) c.in = readStream(file, in);
        if (const auto out = inputOf(file, sampler, "OUT_TANGENT")) c.out = readStream(file, out);
        const bool handles = c.in.count >= times.count && c.out.count >= times.count;
        c.ways.assign(times.count, Curve::Way::Linear);
        if (const auto ways = inputOf(file, sampler, "INTERPOLATION")) {
            const auto names = file.names(ways.child("Name_array"));
            for (std::size_t i = 0; i < std::min(names.size(), times.count); ++i) {
                if (names[i] == "STEP") c.ways[i] = Curve::Way::Step;
                else if (names[i] == "BEZIER" && handles) c.ways[i] = Curve::Way::Bezier;
                else if (names[i] != "LINEAR") lose(file.at(sampler), "keys of the kind " + names[i] + " are joined by straight lines");
            }
        }
        return c;
    }

    // "node/element.ANGLE", "node/element(3)" or "morph-weights(0)".
    void channel(Node from, Curve c) {
        const std::string target = from.attribute("target").value();
        const auto slash = target.find('/');
        auto tail = target.substr(slash == target.npos ? 0 : target.find_last_of('/') + 1);
        std::vector<std::size_t> index;
        std::string member;
        if (const auto open = tail.find('('); open != tail.npos) {
            for (auto at = open; at != tail.npos && at < tail.size(); at = tail.find('(', at + 1)) {
                std::size_t n = 0;
                std::from_chars(tail.data() + at + 1, tail.data() + tail.size(), n);
                index.push_back(n);
            }
            tail.resize(open);
        } else if (const auto dot = tail.find_last_of('.'); dot != tail.npos) {
            member = tail.substr(dot + 1), tail.resize(dot);
        }
        const auto thing = file.seek("#" + (slash == target.npos ? tail : target.substr(0, slash)));
        if (!thing) return lose(file.at(from), "moves '" + target + "', which is not in the file");
        if (std::string_view(thing.name()) != "node") {
            for (const auto& bent : places.meshes) {
                if (!bent.morph) continue;
                const auto weights = inputOf(file, bent.morph.child("targets"), "MORPH_WEIGHT");
                if (thing != bent.morph.parent() && thing != weights && thing.parent() != weights) continue;
                if (index.empty()) for (std::size_t i = 0; i < c.values.parts.size(); ++i) {
                    c.to = {i};
                    weighed[bent.morph].emplace_back(i, c);
                } else c.to = {0}, weighed[bent.morph].emplace_back(index[0], std::move(c));
                return;
            }
            return lose(file.at(from), "animations of <" + std::string(thing.name()) + "> are left out");
        }
        Node element;
        for (const auto each : thing.children()) if (tail == each.attribute("sid").value()) element = each;
        if (!element) return lose(file.at(from), "moves '" + target + "', which is not in the file");
        const std::string_view kind = element.name();
        if (kind != "matrix" && kind != "translate" && kind != "rotate" && kind != "scale" && kind != "lookat" && kind != "skew") return lose(file.at(from), "animations of <" + std::string(kind) + "> are left out");
        const auto size = file.numbers(element).size();
        if (!index.empty()) c.to = {index.size() > 1 ? index[0] + 4 * index[1] : index[0]};
        else if (!member.empty()) c.to = {member == "X" ? 0u : member == "Y" ? 1u : member == "Z" ? 2u : member == "ANGLE" ? std::size_t(kind == "skew" ? 0 : 3) : SIZE_MAX};
        else for (std::size_t i = 0; i < std::min(size, c.values.parts.size()); ++i) c.to.push_back(i);
        for (const auto i : c.to) if (i >= size) return lose(file.at(from), "moves '" + target + "', which is not in the file");
        moved[thing][element].push_back(std::move(c));
    }

    void read(Node animation) {
        for (const auto each : animation.children("animation")) read(each);
        for (const auto each : animation.children("channel"))
            if (auto c = curve(file.find(each.attribute("source").value(), each))) channel(each, std::move(*c));
    }

    // The moments between which everything goes in a straight line, near enough.
    static std::vector<float> moments(const std::vector<const Curve*>& curves, bool turns, float start, float end) {
        std::vector<float> keys{start};
        for (const auto* c : curves) for (const float t : c->times) if (t > start && t < end) keys.push_back(t);
        keys.push_back(end);
        std::sort(keys.begin(), keys.end());
        keys.erase(std::unique(keys.begin(), keys.end()), keys.end());
        std::vector<float> out;
        for (std::size_t i = 0; i < keys.size(); ++i) {
            if (i) {
                const float a = keys[i - 1], b = keys[i];
                bool bent = turns, jumps = false;
                for (const auto* c : curves) {
                    const auto way = c->ways[c->before(a)];
                    const bool inside = a >= c->times.front() && a < c->times.back();
                    bent |= inside && way == Curve::Way::Bezier, jumps |= inside && way == Curve::Way::Step;
                }
                const int pieces = bent ? std::max(1, int(std::ceil((b - a) * 30 - 1e-3f))) : 1;
                for (int k = 1; k < pieces; ++k) out.push_back(a + (b - a) * float(k) / float(pieces));
                if (jumps && b - .001f > (out.empty() ? a : out.back())) out.push_back(b - .001f);
            }
            out.push_back(keys[i]);
        }
        return out;
    }

    void clip(const std::string& name, std::optional<std::pair<float, float>> range) {
        float start = 0, end = 0;
        const auto reach = [&](const Curve& c) { end = std::max(end, c.times.back()); };
        for (const auto& [node, elements] : moved) for (const auto& [element, curves] : elements) for (const auto& c : curves) reach(c);
        for (const auto& [morph, list] : weighed) for (const auto& [i, c] : list) reach(c);
        if (range) start = range->first, end = range->second;
        Clip out{name, end - start, {}};
        for (const auto& [node, elements] : moved) {
            const auto at = places.nodes.find(node);
            if (at == places.nodes.end()) continue;
            std::vector<const Curve*> curves;
            std::size_t turning = 0;
            Values values;
            for (const auto& [element, list] : elements) {
                turning += std::string_view(element.name()) == "rotate";
                values[element] = file.numbers(element);
                for (const auto& c : list) curves.push_back(&c);
            }
            const auto times = moments(curves, turning > 0, start, end);
            afford(settings, file.at(node), double(times.size()) * 44);
            for (const auto& place : at->second) {
                const auto joint = std::uint32_t(model.nodes[std::size_t(place.node)].joint);
                Track p{Track::Of::Position, Track::Between::Linear, joint, {}, {}}, r{Track::Of::Rotation, Track::Between::Linear, joint, {}, {}}, s{Track::Of::Scale, Track::Between::Linear, joint, {}, {}};
                for (const float time : times) {
                    for (const auto& [element, list] : elements)
                        for (const auto& c : list) for (std::size_t i = 0; i < c.to.size(); ++i) values[element][c.to[i]] = c.at(time, i);
                    const auto t = content::nearest(place.before * places.transform(node, values));
                    for (auto* track : {&p, &r, &s}) track->times.push_back(time - start);
                    p.values.insert(p.values.end(), {t.position.x, t.position.y, t.position.z});
                    r.values.insert(r.values.end(), {t.rotation.x, t.rotation.y, t.rotation.z, t.rotation.w});
                    s.values.insert(s.values.end(), {t.scale.x, t.scale.y, t.scale.z});
                }
                for (auto* track : {&p, &r, &s}) keep(out, std::move(*track));
            }
        }
        for (const auto& [morph, list] : weighed)
            for (const auto& [i, c] : list) {
                const auto first = shapes.find(morph);
                if (first == shapes.end() || i >= first->second.second) continue;
                Track t{Track::Of::Morph, Track::Between::Linear, std::uint32_t(first->second.first + i), {}, {}};
                for (const float time : moments({&c}, false, start, end)) t.times.push_back(time - start), t.values.push_back(c.at(time, c.to[0]));
                keep(out, std::move(t));
            }
        if (!out.tracks.empty()) model.clips.push_back(std::move(out));
    }
    // Leaves out keys that say what the ones around them say.
    static void keep(Clip& to, Track t) {
        const auto w = t.width();
        const auto same = [&](std::size_t a, std::size_t b) { return std::equal(t.values.begin() + std::ptrdiff_t(a * w), t.values.begin() + std::ptrdiff_t((a + 1) * w), t.values.begin() + std::ptrdiff_t(b * w)); };
        Track out{t.of, t.between, t.index, {}, {}};
        for (std::size_t i = 0; i < t.times.size(); ++i) {
            if (i && same(i - 1, i) && (i + 1 == t.times.size() || same(i, i + 1))) continue;
            out.times.push_back(t.times[i]);
            out.values.insert(out.values.end(), t.values.begin() + std::ptrdiff_t(i * w), t.values.begin() + std::ptrdiff_t((i + 1) * w));
        }
        to.tracks.push_back(std::move(out));
    }

    std::map<Node, std::pair<std::size_t, std::size_t>> shapes{};  // By morph: its first channel, and how many.
    void run() {
        std::vector<std::string> owners;
        for (const auto& bent : places.meshes) {
            if (!bent.morph) continue;
            const auto targets = bent.morph.child("targets");
            const auto list = inputOf(file, targets, "MORPH_TARGET"), weights = inputOf(file, targets, "MORPH_WEIGHT");
            const auto names = file.names(list.child("IDREF_array") ? list.child("IDREF_array") : list.child("Name_array"));
            const auto rest = weights ? readStream(file, weights) : Stream{};
            const auto [it, added] = shapes.try_emplace(bent.morph, model.rig.morphs.size(), names.size());
            for (std::size_t i = 0; added && i < names.size(); ++i) {
                const auto shape = file.seek("#" + names[i]);
                model.rig.morphs.push_back(shape ? nameOf(shape) : names[i]);
                model.rig.morphRest.push_back(i < rest.count ? rest.at(i, 0) : 0);
                owners.push_back(bent.parts.empty() ? names[i] : model.meshes[bent.parts[0]].key.substr(5));
            }
            for (const auto part : bent.parts)
                for (auto& m : model.meshes[part].data.morphs) m.channel += std::uint32_t(it->second.first);
        }
        for (const auto library : file.root().children("library_animations"))
            for (const auto animation : library.children("animation")) read(animation);

        std::vector<bool> wanted(model.nodes.size());
        std::vector<world::Transform> rest(model.nodes.size());
        for (std::size_t i = 0; i < rest.size(); ++i) rest[i] = content::nearest(model.nodes[i].local);
        const auto want = [&](Node node) {
            const auto it = places.nodes.find(node);
            if (it != places.nodes.end()) for (const auto& place : it->second) wanted[std::size_t(place.node)] = true;
            return it != places.nodes.end();
        };
        for (const auto& [node, unused] : moved) want(node);
        for (const auto& bent : places.meshes) for (const auto joint : bent.joints) want(joint);
        for (std::size_t i = 0; i < rest.size(); ++i)
            if (wanted[i] && !world::Transform::decompose(model.nodes[i].local)) losses.push_back({model.nodes[i].key, "is sheared, which a joint cannot be"});
        addJoints(model, std::move(wanted), rest);
        for (const auto& bent : places.meshes) if (bent.skin) for (const auto part : bent.parts) bind(bent, model.meshes[part]);

        if (!moved.empty() || !weighed.empty()) {
            bool any = false;
            for (const auto library : file.root().children("library_animation_clips"))
                for (const auto each : library.children("animation_clip")) {
                    const float start = each.attribute("start").as_float(0), end = each.attribute("end").as_float(0);
                    if (!(end > start)) continue;
                    clip(nameOf(each), std::pair{start, end});
                    any = true;
                }
            if (!any) clip("animation", {});
        }
        joinShapes(model, owners);
        settleSkins(model);
        dropJointNodes(model);
    }

    void bind(const Places::Bent& bent, MeshAsset& to) {
        auto& skin = to.data.skin;
        if (skin.joints.empty()) return;
        const auto inverse = readStream(file, inputOf(file, bent.skin.child("joints"), "INV_BIND_MATRIX"));
        const auto matrix = [&](const auto& v) {  // Rows, one after another.
            base::Affine m;
            for (std::size_t k = 0; k < 3; ++k) m.axis[k] = {v(k), v(4 + k), v(8 + k)};
            m.origin = base::Vec3{v(3), v(7), v(11)} * meters;
            return m;
        };
        base::Affine shape;
        if (const auto element = bent.skin.child("bind_shape_matrix")) {
            const auto v = file.numbers(element, 16);
            shape = matrix([&](std::size_t i) { return v[i]; });
        }
        for (std::size_t j = 0; j < bent.joints.size(); ++j) {
            const auto at = places.nodes.find(bent.joints[j]);
            if (at == places.nodes.end() || j >= inverse.count || inverse.stride < 16) {
                losses.push_back({to.key, "a joint of its skin is not in the scene; the mesh keeps its rest pose"});
                skin = {};
                return;
            }
            const auto m = matrix([&](std::size_t i) { return inverse.values[inverse.first + j * inverse.stride + i]; });
            skin.binds.push_back({std::uint32_t(model.nodes[std::size_t(at->second[0].node)].joint), m * shape});
        }
        if (const auto lost = content::tidy(skin)) losses.push_back({to.key, std::to_string(lost) + " vertices have no joint; they follow the first one"});
    }
};
}  // namespace

Stream readStream(const File& file, Node source) {
    Stream out;
    const auto accessor = file.need(file.need(source, "technique_common"), "accessor");
    out.values = file.numbers(file.find(accessor.attribute("source").value(), accessor));
    out.stride = std::max(1u, accessor.attribute("stride").as_uint(1));
    out.first = accessor.attribute("offset").as_ullong(0);
    out.count = accessor.attribute("count").as_ullong(0);
    std::size_t at = 0;
    for (const auto param : accessor.children("param")) {
        const std::size_t width = std::string_view(param.attribute("type").value()) == "float4x4" ? 16 : 1;
        if (param.attribute("name") || !param.attribute("sid") || width > 1)
            for (std::size_t i = 0; i < width; ++i) out.parts.push_back(at + i);
        at += width;
    }
    if (out.parts.empty())
        for (std::size_t i = 0; i < out.stride; ++i) out.parts.push_back(i);
    if (out.parts.back() >= out.stride || (out.count && (out.first > out.values.size() || out.count > (out.values.size() - out.first) / out.stride)))
        fail(ErrorCode::OutOfRange, file.at(accessor), "names more numbers than its array has");
    return out;
}

Node inputOf(const File& file, Node parent, std::string_view semantic) {
    for (const auto input : parent.children("input"))
        if (semantic == input.attribute("semantic").value()) return file.find(input.attribute("source").value(), input);
    return {};
}

std::optional<std::vector<Node>> jointsOf(const File& file, Node instance, Node skin) {
    const auto source = inputOf(file, skin.child("joints"), "JOINT");
    if (!source) return {};
    const bool ids = bool(source.child("IDREF_array"));
    const auto names = file.names(source.child(ids ? "IDREF_array" : "Name_array"));
    std::vector<Node> roots;
    for (const auto each : instance.children("skeleton"))
        if (const auto root = file.seek(each.text().get())) roots.push_back(root);
    if (roots.empty()) for (const auto library : file.root().children("library_visual_scenes")) roots.push_back(library);
    std::vector<Node> out;
    for (const auto& name : names) {
        Node found = ids ? file.seek("#" + name) : Node{};
        // Joints have "scoped" names; some programs write their plain names or ids instead.
        for (const char* by : {"sid", "name", "id"})
            for (const auto root : roots) {
                if (found) break;
                const auto is = [&](Node n) { return std::string_view(n.name()) == "node" && name == n.attribute(by).value(); };
                found = is(root) ? root : root.find_node(is);
            }
        if (!found) return {};
        out.push_back(found);
    }
    return out;
}

void addBends(const File& file, const Shown& shown, const std::vector<std::uint32_t>& from, float meters, const std::string& key, render::MeshData& to, std::vector<Loss>& losses) {
    if (const auto weights = shown.skin.child("vertex_weights")) {
        const auto source = inputOf(file, weights, "WEIGHT");
        if (!source) fail(ErrorCode::Corrupt, file.at(weights), "a skin needs weights");
        const auto values = readStream(file, source);
        const auto joints = file.names([&] { const auto s = inputOf(file, shown.skin.child("joints"), "JOINT"); return s.child("IDREF_array") ? s.child("IDREF_array") : s.child("Name_array"); }()).size();
        std::size_t stride = 1, jointAt = 0, weightAt = 0;
        for (const auto input : weights.children("input")) {
            const auto offset = input.attribute("offset").as_ullong(0);
            require(offset < 65536, file.at(input), "an offset that large cannot be right");
            stride = std::max<std::size_t>(stride, offset + 1);
            (std::string_view(input.attribute("semantic").value()) == "JOINT" ? jointAt : weightAt) = offset;
        }
        const auto counts = file.indices(file.need(weights, "vcount"));
        const auto list = file.numbers(file.need(weights, "v"));  // A joint of -1 is the place of the mesh itself.
        std::vector<std::size_t> starts;
        std::size_t at = 0, most = 1;
        for (const auto count : counts) {
            starts.push_back(at);
            if (count > list.size() / stride - at) fail(ErrorCode::Corrupt, file.at(weights), "vcount names more weights than there are");
            at += count, most = std::max<std::size_t>(most, count);
        }
        require(joints && joints <= 65536, file.at(weights), "expected from 1 to 65536 joints");
        auto& skin = to.skin;
        skin.perVertex = std::uint32_t(most);
        skin.joints.resize(from.size() * most), skin.weights.resize(from.size() * most);
        bool still = false;
        for (std::size_t v = 0; v < from.size(); ++v) {
            if (from[v] >= counts.size()) continue;
            for (std::size_t i = 0; i < counts[from[v]]; ++i) {
                const auto* pair = &list[(starts[from[v]] + i) * stride];
                if (pair[jointAt] < 0) {
                    still = true;
                    continue;
                }
                if (pair[jointAt] >= float(joints) || pair[weightAt] < 0 || pair[weightAt] >= float(values.count)) fail(ErrorCode::OutOfRange, file.at(weights), "names a joint or weight that does not exist");
                skin.joints[v * most + i] = std::uint16_t(pair[jointAt]);
                skin.weights[v * most + i] = std::max(0.f, values.at(std::size_t(pair[weightAt]), 0));
            }
        }
        if (still) losses.push_back({key, "vertices that hold on to the mesh itself follow only their joints"});
    }
    if (!shown.morph) return;
    const bool relative = std::string_view(shown.morph.attribute("method").value()) == "RELATIVE";
    const auto places = [&](Node geometry) {
        return readStream(file, inputOf(file, file.need(file.need(geometry, "mesh"), "vertices"), "POSITION"));
    };
    const auto base = places(shown.geometry);
    const auto list = inputOf(file, shown.morph.child("targets"), "MORPH_TARGET");
    const auto names = file.names(list.child("IDREF_array") ? list.child("IDREF_array") : list.child("Name_array"));
    for (std::size_t i = 0; i < names.size(); ++i) {
        const auto target = places(file.find("#" + names[i], list));
        if (target.count != base.count) fail(ErrorCode::Corrupt, file.at(list), "the shape '" + names[i] + "' has another number of vertices than its mesh");
        render::MeshMorph morph;
        morph.channel = std::uint32_t(i);
        for (const auto v : from) {
            const base::Vec3 to{target.at(v, 0), target.at(v, 1), target.at(v, 2)}, was{base.at(v, 0), base.at(v, 1), base.at(v, 2)};
            morph.positions.push_back((relative ? to : to - was) * meters);
        }
        content::tidy(morph, from.size());
        content::morphNormals(to, morph);
        to.morphs.push_back(std::move(morph));
    }
}

void readRig(ModelAsset& model, const File& file, const Places& places, float meters, const Settings& settings, std::vector<Loss>& losses) { Builder{model, file, places, meters, settings, losses}.run(); }
}
