#include <haniya/content/Content.hpp>
#include <algorithm>
#include <cmath>
#include <set>

namespace haniya::content {
namespace {
Error invalid(std::string where, std::string text) { return {ErrorCode::InvalidValue, std::move(where), std::move(text)}; }
base::Vec3 straight(base::Vec3 v) {
    const float size = base::length(v);
    return size > 0 ? v * (1 / size) : v;
}
// Content that the engine wrote is settled but for the last digits, and keeps every one of them.
bool settled(const base::Affine& m, const render::MeshData& mesh) {
    float size = 0;
    for (const auto& p : mesh.positions) size = std::max({size, std::abs(p.x), std::abs(p.y), std::abs(p.z)});
    const base::Affine none;
    for (int i = 0; i < 3; ++i) if (base::length(m.axis[i] - none.axis[i]) > 1e-5f) return false;
    return base::length(m.origin) <= 1e-5f * size;
}
}  // namespace

void sample(const Track& t, float time, float* out) {
    const auto w = t.width();
    const bool cubic = t.between == Track::Between::Cubic;
    const auto each = cubic ? 3 * w : w;
    const auto at = [&](std::size_t key, std::size_t part) { return &t.values[key * each + (cubic ? part * w : 0)]; };
    const auto next = std::size_t(std::upper_bound(t.times.begin(), t.times.end(), time) - t.times.begin());
    if (!next || next == t.times.size() || t.between == Track::Between::Step) return void(std::copy_n(at(next ? next - 1 : 0, 1), w, out));
    const auto *a = at(next - 1, 1), *b = at(next, 1);
    const float span = t.times[next] - t.times[next - 1], s = (time - t.times[next - 1]) / span;
    if (cubic) {
        const auto *leave = at(next - 1, 2), *arrive = at(next, 0);
        const float s2 = s * s, s3 = s2 * s;
        for (std::size_t i = 0; i < w; ++i)
            out[i] = (2 * s3 - 3 * s2 + 1) * a[i] + (s3 - 2 * s2 + s) * span * leave[i] + (3 * s2 - 2 * s3) * b[i] + (s3 - s2) * span * arrive[i];
        if (w != 4) return;
        const auto q = unit(base::Quat{out[0], out[1], out[2], out[3]});
        out[0] = q.x, out[1] = q.y, out[2] = q.z, out[3] = q.w;
    } else if (w == 4) {
        const auto q = base::slerp({a[0], a[1], a[2], a[3]}, {b[0], b[1], b[2], b[3]}, s);
        out[0] = q.x, out[1] = q.y, out[2] = q.z, out[3] = q.w;
    } else for (std::size_t i = 0; i < w; ++i) out[i] = a[i] + (b[i] - a[i]) * s;
}

Track placed(const Track& from, const base::Affine& by) {
    if (from.of == Track::Of::Morph || by == base::Affine{}) return from;
    auto out = from;
    const auto t = nearest(by);
    const auto width = from.width();
    for (std::size_t i = 0; i < out.values.size(); i += width) {
        auto* v = &out.values[i];
        const bool slope = from.between == Track::Between::Cubic && i / width % 3 != 1;
        if (from.of == Track::Of::Position) {
            const auto p = slope ? by.direction({v[0], v[1], v[2]}) : by.point({v[0], v[1], v[2]});
            v[0] = p.x, v[1] = p.y, v[2] = p.z;
        } else if (from.of == Track::Of::Scale) {
            v[0] *= t.scale.x, v[1] *= t.scale.y, v[2] *= t.scale.z;
        } else {
            const auto q = t.rotation * base::Quat{v[0], v[1], v[2], v[3]};
            v[0] = q.x, v[1] = q.y, v[2] = q.z, v[3] = q.w;
        }
    }
    return out;
}

void moveMesh(render::MeshData& mesh, const base::Affine& to) {
    const auto from = *to.inverse();
    const float determinant = to.determinant();
    const auto across = [&](base::Vec3 n) { return base::Vec3{base::dot(from.axis[0], n), base::dot(from.axis[1], n), base::dot(from.axis[2], n)}; };  // So uneven scales keep normals upright.
    for (auto& p : mesh.positions) p = to.point(p);
    for (auto& n : mesh.normals) n = straight(across(n));
    for (auto& t : mesh.tangents) {
        const auto d = straight(to.direction({t.x, t.y, t.z}));
        t = {d.x, d.y, d.z, determinant < 0 ? -t.w : t.w};
    }
    // Changes of a normal have no length of their own, so they shrink and grow as the normals would.
    const float size = std::cbrt(std::abs(determinant));
    for (auto& m : mesh.morphs) {
        for (auto& p : m.positions) p = to.direction(p);
        for (auto& n : m.normals) n = across(n) * size;
        for (auto& t : m.tangents) t = to.direction(t) * (1 / size);
    }
    if (determinant < 0 && mesh.topology == render::Topology::Triangles)
        for (std::size_t i = 0; i + 2 < mesh.indices.size(); i += 3) std::swap(mesh.indices[i + 1], mesh.indices[i + 2]);
}

world::Transform nearest(const base::Affine& m) {
    if (auto plain = world::Transform::decompose(m)) return *plain;
    base::Affine r = m;
    const auto along = [](base::Vec3 v, base::Vec3 other, base::Vec3 instead) {
        v = v - other * dot(v, other);
        const float n = base::length(v);
        return n > 1e-12f ? v * (1 / n) : instead;
    };
    const float sizes[]{base::length(m.axis[0]), base::length(m.axis[1]), base::length(m.axis[2])};
    const auto x = along(m.axis[0], {}, {1, 0, 0});
    const auto y = along(m.axis[1], x, along({0, 1, 0}, x, {0, 0, 1}));
    const auto z = cross(x, y);
    r.axis = {x, y, z};
    auto out = *world::Transform::decompose(r);
    out.scale = {sizes[0], sizes[1], m.determinant() < 0 ? -sizes[2] : sizes[2]};
    return out;
}

base::Quat unit(base::Quat q) {
    const float n = base::norm(q);
    if (std::abs(n - 1) <= 1e-6f) return q;  // Again and again it would change the last digits.
    return n > 0 ? base::Quat{q.x / n, q.y / n, q.z / n, q.w / n} : base::Quat{};
}

std::size_t tidy(render::MeshSkin& skin) {
    if (skin.empty()) return 0;
    const std::size_t n = skin.perVertex, vertices = skin.joints.size() / n;
    std::size_t lost = 0, most = 1;
    render::MeshSkin out;
    std::vector<std::vector<std::pair<std::uint16_t, float>>> all(vertices);
    for (std::size_t v = 0; v < vertices; ++v) {
        double sum = 0;
        for (std::size_t i = v * n; i < (v + 1) * n; ++i) sum += skin.weights[i];
        auto& to = all[v];
        for (std::size_t i = v * n; i < (v + 1) * n && sum > 0; ++i)
            if (const float w = std::abs(sum - 1) < 1e-6 ? skin.weights[i] : float(skin.weights[i] / sum); w > 1.f / 131072) to.emplace_back(skin.joints[i], w);  // Less than half a step of the graphics card's weights.
        if (to.empty()) to.emplace_back(std::uint16_t(0), 1.f), ++lost;
        most = std::max(most, to.size());
    }
    out.perVertex = std::uint32_t(most);
    std::vector<bool> used(skin.binds.size());
    for (auto& to : all) {
        to.resize(most, {to[0].first, 0.f});
        for (const auto& [joint, weight] : to) out.joints.push_back(joint), out.weights.push_back(weight), used[joint] = true;
    }
    std::vector<std::size_t> order;
    for (std::size_t i = 0; i < skin.binds.size(); ++i) if (used[i]) order.push_back(i);
    std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) { return skin.binds[a].joint < skin.binds[b].joint; });
    std::vector<std::uint16_t> place(skin.binds.size());
    for (const auto i : order) place[i] = std::uint16_t(out.binds.size()), out.binds.push_back(skin.binds[i]);
    for (auto& joint : out.joints) joint = place[joint];
    skin = std::move(out);
    return lost;
}

