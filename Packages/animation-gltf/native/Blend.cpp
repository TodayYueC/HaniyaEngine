// Time goes on, and all that plays becomes one pose.
#include "Animation.hpp"

namespace anim {
namespace {
constexpr V3 kUp{0, 1, 0};

// How far a clip has carried the joint with its motion at a moment: a turn around the upright axis and a way along the ground.
struct Carried {
    Step step;
    V3 start;   // Of the joint, on the ground.
};
class Carrier {
public:
    Carrier(const Animator& a) : model_(a.model()), joint_(a.motion.empty() ? -1 : a.model().need(a.motion)), turns_(a.turns) {
        if (joint_ < 0) return;
        const int up = model_.joints[std::size_t(joint_)].parent;
        parent_ = up < 0 ? model_.base : model_.restJoints[std::size_t(up)];
        turn_ = rotationOf(parent_);
    }
    explicit operator bool() const { return joint_ >= 0; }
    Step at(const Clip& clip, float time) const {
        const auto first = place(clip, 0), now = place(clip, time);
        Step out;
        if (turns_) out.turn = around(turn_ * now.turn * back(turn_ * first.turn), kUp);
        out.move = ground(parent_.point(now.at)) - anim::turn(out.turn, ground(parent_.point(first.at)));
        return out;
    }
    // Takes out of a pose what the character does itself.
    void still(const Clip& clip, float time, Pose& pose) const {
        const auto gone = at(clip, time);
        auto& j = pose.joints[std::size_t(joint_)];
        const auto undone = back(gone.turn);
        j.at = inverse(parent_).point(anim::turn(undone, parent_.point(j.at) - gone.move));
        j.turn = unit(back(turn_) * undone * turn_ * j.turn);
    }

private:
    static V3 ground(V3 v) { return {v.x, 0, v.z}; }
    Place place(const Clip& clip, float time) const {
        auto out = model_.rest.joints[std::size_t(joint_)];
        for (const auto& t : clip.tracks)
            if (int(t.index) == joint_ && (t.of == Track::Position || t.of == Track::Rotation)) t.at(time, t.of == Track::Position ? &out.at.x : &out.turn.x);
        return out;
    }
    const Model& model_;
    int joint_;
    bool turns_;
    Matrix parent_;
    Quat turn_;
};

void sampleGroup(const Animator& a, const Group& g, const Carrier* carrier, Pose& out) {
    float sum = 0;
    Pose one;
    for (const auto& p : g.clips) {
        if (p.share <= 0) continue;
        auto& to = sum > 0 ? one : out;
        const auto time = float(g.phase) * p.clip->seconds;
        sample(*p.clip, time, a.model().rest, to);
        if (carrier) carrier->still(*p.clip, time, to);
        sum += p.share;
        if (&to == &out) continue;
        const float t = p.share / sum;
        for (std::size_t i = 0; i < out.joints.size(); ++i) out.joints[i] = mix(out.joints[i], one.joints[i], t);
        for (std::size_t i = 0; i < out.morphs.size(); ++i) out.morphs[i] += (one.morphs[i] - out.morphs[i]) * t;
    }
    if (sum <= 0) out = a.model().rest;
}

void sampleLayer(const Animator& a, const Layer& layer, const Carrier* carrier, Pose& out) {
    Pose one;
    for (std::size_t g = 0; g < layer.groups.size(); ++g) {
        const auto& group = layer.groups[g];
        sampleGroup(a, group, carrier, g ? one : out);
        if (!g) continue;
        for (std::size_t i = 0; i < out.joints.size(); ++i) out.joints[i] = mix(out.joints[i], one.joints[i], group.weight);
        for (std::size_t i = 0; i < out.morphs.size(); ++i) out.morphs[i] += (one.morphs[i] - out.morphs[i]) * group.weight;
    }
}

Step stepOf(const Clip& clip, const Carrier& carrier, double from, double to, bool loop) {
    const auto at = [&](double phase) { return carrier.at(clip, float(phase) * clip.seconds); };
    const auto undo = [](const Step& s) { return Step{turn(back(s.turn), s.move) * -1, back(s.turn)}; };
    if (!loop) return undo(at(std::clamp(from, 0., 1.))) * at(std::clamp(to, 0., 1.));
    const double turnsFrom = std::floor(from), turnsTo = std::floor(to);
    auto out = undo(at(from - turnsFrom));
    const auto whole = at(1);
    for (double n = turnsFrom; n < turnsTo; ++n) out = out * whole;
    for (double n = turnsFrom; n > turnsTo; --n) out = out * undo(whole);
    return out * at(to - turnsTo);
}
}  // namespace

float Group::seconds() const {
    float sum = 0, all = 0;
    for (const auto& p : clips) sum += p.share, all += p.share * p.clip->seconds;
    return sum > 0 ? all / sum : clips.empty() ? 0 : clips[0].clip->seconds;
}
const Playing& Group::main() const {
    return *std::max_element(clips.begin(), clips.end(), [](const Playing& a, const Playing& b) { return a.share < b.share; });
}

void advance(Animator& a, std::vector<Layer>& layers, float seconds, const Marks* marks, std::vector<Passed>* passed) {
    for (auto& layer : layers) {
        layer.shown = layer.rate > 0 ? layer.shown < layer.toward ? std::min(layer.shown + layer.rate * seconds, layer.toward) : std::max(layer.shown - layer.rate * seconds, layer.toward) : layer.toward;
        for (std::size_t g = 0; g < layer.groups.size(); ++g) {
            auto& group = layer.groups[g];
            const float length = group.seconds();
            const auto before = group.phase;
            const auto by = length > 0 ? double(seconds) * a.speed * group.speed / length : 0;
            auto after = before + by;
            const bool last = g + 1 == layer.groups.size();
            const auto& main = group.main();
            if (marks && passed && last && by != 0) {
                const auto find = [&](const std::string& key) {
                    const auto it = marks->find(key);
                    if (it == marks->end() || length <= 0) return;
                    for (const auto& [time, name] : it->second) {
                        const double at = main.clip->seconds > 0 ? time / main.clip->seconds : 0;
                        // Each time around counts; one at the very start is passed as the clip begins.
                        for (double n = std::floor(std::min(before, after)) - 1; n <= std::floor(std::max(before, after)); ++n) {
                            const double there = at + n;
                            if (!group.loop && n != 0) continue;
                            if (by > 0 ? there >= before && there < after : there <= before && there > after) passed->push_back({main.name, name, layer.number, group.weight * layer.shown * layer.weight});
                        }
                    }
                };
                find(main.name), find(a.model().key + "\n" + main.name);
            }
            if (group.loop) after -= std::floor(after);
            else {
                after = std::clamp(after, 0., 1.);
                const bool over = length <= 0 || (by >= 0 ? after >= 1 : after <= 0);
                if (over && !group.ended) {
                    group.ended = true;
                    if (passed) passed->push_back({main.name, {}, layer.number, group.weight * layer.shown * layer.weight});
                }
                // Layers above the first let go in time, unless they were asked to hold.
                const double left = std::abs(group.speed * a.speed) > 0 ? (by >= 0 ? 1 - after : after) * length / std::abs(group.speed * a.speed) : 1e30;
                if (last && group.leave >= 0 && left <= group.leave && layer.toward > 0) layer.toward = 0, layer.rate = group.leave > 0 ? layer.shown / group.leave : 0;
            }
            group.phase = after;
            group.weight = group.fade > 0 ? std::min(1.f, group.weight + group.fade * seconds) : 1.f;
        }
        // What is covered altogether is over.
        for (auto g = layer.groups.size(); g-- > 1;)
            if (layer.groups[g].weight >= 1) {
                layer.groups.erase(layer.groups.begin(), layer.groups.begin() + std::ptrdiff_t(g));
                break;
            }
        if (layer.shown <= 0 && layer.toward <= 0) layer.groups.clear();
    }
}

void blend(const Animator& a, const std::vector<Layer>& layers, Pose& out) {
    const auto& model = a.model();
    out = model.rest;
    const Carrier carrier(a);
    Pose one, zero;
    for (const auto& layer : layers) {
        const float whole = layer.weight * layer.shown;
        if (layer.groups.empty() || whole <= 0) continue;
        const bool first = layer.number == 0;
        sampleLayer(a, layer, first && carrier ? &carrier : nullptr, one);
        if (layer.additive) {
            zero = model.rest;
            if (!layer.from.empty()) sample(a.library->need(layer.from), 0, model.rest, zero);
        }
        const bool masked = !layer.joints.empty();
        for (std::size_t i = 0; i < out.joints.size(); ++i) {
            const float w = whole * (masked ? layer.joints[i] : 1);
            if (w <= 0) continue;
            auto& to = out.joints[i];
            const auto& by = one.joints[i];
            if (!layer.additive) {
                to = mix(to, by, w);
                continue;
            }
            const auto& was = zero.joints[i];
            to.at = to.at + (by.at - was.at) * w;
            to.turn = unit(to.turn * mix(Quat{}, unit(back(was.turn) * by.turn), w));
            const auto part = [&](float v, float a0, float a1) { return a0 != 0 ? v * (1 + (a1 / a0 - 1) * w) : v; };
            to.scale = {part(to.scale.x, was.scale.x, by.scale.x), part(to.scale.y, was.scale.y, by.scale.y), part(to.scale.z, was.scale.z, by.scale.z)};
        }
        for (std::size_t i = 0; i < out.morphs.size(); ++i) {
            // A layer for some joints leaves shapes alone that its clips do not have.
            if (masked && one.morphs[i] == model.rest.morphs[i]) continue;
            out.morphs[i] += layer.additive ? (one.morphs[i] - zero.morphs[i]) * whole : (one.morphs[i] - out.morphs[i]) * whole;
        }
    }
    for (const auto& s : a.shapes) out.morphs[std::size_t(model.morph(s.joint))] = s.weight;
}

Step motionOf(const Animator& a, float seconds) {
    Step out;
    const Carrier carrier(a);
    if (!carrier || a.layers.empty() || a.layers[0].number != 0) return out;
    for (std::size_t g = 0; g < a.layers[0].groups.size(); ++g) {
        const auto& group = a.layers[0].groups[g];
        const float length = group.seconds();
        if (length <= 0) continue;
        const double to = group.phase + double(seconds) * a.speed * group.speed / length;
        Step one;
        float sum = 0;
        for (const auto& p : group.clips) {
            if (p.share <= 0) continue;
            sum += p.share;
            const auto step = stepOf(*p.clip, carrier, group.phase, to, group.loop);
            one = {mix(one.move, step.move, p.share / sum), mix(one.turn, step.turn, p.share / sum)};
        }
        const float w = g ? group.weight : 1;
        out = {mix(out.move, one.move, w), mix(out.turn, one.turn, w)};
    }
    const float whole = a.layers[0].weight * a.layers[0].shown;
    return {out.move * whole, mix(Quat{}, out.turn, whole)};
}
}
