// What scripts tell and ask, and the registration. src/ is the only caller, so wrong arguments are a mistake of the package.
#include "Animation.hpp"

namespace anim {
namespace {
using namespace haniya::ext;
Animation& self(void* user) { return *static_cast<Animation*>(user); }

struct Args {
    const HaniyaValue* all;
    uint32_t count;
    const HaniyaValue& at(uint32_t i) const {
        if (i >= count) wrong("an argument is missing");
        return all[i];
    }
    double number(uint32_t i) const {
        if (at(i).kind != HANIYA_ARG_F64) wrong("expected a number");
        return at(i).as.f64;
    }
    std::string text(uint32_t i) const {
        if (at(i).kind != HANIYA_ARG_STRING) wrong("expected text");
        return {at(i).as.str.ptr, at(i).as.str.len};
    }
    std::vector<std::string> names(uint32_t i) const { return lines(text(i)); }
    Entity entity(uint32_t i) const {
        if (at(i).kind != HANIYA_ARG_U64) wrong("expected an entity");
        return at(i).as.u64;
    }
    template<class T> std::vector<T> list(uint32_t i) const {
        std::span<const T> out;
        if (!asSpan(at(i), out)) wrong("expected a TypedArray of another type");
        return {out.begin(), out.end()};
    }
};
using Fn = void (*)(Animation&, const Args&, HaniyaValue& out);
template<Fn fn> int32_t run(void* user, const HaniyaValue* args, uint32_t count, HaniyaValue* out, HaniyaExtError* err) {
    return caught(err, [&] { fn(self(user), {args, count}, *out); });
}

// entity, layer, clips, their shares, [fade, speed, loop, leave, time, restart]; time below 0 is none.
void play(Animation& s, const Args& a, HaniyaValue&) {
    s.later(a.entity(0), [number = int(a.number(1)), names = a.names(2), shares = a.list<float>(3), n = a.list<float>(4)](Animator& of) {
        std::vector<Playing> clips;
        for (std::size_t i = 0; i < names.size(); ++i) clips.push_back({names[i], shares[i], &of.library->need(names[i])});
        auto& layer = of.layer(number);
        const auto same = [&](const Group& g) {
            return g.clips.size() == clips.size() && std::equal(clips.begin(), clips.end(), g.clips.begin(), [](const Playing& x, const Playing& y) { return x.name == y.name; });
        };
        const bool comes = layer.groups.empty() || layer.toward <= 0;
        const float fade = n[0];
        if (comes) {
            const bool now = fade <= 0 || (number == 0 && layer.groups.empty());
            layer.toward = 1, layer.rate = now ? 0 : 1 / fade;
            if (now) layer.shown = 1;
            else if (layer.groups.empty()) layer.shown = 0;
        }
        // The same again goes on; only what is new about it changes.
        if (layer.groups.empty() || !same(layer.groups.back()) || n[5] != 0 || (comes && layer.groups.back().ended)) {
            Group next;
            next.fade = fade > 0 ? 1 / fade : 0, next.weight = layer.groups.empty() || fade <= 0 ? 1.f : 0.f;
            if (next.weight >= 1) layer.groups.clear();
            layer.groups.push_back(std::move(next));
            if (n[1] < 0 && n[4] < 0) layer.groups.back().phase = 1;
        }
        auto& g = layer.groups.back();
        g.clips = std::move(clips), g.speed = n[1], g.loop = n[2] != 0, g.leave = n[3];
        if (n[4] >= 0) {
            const float length = g.seconds();
            g.phase = length > 0 ? double(n[4]) / length : 0, g.ended = false;
            g.phase = g.loop ? g.phase - std::floor(g.phase) : std::min(g.phase, 1.);
        }
    });
}
// entity, layer, fade
void stop(Animation& s, const Args& a, HaniyaValue&) {
    s.later(a.entity(0), [number = int(a.number(1)), fade = float(a.number(2))](Animator& of) {
        for (auto& layer : of.layers)
            if (layer.number == number) layer.toward = 0, layer.rate = fade > 0 ? 1 / fade : 0;
    });
}
// entity, layer, [weight, additive], the clip it is counted from, joints of the mask, their weights
void layer(Animation& s, const Args& a, HaniyaValue&) {
    s.later(a.entity(0), [number = int(a.number(1)), n = a.list<float>(2), from = a.text(3), joints = a.names(4), weights = a.list<float>(5)](Animator& of) {
        auto& layer = of.layer(number);
        layer.weight = n[0], layer.additive = n[1] != 0, layer.from = from;
        layer.mask.clear();
        for (std::size_t i = 0; i < joints.size(); ++i) layer.mask.push_back({joints[i], weights[i]});
        auto goals = std::move(of.goals);
        of.bind();
        of.goals = std::move(goals);
    });
}
// entity, kind, joints, values
void goal(Animation& s, const Args& a, HaniyaValue&) {
    s.later(a.entity(0), [kind = Goal::Kind(std::uint32_t(a.number(1))), names = a.names(2), values = a.list<float>(3)](Animator& of) {
        const auto& model = of.model();
        Goal g{kind, {}, values};
        for (const auto& name : names) g.joints.push_back(model.need(name));
        if (kind == Goal::Reach && g.joints.size() != 3) {
            const int end = g.joints.back(), mid = model.joints[std::size_t(end)].parent, top = mid < 0 ? -1 : model.joints[std::size_t(mid)].parent;
            if (top < 0) wrong(model.key + ": " + names.back() + " has no two joints above it that could bend");
            g.joints = {top, mid, end};
        }
        of.goals.push_back(std::move(g));
    });
}
// entity, hips, feet, for each [height, normal], [weight, speed]
void feet(Animation& s, const Args& a, HaniyaValue&) {
    s.later(a.entity(0), [hips = a.text(1), names = a.names(2), n = a.list<float>(3), how = a.list<float>(4)](Animator& of) {
        auto& f = of.feet;
        f.toward = how[0], f.speed = how[1];
        if (names.empty()) return;
        of.model().need(hips);
        f.hips = hips;
        if (f.all.size() != names.size()) f.all.assign(names.size(), {}), f.drop = 0;
        for (std::size_t i = 0; i < names.size(); ++i) {
            of.model().need(names[i]);
            auto& foot = f.all[i];
            foot.joint = names[i], foot.wanted = n[i * 4], foot.wantedNormal = {n[i * 4 + 1], n[i * 4 + 2], n[i * 4 + 3]};
        }
    });
}
// entity, shapes, how much of each; not a number lets the clips decide again.
void shapes(Animation& s, const Args& a, HaniyaValue&) {
    s.later(a.entity(0), [names = a.names(1), values = a.list<float>(2)](Animator& of) {
        for (std::size_t i = 0; i < names.size(); ++i) {
            of.model().morph(names[i]);
            std::erase_if(of.shapes, [&](const Masked& m) { return m.joint == names[i]; });
            if (values[i] == values[i]) of.shapes.push_back({names[i], values[i]});
        }
    });
}
// clip, or model "\n" clip; names; seconds
void marks(Animation& s, const Args& a, HaniyaValue&) {
    auto& list = s.marks[a.text(0)];
    list.clear();
    const auto names = a.names(1);
    const auto times = a.list<float>(2);
    for (std::size_t i = 0; i < names.size(); ++i) list.emplace_back(times[i], names[i]);
    std::sort(list.begin(), list.end());
}
void ready(Animation& s, const Args& a, HaniyaValue& out) {
    const auto* of = s.all.find(a.entity(0));
    out = makeBool(of && of->library && of->posed);
}
// entity, seconds: move and turn
void motion(Animation& s, const Args& a, HaniyaValue& out) {
    const auto step = motionOf(s.need(a.entity(0)), float(a.number(1)));
    s.answers.numbers = {step.move.x, step.move.y, step.move.z, step.turn.x, step.turn.y, step.turn.z, step.turn.w};
    out = makeBuffer(std::span<const float>(s.answers.numbers));
}
// entity, joints (none: all), seconds ahead or below 0 for the pose that is shown: ten numbers for each, in the entity
void joints(Animation& s, const Args& a, HaniyaValue& out) {
    auto& of = s.need(a.entity(0));
    const auto& model = of.model();
    const auto ahead = float(a.number(2));
    if (ahead >= 0 && (of.aheadBy != ahead || of.aheadTick != s.tick)) {
        auto layers = of.layers;
        advance(of, layers, ahead, nullptr, nullptr);
        Pose pose;
        blend(of, layers, pose);
        model.stand(pose, of.ahead);
        of.aheadBy = ahead, of.aheadTick = s.tick;
    }
    const auto& from = ahead >= 0 ? of.ahead : of.joints.empty() ? model.restJoints : of.joints;
    auto& n = s.answers.numbers;
    n.clear();
    const auto put = [&](const Matrix& m) {
        const auto p = placeOf(m);
        const auto* v = &p.at.x;
        n.insert(n.end(), v, v + 10);
    };
    const auto names = a.names(1);
    for (const auto& name : names) put(from[std::size_t(model.need(name))]);
    if (names.empty()) for (const auto& m : from) put(m);
    out = makeBuffer(std::span<const float>(n));
}

std::string quoted(std::string_view text) {
    std::string out = "\"";
    for (const char c : text) {
        if (c == '"' || c == '\\') out += '\\', out += c;
        else if (static_cast<unsigned char>(c) < 32) {
            constexpr char hex[] = "0123456789abcdef";
            out += "\\u00", out += hex[c >> 4 & 15], out += hex[c & 15];
        } else out += c;
    }
    return out + '"';
}
std::string number(double v) { return std::to_string(v); }
// What an entity plays, as JSON.
void state(Animation& s, const Args& a, HaniyaValue& out) {
    const auto& of = s.need(a.entity(0));
    const auto& model = of.model();
    std::string text = "{\"model\":" + quoted(model.key) + ",\"playing\":[";
    bool first = true;
    for (const auto& l : of.layers) {
        float covered = 0;  // By those after it.
        std::string part;
        for (auto g = l.groups.size(); g-- > 0;) {
            const auto& group = l.groups[g];
            const float weight = (1 - covered) * (g ? group.weight : 1);
            covered += weight;
            float sum = 0;
            for (const auto& p : group.clips) sum += p.share;
            for (const auto& p : group.clips)
                part = "{\"layer\":" + std::to_string(l.number) + ",\"clip\":" + quoted(p.name) + ",\"time\":" + number(group.phase * p.clip->seconds) + ",\"seconds\":" + number(p.clip->seconds) +
                       ",\"weight\":" + number(weight * l.weight * l.shown * (sum > 0 ? p.share / sum : 0)) + ",\"speed\":" + number(group.speed * of.speed) + ",\"loop\":" + (group.loop ? "true" : "false") + ",\"ended\":" + (group.ended ? "true" : "false") + "}" + (part.empty() ? "" : ",") + part;
        }
        if (!part.empty()) text += (first ? "" : ",") + part, first = false;
    }
    text += "],\"clips\":[";
    first = true;
    for (const auto& [name, clip] : of.library->clips) text += (first ? "" : ",") + quoted(name), first = false;
    text += "],\"joints\":[";
    for (std::size_t i = 0; i < model.joints.size(); ++i) text += (i ? "," : "") + quoted(model.joints[i].name);
    text += "],\"shapes\":{";
    for (std::size_t i = 0; i < model.morphs.size(); ++i) text += (i ? "," : "") + quoted(model.morphs[i]) + ":" + number(i < of.morphs.size() ? of.morphs[i] : model.rest.morphs[i]);
    text += "},\"feet\":" + number(of.feet.weight) + "}";
    s.answers.text = std::move(text);
    out = makeString(s.answers.text);
}
void counts(Animation& s, const Args&, HaniyaValue& out) {
    double playing = 0;
    auto& list = s.answers.entities;
    list.clear();
    s.all.each([&](Animator& a) {
        list.push_back(a.entity);
        for (const auto& l : a.layers) playing += double(l.groups.size());
    });
    s.answers.counts = {double(list.size()), playing, s.milliseconds};
    out = makeBuffer(std::span<const double>(s.answers.counts));
}
void entities(Animation& s, const Args&, HaniyaValue& out) { out = makeBuffer(std::span<const Entity>(s.answers.entities)); }
void save(Animation& s, const Args&, HaniyaValue& out) {
    s.answers.entities.clear();
    s.answers.text = toText(s.save(s.answers.entities));
    out = makeString(s.answers.text);
}
void restore(Animation& s, const Args& a, HaniyaValue&) { s.restore(fromText(a.text(0)), a.list<Entity>(1)); }

int32_t begin(void* user, const HaniyaSystemCtx* ctx, HaniyaExtError* err) {
    return caught(err, [&] { self(user).begin(ctx); });
}
int32_t update(void* user, const HaniyaSystemCtx* ctx, HaniyaExtError* err) {
    return caught(err, [&] { self(user).update(ctx); });
}
}  // namespace

int32_t start(const HaniyaHostApi* api, HaniyaExtensionDesc* desc, HaniyaExtError* err) {
    if (!Host(api).valid()) return fail(err, HANIYA_EXT_UNSUPPORTED, "the package was built for another engine");
    auto own = std::make_unique<Animation>(api);
    const auto& host = own->host;
    struct Entry {
        const char *name, *signature;
        HaniyaTsNativeFn fn;
    };
    constexpr Entry functions[]{
        {"anim_play", "(entity: EntityId, layer: number, clips: string, shares: Float32Array, how: Float32Array) => void", run<play>},
        {"anim_stop", "(entity: EntityId, layer: number, fade: number) => void", run<stop>},
        {"anim_layer", "(entity: EntityId, layer: number, how: Float32Array, from: string, joints: string, weights: Float32Array) => void", run<layer>},
        {"anim_goal", "(entity: EntityId, kind: number, joints: string, values: Float32Array) => void", run<goal>},
        {"anim_feet", "(entity: EntityId, hips: string, feet: string, ground: Float32Array, how: Float32Array) => void", run<feet>},
        {"anim_shapes", "(entity: EntityId, names: string, values: Float32Array) => void", run<shapes>},
        {"anim_marks", "(clip: string, names: string, times: Float32Array) => void", run<marks>},
        {"anim_ready", "(entity: EntityId) => boolean", run<ready>},
        {"anim_motion", "(entity: EntityId, seconds: number) => Float32Array", run<motion>},
        {"anim_joints", "(entity: EntityId, joints: string, ahead: number) => Float32Array", run<joints>},
        {"anim_state", "(entity: EntityId) => string", run<state>},
        {"anim_counts", "() => Float64Array", run<counts>},
        {"anim_entities", "() => BigUint64Array", run<entities>},
        {"anim_save", "() => string", run<save>},
        {"anim_restore", "(state: string, entities: BigUint64Array) => void", run<restore>},
    };
    for (const auto& f : functions)
        if (const auto code = host.registerFunction(f.name, f.signature, f.fn, own.get(), err)) return code;
    constexpr HaniyaEventField ended[]{{"entity", HANIYA_FIELD_ENTITY}, {"clip", HANIYA_FIELD_STRING}, {"layer", HANIYA_FIELD_F32}};
    constexpr HaniyaEventField mark[]{{"entity", HANIYA_FIELD_ENTITY}, {"clip", HANIYA_FIELD_STRING}, {"name", HANIYA_FIELD_STRING}, {"layer", HANIYA_FIELD_F32}, {"weight", HANIYA_FIELD_F32}};
    if (const auto code = host.registerEvent("animation.Ended", ended, err)) return code;
    if (const auto code = host.registerEvent("animation.Mark", mark, err)) return code;
    constexpr const char* reads[]{"animation.Animator", "animation.Drives", "core.Bone"};
    constexpr const char* writes[]{"core.Transform", "core.Pose", "animation.Ended", "animation.Mark"};
    if (const auto code = host.registerSystem("animation.begin", HANIYA_PHASE_BEGIN, {reads, 1}, {}, begin, own.get(), {}, {}, err)) return code;
    if (const auto code = host.registerSystem("animation.update", HANIYA_PHASE_POST_GAME, reads, writes, update, own.get(), {}, {}, err)) return code;
    desc->struct_size = sizeof(*desc);
    desc->name = "animation_gltf", desc->version = "1.0.0", desc->license = "MIT";
    desc->state = own.release();
    return HANIYA_EXT_OK;
}
}  // namespace anim

extern "C" HANIYA_EXT_EXPORT int32_t haniya_extension_register(const HaniyaHostApi* host, HaniyaExtensionDesc* desc, HaniyaExtError* err) { return anim::start(host, desc, err); }
extern "C" HANIYA_EXT_EXPORT void haniya_extension_unregister(void* state) { delete static_cast<anim::Animation*>(state); }