void tidy(render::MeshMorph& m, std::size_t vertices) {
    const auto still = [](const std::vector<base::Vec3>& list) { return std::all_of(list.begin(), list.end(), [](base::Vec3 v) { return v == base::Vec3{}; }); };
    for (auto* list : {&m.normals, &m.tangents}) if (still(*list)) list->clear();
    if (m.positions.empty()) m.positions.resize(m.normals.empty() && m.tangents.empty() ? 0 : vertices);
    std::size_t first = m.positions.size(), last = 0;
    for (const auto* list : {&m.positions, &m.normals, &m.tangents})
        for (std::size_t i = 0; i < list->size(); ++i)
            if ((*list)[i] != base::Vec3{}) first = std::min(first, i), last = std::max(last, i + 1);
    if (first >= last) first = last = 0;
    m.first += std::uint32_t(first);
    for (auto* list : {&m.positions, &m.normals, &m.tangents})
        if (!list->empty()) *list = {list->begin() + std::ptrdiff_t(first), list->begin() + std::ptrdiff_t(last)};
}

Status joinBends(render::MeshData& to, std::size_t before, const render::MeshData& from) {
    const auto count = std::size_t(render::vertexCount(from));
    if (from.skin.empty() != to.skin.empty() && before) return invalid("mesh.skin", "some of the meshes have joints and weights and others have not; give them to all");
    if (!from.skin.empty()) {
        auto& s = to.skin;
        std::vector<std::uint16_t> places;
        for (const auto& bind : from.skin.binds) {
            const auto at = std::size_t(std::find(s.binds.begin(), s.binds.end(), bind) - s.binds.begin());
            if (at == s.binds.size()) s.binds.push_back(bind);
            if (at > UINT16_MAX) return Error{ErrorCode::OutOfRange, "mesh.skin", "more than 65536 joints for one mesh"};
            places.push_back(std::uint16_t(at));
        }
        const std::size_t was = s.perVertex, now = std::max(s.perVertex, from.skin.perVertex);
        if (now != was && before) {
            std::vector<std::uint16_t> joints(before * now);
            std::vector<float> weights(before * now);
            for (std::size_t v = 0; v < before; ++v)
                for (std::size_t i = 0; i < was; ++i) joints[v * now + i] = s.joints[v * was + i], weights[v * now + i] = s.weights[v * was + i];
            s.joints = std::move(joints), s.weights = std::move(weights);
        }
        s.perVertex = std::uint32_t(now);
        for (std::size_t v = 0; v < count; ++v)
            for (std::size_t i = 0; i < now; ++i) {
                const bool has = i < from.skin.perVertex;
                s.joints.push_back(has ? places[from.skin.joints[v * from.skin.perVertex + i]] : std::uint16_t(0));
                s.weights.push_back(has ? from.skin.weights[v * from.skin.perVertex + i] : 0);
            }
    }
    for (const auto& m : from.morphs) {
        auto it = std::find_if(to.morphs.begin(), to.morphs.end(), [&](const render::MeshMorph& o) { return o.name == m.name; });
        if (it == to.morphs.end()) {
            to.morphs.push_back(m);
            to.morphs.back().first += std::uint32_t(before);
            continue;
        }
        const auto first = before + m.first - it->first;  // The vertices of `from` come later than all that are there.
        for (auto list : {&render::MeshMorph::positions, &render::MeshMorph::normals, &render::MeshMorph::tangents}) {
            auto& all = (*it).*list;
            const auto& add = m.*list;
            if (all.empty() && add.empty() && list != &render::MeshMorph::positions) continue;
            all.resize(first);
            all.insert(all.end(), add.begin(), add.end());
            all.resize(first + m.positions.size());
        }
    }
    return {};
}

