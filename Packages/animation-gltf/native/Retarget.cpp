// Clips of one skeleton for another: each joint turns away from its rest in the model as the joint of the other does, and what
// moves moves by as much as the legs are longer.
#include "Model.hpp"
#include <cctype>
#include <set>

namespace anim {
namespace {
// What a joint is, whatever the program that made it calls it: "mixamorig:LeftUpLeg", "UpperLeg.L" and "thigh_l" are all "l:upperleg".
std::string partOf(std::string_view name) {
    if (const auto at = name.rfind(':'); at != name.npos) name.remove_prefix(at + 1);
    std::vector<std::string> words;
    char before = 0;
    for (const char c : name) {
        const bool letter = std::isalpha(static_cast<unsigned char>(c)) != 0, digit = std::isdigit(static_cast<unsigned char>(c)) != 0;
        if (letter || digit) {
            const bool capital = std::isupper(static_cast<unsigned char>(c)) && std::islower(static_cast<unsigned char>(before));
            if (words.empty() || capital || !std::isalnum(static_cast<unsigned char>(before))) words.emplace_back();
            words.back() += char(std::tolower(static_cast<unsigned char>(c)));
        }
        before = c;
    }
    std::string side, core;
    for (const auto& w : words) {
        if (w == "l" || w == "left") side = "l:";
        else if (w == "r" || w == "right") side = "r:";
        else if (w != "bip" && w != "bip01" && w != "bip001" && w != "def" && w != "mixamorig" && w != "j" && w != "bone") core += w;
    }
    static const std::map<std::string, std::string, std::less<>> same{
        {"thigh", "upperleg"}, {"upleg", "upperleg"}, {"calf", "lowerleg"}, {"shin", "lowerleg"}, {"knee", "lowerleg"}, {"ankle", "foot"}, {"toebase", "toe"}, {"toes", "toe"}, {"ball", "toe"},
        {"clavicle", "shoulder"}, {"collar", "shoulder"}, {"forearm", "lowerarm"}, {"elbow", "lowerarm"}, {"wrist", "hand"}, {"pelvis", "hips"}, {"hip", "hips"}};
    if (const auto it = same.find(core); it != same.end()) core = it->second;
    if (!side.empty() && core == "arm") core = "upperarm";
    if (!side.empty() && core == "leg") core = "lowerleg";
    return side + core;
}

struct Pairs {
    std::vector<int> of;  // For each joint of `to` the one of `from`, or -1.
    std::vector<std::string> part;
};
Pairs pair(const Model& from, const Model& to, const Names& names) {
    Pairs p;
    p.of.assign(to.joints.size(), -1);
    std::set<int> taken;
    const auto give = [&](std::size_t t, int s) {
        if (s >= 0 && p.of[t] < 0 && taken.insert(s).second) p.of[t] = s;
    };
    for (const auto& [theirs, ours] : names)  // A list for several models may name joints that this one lacks.
        if (const int s = from.joint(theirs); s >= 0) give(std::size_t(to.need(ours)), s);
    for (std::size_t t = 0; t < to.joints.size(); ++t) give(t, from.joint(to.joints[t].name));
    std::vector<std::string> parts;
    for (const auto& j : from.joints) parts.push_back(partOf(j.name));
    for (std::size_t t = 0; t < to.joints.size(); ++t) {
        p.part.push_back(partOf(to.joints[t].name));
        const auto it = std::find(parts.begin(), parts.end(), p.part.back());
        if (it != parts.end() && !p.part.back().empty()) give(t, int(it - parts.begin()));
    }
    return p;
}

bool alike(const Place& a, const Place& b) {
    const float turn = std::abs(a.turn.x * b.turn.x + a.turn.y * b.turn.y + a.turn.z * b.turn.z + a.turn.w * b.turn.w);
    return length(a.at - b.at) < 1e-3f && turn > 0.99999f && length(a.scale - b.scale) < 1e-3f;
}

float lowest(const Model& m) {
    float y = 1e30f;
    for (const auto& j : m.restJoints) y = std::min(y, j.origin.y);
    return y;
}
}  // namespace

Clip retarget(const Clip& clip, const Model& from, const Model& to, const Names& names) {
    const auto pairs = pair(from, to, names);
    Clip out{clip.name, clip.seconds, {}};
    std::vector<int> back(from.joints.size(), -1);
    for (std::size_t t = 0; t < pairs.of.size(); ++t) if (pairs.of[t] >= 0) back[std::size_t(pairs.of[t])] = int(t);
    if (std::none_of(back.begin(), back.end(), [](int t) { return t >= 0; }) && !from.joints.empty())
        wrong("no joint of " + from.key + " is one of " + to.key + "; say which are the same with `joints`");
    for (const auto& t : clip.tracks) {
        if (t.of != Track::Morph) continue;
        const auto it = std::find(to.morphs.begin(), to.morphs.end(), from.morphs[t.index]);
        if (it == to.morphs.end()) continue;
        out.tracks.push_back(t);
        out.tracks.back().index = std::uint32_t(it - to.morphs.begin());
    }

    // The same skeleton in another file: every key stays as it is.
    const bool same = std::all_of(clip.tracks.begin(), clip.tracks.end(), [&](const Track& t) {
        if (t.of == Track::Morph) return true;
        for (int s = int(t.index); s >= 0; s = from.joints[std::size_t(s)].parent) {
            const int o = back[std::size_t(s)];
            if (o < 0 || !alike(from.joints[std::size_t(s)].rest, to.joints[std::size_t(o)].rest)) return false;
            const int up = from.joints[std::size_t(s)].parent;
            if (to.joints[std::size_t(o)].parent != (up < 0 ? -1 : back[std::size_t(up)])) return false;
        }
        return true;
    });
    if (same) {
        for (const auto& t : clip.tracks)
            if (t.of != Track::Morph) out.tracks.push_back(t), out.tracks.back().index = std::uint32_t(back[t.index]);
        return out;
    }

    const auto fromRest = from.turns(from.rest), toRest = to.turns(to.rest);
    const auto count = to.joints.size();
    std::vector<int> above(count, -1), only(count, -1);  // The closest pair above; the only one below, or -2 for several.
    for (std::size_t t = 0; t < count; ++t) {
        for (int up = to.joints[t].parent; up >= 0 && above[t] < 0; up = to.joints[std::size_t(up)].parent) if (pairs.of[std::size_t(up)] >= 0) above[t] = up;
        if (pairs.of[t] >= 0 && above[t] >= 0) only[std::size_t(above[t])] = only[std::size_t(above[t])] == -1 ? int(t) : -2;
    }
    // Limbs may rest in another way, as arms that hang and arms that are held out: first they are laid as the others are. Feet
    // stay flat, and backs keep their own curve.
    std::vector<Quat> laid(count);
    for (std::size_t t = 0; t < count; ++t) {
        const auto s = pairs.of[t];
        const auto& part = pairs.part[t];
        const bool limb = part.size() > 2 && part[1] == ':', foot = limb && (part.ends_with(":foot") || part.ends_with(":toe"));
        if (s < 0 || !limb || foot) continue;
        if (only[t] >= 0) {
            const auto a = std::size_t(only[t]);
            laid[t] = between(to.restJoints[a].origin - to.restJoints[t].origin, from.restJoints[std::size_t(pairs.of[a])].origin - from.restJoints[std::size_t(s)].origin);
        } else if (above[t] >= 0) laid[t] = laid[std::size_t(above[t])];
    }
    // How much larger this one is, by the height of the joint that carries the legs.
    float size = 1;
    for (std::size_t t = 0; t < count; ++t) {
        if (pairs.of[t] < 0 || pairs.part[t] != "hips") continue;
        const float ours = to.restJoints[t].origin.y - lowest(to), theirs = from.restJoints[std::size_t(pairs.of[t])].origin.y - lowest(from);
        if (ours > 1e-4f && theirs > 1e-4f) size = ours / theirs;
    }

    std::set<float> moments;
    std::vector<bool> travels(from.joints.size());
    for (const auto& t : clip.tracks) {
        if (t.of == Track::Morph) continue;
        moments.insert(t.times.begin(), t.times.end());
        if (t.of == Track::Position && t.values.size() > 3) travels[t.index] = true;
    }
    if (moments.empty()) return out;
    const int steps = int(std::ceil(clip.seconds * 30));  // Turns that are combined need more than the keys that they came from.
    for (int i = 0; i <= steps; ++i) moments.insert(std::min(clip.seconds, float(i) / 30));

    std::vector<Track> turns(count), moves(count);
    Pose theirs, ours = to.rest;
    std::vector<Matrix> places, own;
    const auto fromBase = rotationOf(to.base);
    for (const float time : moments) {
        sample(clip, time, from.rest, theirs);
        from.stand(theirs, places);
        const auto now = from.turns(theirs);
        std::vector<Quat> all(count);
        own.resize(count);
        for (std::size_t t = 0; t < count; ++t) {
            const int up = to.joints[t].parent, s = pairs.of[t];
            const auto parent = up < 0 ? fromBase : all[std::size_t(up)];
            auto& place = ours.joints[t];
            place = to.rest.joints[t];
            if (s >= 0) {
                all[t] = unit(now[std::size_t(s)] * anim::back(fromRest[std::size_t(s)]) * laid[t] * toRest[t]);
                place.turn = unit(anim::back(parent) * all[t]);
                // Only what carries the others moves; the rest would tear limbs of another length.
                if (above[t] < 0 || (travels[std::size_t(s)] && pairs.part[t] == "hips")) {
                    const auto moved = (places[std::size_t(s)].origin - from.restJoints[std::size_t(s)].origin) * size;
                    place.at = inverse(up < 0 ? to.base : own[std::size_t(up)]).point(to.restJoints[t].origin + moved);
                }
            } else all[t] = unit(parent * place.turn);
            own[t] = (up < 0 ? to.base : own[std::size_t(up)]) * matrix(place);
            if (s < 0) continue;
            turns[t].times.push_back(time), moves[t].times.push_back(time);
            turns[t].values.insert(turns[t].values.end(), {place.turn.x, place.turn.y, place.turn.z, place.turn.w});
            moves[t].values.insert(moves[t].values.end(), {place.at.x, place.at.y, place.at.z});
        }
    }
    const auto keep = [&](Track& track, Track::Of of, std::size_t joint, const float* rest) {
        if (track.times.empty()) return;
        track.of = of, track.index = std::uint32_t(joint);
        const auto w = track.width();
        bool still = true;
        for (std::size_t i = 0; i < track.values.size() && still; ++i) still = std::abs(track.values[i] - rest[i % w]) < 1e-6f;
        if (!still) out.tracks.push_back(std::move(track));
    };
    for (std::size_t t = 0; t < count; ++t) keep(turns[t], Track::Rotation, t, &to.rest.joints[t].turn.x), keep(moves[t], Track::Position, t, &to.rest.joints[t].at.x);
    return out;
}
}
