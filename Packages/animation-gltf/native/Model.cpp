#include "Model.hpp"
#include <bit>

namespace anim {
static_assert(sizeof(Place) == sizeof(HaniyaPose) && sizeof(Matrix) == 12 * sizeof(float));

void Track::at(float time, float* out) const noexcept {
    const auto w = width(), each = between == Cubic ? 3 * w : w;
    const auto key = [&](std::size_t i, std::size_t part) { return &values[i * each + (between == Cubic ? part * w : 0)]; };
    const auto next = std::size_t(std::upper_bound(times.begin(), times.end(), time) - times.begin());
    if (!next || next == times.size() || between == Step) return void(std::copy_n(key(next ? next - 1 : 0, 1), w, out));
    const auto *a = key(next - 1, 1), *b = key(next, 1);
    const float span = times[next] - times[next - 1], s = (time - times[next - 1]) / span;
    if (between == Cubic) {
        const auto *leave = key(next - 1, 2), *arrive = key(next, 0);
        const float s2 = s * s, s3 = s2 * s;
        for (std::size_t i = 0; i < w; ++i)
            out[i] = (2 * s3 - 3 * s2 + 1) * a[i] + (s3 - 2 * s2 + s) * span * leave[i] + (3 * s2 - 2 * s3) * b[i] + (s3 - s2) * span * arrive[i];
    } else if (w != 4) {
        for (std::size_t i = 0; i < w; ++i) out[i] = a[i] + (b[i] - a[i]) * s;
        return;
    }
    if (w != 4) return;
    const auto q = between == Cubic ? unit(Quat{out[0], out[1], out[2], out[3]}) : mix(Quat{a[0], a[1], a[2], a[3]}, Quat{b[0], b[1], b[2], b[3]}, s);
    out[0] = q.x, out[1] = q.y, out[2] = q.z, out[3] = q.w;
}

void sample(const Clip& clip, float time, const Pose& rest, Pose& out) {
    out = rest;
    for (const auto& t : clip.tracks) {
        if (t.of == Track::Morph) {
            t.at(time, &out.morphs[t.index]);
            continue;
        }
        auto& p = out.joints[t.index];
        t.at(time, t.of == Track::Position ? &p.at.x : t.of == Track::Rotation ? &p.turn.x : &p.scale.x);
    }
}

Model::Model(std::string called, std::uint64_t number, const HaniyaRig& rig) : key(std::move(called)), version(number) {
    const auto* b = rig.base;
    base = {{{b[0], b[1], b[2]}, {b[3], b[4], b[5]}, {b[6], b[7], b[8]}}, {b[9], b[10], b[11]}};
    for (std::uint32_t i = 0; i < rig.joint_count; ++i) {
        auto& j = joints.emplace_back();
        j.name = rig.joints[i].name, j.parent = rig.joints[i].parent;
        j.rest = std::bit_cast<Place>(rig.joints[i].rest);
        rest.joints.push_back(j.rest);
    }
    for (std::uint32_t i = 0; i < rig.morph_count; ++i) morphs.emplace_back(rig.morphs[i]), rest.morphs.push_back(rig.morph_rest[i]);
    for (std::uint32_t i = 0; i < rig.clip_count; ++i) {
        const auto& from = rig.clips[i];
        auto& clip = clips.emplace_back();
        clip.name = from.name, clip.seconds = from.seconds;
        for (std::uint32_t k = 0; k < from.track_count; ++k) {
            const auto& t = from.tracks[k];
            auto& to = clip.tracks.emplace_back();
            to.of = Track::Of(t.of), to.between = Track::Between(t.between), to.index = t.index;
            to.times.assign(t.times, t.times + t.count);
            to.values.assign(t.values, t.values + t.count * to.width() * (to.between == Track::Cubic ? 3 : 1));
        }
    }
    stand(rest, restJoints);
}

int Model::joint(std::string_view name) const {
    for (std::size_t i = 0; i < joints.size(); ++i) if (joints[i].name == name) return int(i);
    return -1;
}
int Model::need(std::string_view name) const {
    if (const int at = joint(name); at >= 0) return at;
    std::string all;
    for (const auto& j : joints) all += (all.empty() ? "" : ", ") + j.name;
    wrong(key + " has no joint " + std::string(name) + (all.empty() ? "; it has no skeleton" : "; it has " + all), HANIYA_EXT_MISSING);
}
int Model::morph(std::string_view name) const {
    for (std::size_t i = 0; i < morphs.size(); ++i) if (morphs[i] == name) return int(i);
    std::string all;
    for (const auto& m : morphs) all += (all.empty() ? "" : ", ") + m;
    wrong(key + " has no shape " + std::string(name) + (all.empty() ? "" : "; it has " + all), HANIYA_EXT_MISSING);
}

void Model::stand(const Pose& pose, std::vector<Matrix>& out, std::size_t from) const {
    out.resize(joints.size());
    for (auto i = from; i < joints.size(); ++i) out[i] = (joints[i].parent < 0 ? base : out[std::size_t(joints[i].parent)]) * matrix(pose.joints[i]);
}
std::vector<Quat> Model::turns(const Pose& pose) const {
    std::vector<Quat> out;
    const auto first = rotationOf(base);
    for (std::size_t i = 0; i < joints.size(); ++i) out.push_back(unit((joints[i].parent < 0 ? first : out[std::size_t(joints[i].parent)]) * pose.joints[i].turn));
    return out;
}

const Clip& Library::need(std::string_view name) const {
    if (const auto it = clips.find(name); it != clips.end()) return it->second;
    std::string all;
    for (const auto& [called, clip] : clips) all += (all.empty() ? "" : ", ") + called;
    wrong(model->key + " has no clip " + std::string(name) + (all.empty() ? "; it has none" : "; it has " + all), HANIYA_EXT_MISSING);
}

std::vector<std::string> lines(std::string_view text) {
    std::vector<std::string> out;
    while (!text.empty()) {
        const auto end = std::min(text.find('\n'), text.size());
        if (end) out.emplace_back(text.substr(0, end));
        text.remove_prefix(std::min(end + 1, text.size()));
    }
    return out;
}

std::shared_ptr<const Model> Libraries::model(const HaniyaSystemCtx* ctx, const std::string& key) {
    std::uint64_t version = 0;
    haniya::ext::call([&](HaniyaExtError* err) { return ctx->rig(ctx->ctx, key.c_str(), nullptr, &version, err); });
    auto& known = models_[key];
    if (known && known->version == version) return known;
    const HaniyaRig* rig = nullptr;
    haniya::ext::call([&](HaniyaExtError* err) { return ctx->rig(ctx->ctx, key.c_str(), &rig, &version, err); });
    return known = std::make_shared<const Model>(key, version, *rig);
}

std::shared_ptr<const Library> Libraries::find(const HaniyaSystemCtx* ctx, const std::string& key, const std::string& sources, const std::string& names) {
    auto own = model(ctx, key);
    std::vector<std::shared_ptr<const Model>> others;
    for (const auto& each : lines(sources)) others.push_back(model(ctx, each));
    auto& known = all_[key + "\n\n" + sources + "\n\n" + names];
    if (known && known->model == own && known->sources == others) return known;
    Names map;
    for (const auto& each : lines(names)) {
        const auto at = each.find('=');
        map.emplace(each.substr(0, at), each.substr(at + 1));
    }
    auto made = std::make_shared<Library>();
    made->model = own, made->sources = others;
    for (const auto& clip : own->clips) made->clips.emplace(clip.name, clip);
    // What the model has itself comes first, then the others in their order.
    for (const auto& other : others)
        for (const auto& clip : other->clips)
            if (!made->clips.contains(clip.name)) made->clips.emplace(clip.name, retarget(clip, *other, *own, map));
    return known = std::move(made);
}
}