Status validate(const Rig& rig) {
    if (!rig.base.finite()) return invalid("rig/base", "transform is not finite");
    for (std::size_t i = 0; i < rig.joints.size(); ++i) {
        const auto where = "rig/joints/" + std::to_string(i);
        if (rig.joints[i].parent >= std::int32_t(i) || rig.joints[i].parent < -1) return invalid(where, "parents must come before their children");
        if (!rig.joints[i].rest.valid()) return invalid(where, "non-finite transform or non-unit quaternion");
    }
    if (rig.morphRest.size() != rig.morphs.size()) return invalid("rig/morphRest", "expected one number for each shape");
    for (const float f : rig.morphRest) if (!std::isfinite(f)) return invalid("rig/morphRest", "must be finite");
    return {};
}

Status validate(const Clip& clip, const Rig& rig) {
    if (!(clip.seconds >= 0) || !std::isfinite(clip.seconds)) return invalid("seconds", "expected a length of 0 or more");
    std::set<std::pair<Track::Of, std::uint32_t>> seen;
    for (std::size_t i = 0; i < clip.tracks.size(); ++i) {
        const auto& t = clip.tracks[i];
        const auto where = "tracks/" + std::to_string(i);
        if (t.of > Track::Of::Morph || t.between > Track::Between::Cubic) return invalid(where, "unknown kind of track");
        const auto most = t.of == Track::Of::Morph ? rig.morphs.size() : rig.joints.size();
        if (t.index >= most) return Error{ErrorCode::OutOfRange, where, (t.of == Track::Of::Morph ? "there is no shape " : "there is no joint ") + std::to_string(t.index)};
        if (!seen.emplace(t.of, t.index).second) return invalid(where, "a second track for the same property");
        if (t.times.empty() || t.values.size() != t.times.size() * t.width() * (t.between == Track::Between::Cubic ? 3 : 1))
            return invalid(where, std::to_string(t.values.size()) + " values do not fit " + std::to_string(t.times.size()) + " times");
        for (std::size_t k = 0; k < t.times.size(); ++k)
            if (!std::isfinite(t.times[k]) || (k && t.times[k] <= t.times[k - 1])) return invalid(where + "/times/" + std::to_string(k), "times must grow");
        for (const float v : t.values) if (!std::isfinite(v)) return invalid(where, "values must be finite");
    }
    return {};
}

std::vector<base::Affine> restJoints(const Rig& rig) {
    std::vector<base::Affine> out;
    out.reserve(rig.joints.size());
    for (const auto& j : rig.joints) out.push_back((j.parent < 0 ? rig.base : out[std::size_t(j.parent)]) * j.rest.matrix());
    return out;
}

render::PoseData restPose(const Rig& rig) { return {restJoints(rig), rig.morphRest}; }

void settleSkins(ModelAsset& model) {
    const auto joints = restJoints(model.rig);
    std::vector<base::Affine> nodes;
    std::vector<bool> done(model.meshes.size());
    for (const auto& node : model.nodes) {
        nodes.push_back((node.parent < 0 ? base::Affine{} : nodes[std::size_t(node.parent)]) * node.local);
        for (const auto index : node.meshes) {
            auto& mesh = model.meshes[index].data;
            if (mesh.skin.empty() || done[index]) continue;
            done[index] = true;
            const auto back = nodes.back().inverse();
            // Where the first joint puts the mesh. In most files all of them agree at rest.
            const auto& bind = mesh.skin.binds.front();
            const auto to = back ? *back * joints[bind.joint] * bind.inverse : base::Affine{};
            const auto from = to.inverse();
            if (!from || !(to.determinant() > 0) || settled(to, mesh)) continue;
            moveMesh(mesh, to);
            for (auto& b : mesh.skin.binds) b.inverse = b.inverse * *from;
        }
    }
}
}
