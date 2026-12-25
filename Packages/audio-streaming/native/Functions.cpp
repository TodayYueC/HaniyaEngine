// What scripts tell, and the registration.
#include "Pack.hpp"
#include "Score.hpp"
#include <cstring>

namespace audio {
namespace {
using namespace haniya::ext;

// src/ is the only caller, so what is wrong with the kinds of arguments is a mistake of the package.
struct Args {
    const HaniyaValue* all;
    std::uint32_t count;
    const HaniyaValue& at(std::uint32_t i, std::uint32_t kind) const {
        if (i >= count || all[i].kind != kind) wrong("argument " + std::to_string(i) + " is of another kind");
        return all[i];
    }
    double number(std::uint32_t i) const { return at(i, HANIYA_ARG_F64).as.f64; }
    bool flag(std::uint32_t i) const { return at(i, HANIYA_ARG_BOOL).as.b != 0; }
    std::string text(std::uint32_t i) const { return {at(i, HANIYA_ARG_STRING).as.str.ptr, at(i, HANIYA_ARG_STRING).as.str.len}; }
    Entity entity(std::uint32_t i) const { return at(i, HANIYA_ARG_U64).as.u64; }
    template<class T> std::span<const T> span(std::uint32_t i) const {
        std::span<const T> out;
        if (i >= count || !asSpan(all[i], out)) wrong("argument " + std::to_string(i) + " is of another kind");
        return out;
    }
};
using Fn = void (*)(Score&, const Args&, HaniyaValue& out);
template<Fn fn> std::int32_t run(void* user, const HaniyaValue* args, std::uint32_t count, HaniyaValue* out, HaniyaExtError* err) {
    return caught(err, [&] { fn(*static_cast<Score*>(user), {args, count}, *out); });
}
bool given(double v) { return v == v; }

void configure(Score& s, const Args& a, HaniyaValue&) {
    const auto v = a.span<double>(0);
    if (given(v[0])) s.options.voices = std::uint32_t(std::max(v[0], 0.));
    if (given(v[1])) s.options.headphones = v[1] != 0;
    if (given(v[2])) {
        if (v[2] <= 0) wrong("audio.configure: fast is above 0");
        s.options.fast = float(v[2]);
    }
}
std::shared_ptr<Track> fresh(const Args& a, double rate) {
    if (!(rate >= 1) || rate != std::floor(rate) || rate > 4e9) wrong("rate is samples per second, such as 48000", HANIYA_EXT_OUT_OF_RANGE);
    auto t = std::make_shared<Track>();
    t->key = a.text(0), t->rate = std::uint32_t(rate);
    if (t->key.empty()) wrong("give the sound a name");
    return t;
}
// name, samples, rate, channels
void put(Score& s, const Args& a, HaniyaValue&) {
    auto t = fresh(a, a.number(2));
    const auto samples = a.span<float>(1);
    t->channels = std::uint32_t(a.number(3));
    if ((t->channels != 1 && t->channels != 2) || samples.empty() || samples.size() % t->channels) wrong("give one number for each channel of every moment, with 1 or 2 channels");
    for (std::size_t i = 0; i < samples.size(); ++i) if (!std::isfinite(samples[i])) wrong("sample " + std::to_string(i) + " is not a finite number");
    t->own.assign(samples.begin(), samples.end());
    t->samples = t->own.data(), t->frames = samples.size() / t->channels;
    s.put[t->key] = std::move(t);
}
// name, rate
void open(Score& s, const Args& a, HaniyaValue&) {
    auto t = fresh(a, a.number(1));
    t->live = std::make_shared<Track::Live>();
    s.put[t->key] = std::move(t);
}
Track::Live& live(Score& s, const std::string& name) {
    const auto found = s.put.find(name);
    if (found == s.put.end() || !found->second->live) wrong("audio.open did not make \"" + name + "\"", HANIYA_EXT_MISSING);
    return *found->second->live;
}
// name, samples, channels
void write(Score& s, const Args& a, HaniyaValue&) {
    auto& to = live(s, a.text(0));
    const auto samples = a.span<float>(1);
    const auto channels = std::size_t(a.number(2));
    if ((channels != 1 && channels != 2) || samples.size() % channels) wrong("give one number for each channel of every moment, with 1 or 2 channels");
    for (std::size_t i = 0; i < samples.size(); ++i) if (!std::isfinite(samples[i])) wrong("sample " + std::to_string(i) + " is not a finite number");
    std::lock_guard guard(to.lock);
    for (std::size_t i = 0; i < samples.size(); i += channels) to.waiting.push_back(samples[i]), to.waiting.push_back(samples[i + channels - 1]);
    to.all += samples.size() / channels;
}
void end(Score& s, const Args& a, HaniyaValue&) {
    auto& to = live(s, a.text(0));
    std::lock_guard guard(to.lock);
    to.ended = true;
}
void drop(Score& s, const Args& a, HaniyaValue& out) { out = makeBool(s.put.erase(a.text(0)) != 0); }
void has(Score& s, const Args& a, HaniyaValue& out) { out = makeBool(s.put.contains(a.text(0))); }

// In the order of the fields of `Change` in src/index.ts; what is NaN stays.
struct Values {
    std::span<const double> v;
    double get(std::size_t i) const { return i < v.size() ? v[i] : std::numeric_limits<double>::quiet_NaN(); }
    void fade(std::size_t i, Fade& to, float seconds) const { if (given(get(i))) to.set(float(get(i)), seconds); }
    void number(std::size_t i, float& to) const { if (given(get(i))) to = float(get(i)); }
};
void apply(Sound& s, const Values& v) {
    const float seconds = given(v.get(0)) ? float(v.get(0)) : 0;
    v.fade(1, s.gain, seconds), v.fade(2, s.rate, seconds), v.fade(3, s.pan, seconds), v.fade(4, s.muffled, seconds);
    if (given(v.get(5))) s.loops = v.get(5) != 0;
    if (given(v.get(6))) s.paused = v.get(6) != 0;
    if (given(v.get(7))) s.how.priority = std::int32_t(v.get(7));
    v.number(8, s.how.near), v.number(9, s.how.far), v.number(10, s.how.spread), v.number(11, s.how.inner), v.number(12, s.how.outer), v.number(13, s.how.outside);
    v.number(14, s.how.doppler), v.number(15, s.how.air), v.number(16, s.how.reverb);
    if (given(v.get(17))) s.how.curve = Curve(std::uint8_t(v.get(17)));
    if (given(v.get(18))) s.place = Place::At, s.at = {float(v.get(18)), float(v.get(19)), float(v.get(20))}, s.known = false, s.velocity = {};
}
// sound, bus, entity or 0, values, [fadeIn, startAt, wait, after, mark]
void play(Score& s, const Args& a, HaniyaValue& out) {
    Sound one;
    one.key = a.text(0), one.bus = a.text(1), one.entity = a.entity(2);
    const Values values{a.span<double>(3)};
    apply(one, values);
    one.asks = !given(values.get(5));
    if (one.entity) one.place = Place::On;
    const auto when = a.span<double>(4);
    one.fadeIn = float(when[0]);
    one.seconds = when[2] > 0 ? -when[2] * one.rate.now : when[1];
    one.after = std::uint64_t(when[3]), one.mark = when[4];
    if (one.after) one.seconds = 0;
    out = makeF64(double(s.play(std::move(one))));
}
Sound* sound(Score& s, const Args& a) {
    const auto id = std::uint64_t(a.number(0));
    if (!id || id >= s.next) wrong("not what audio.play returned");
    return s.find(id);  // Null when it has ended.
}
void change(Score& s, const Args& a, HaniyaValue& out) {
    auto* one = sound(s, a);
    if (one) apply(*one, {a.span<double>(1)});
    out = makeBool(one != nullptr);
}
void stop(Score& s, const Args& a, HaniyaValue&) { if (const auto* one = sound(s, a)) s.stop(one->id, float(a.number(1))); }
void seek(Score& s, const Args& a, HaniyaValue&) { if (auto* one = sound(s, a)) s.seek(*one, a.number(1)); }
void time(Score& s, const Args& a, HaniyaValue& out) {
    const auto* one = sound(s, a);
    out = makeF64(one ? std::max(one->seconds, 0.) : -1);
}
void waiting(Score& s, const Args& a, HaniyaValue& out) {
    const auto name = a.text(0);
    auto& to = live(s, name);
    double played = 0;
    for (const auto& [_, one] : s.sounds) if (one.key == name) played = one.seconds;
    std::lock_guard guard(to.lock);
    out = makeF64(double(to.all) / s.put.find(name)->second->rate - played);
}
void pause(Score& s, const Args& a, HaniyaValue&) { s.paused[a.text(0)] = a.flag(1); }
// bus, kind and 8 numbers of each effect, the buses that they listen to
void effects(Score& s, const Args& a, HaniyaValue&) {
    const auto v = a.span<double>(1);
    auto by = a.text(2);
    std::vector<EffectSettings> all;
    for (std::size_t i = 0; i + 9 <= v.size(); i += 9) {
        EffectSettings e;
        e.kind = EffectKind(std::uint32_t(v[i]));
        for (std::size_t k = 0; k < 8; ++k) e.v[k] = float(v[i + 1 + k]);
        const auto end = std::min(by.find('\n'), by.size());
        e.by = by.substr(0, end), by.erase(0, end + 1);
        all.push_back(std::move(e));
    }
    s.bus(a.text(0), std::move(all));
}
// What the head of a track says: seconds, from, to, loudness, gain, peak, rate
void about(Score& s, const Args& a, HaniyaValue& out) {
    const auto bytes = a.span<std::uint8_t>(0);
    const Head h = headOf({reinterpret_cast<const char*>(bytes.data()), bytes.size()}, "this");
    const double r = h.rate;
    s.answers.numbers = {double(h.frames) / r, h.loop.last ? double(h.loop.first) / r : -1, double(h.loop.last) / r, h.loudness, h.gain, h.peak, r};
    out = makeBuffer(std::span<const double>(s.answers.numbers));
}
// For each sound: id, seconds, how loud, how far, whether it is heard; and their keys.
void list(Score& s, const Args&, HaniyaValue& out) {
    auto& v = s.answers.numbers;
    v = {double(s.player.playing()), double(s.player.starved()), double(s.ears.there), s.ears.at.x, s.ears.at.y, s.ears.at.z};
    for (const auto& [id, one] : s.sounds) v.insert(v.end(), {double(id), one.seconds, one.loud, one.away, double(one.real), double(one.paused)});
    out = makeBuffer(std::span<const double>(v));
}
void keys(Score& s, const Args&, HaniyaValue& out) {
    s.answers.text.clear();
    for (const auto& [_, one] : s.sounds) s.answers.text += one.key + "\n";
    out = makeString(s.answers.text);
}
void save(Score& s, const Args&, HaniyaValue& out) {
    s.answers.entities.clear();
    s.answers.text = toText(s.save(s.answers.entities));
    out = makeString(s.answers.text);
}
void saved(Score& s, const Args&, HaniyaValue& out) { out = makeBuffer(std::span<const Entity>(s.answers.entities)); }
void restore(Score& s, const Args& a, HaniyaValue&) {
    const auto list = a.span<Entity>(1);
    s.restore(fromText(a.text(0)), {list.begin(), list.end()});
}

std::int32_t ready(void* user, const HaniyaSystemCtx* ctx, HaniyaExtError* err) {
    return caught(err, [&] { static_cast<Score*>(user)->ready(ctx); });
}
std::int32_t step(void* user, const HaniyaSystemCtx* ctx, HaniyaExtError* err) {
    return caught(err, [&] { static_cast<Score*>(user)->step(ctx); });
}

std::int32_t start(const HaniyaHostApi* api, HaniyaExtensionDesc* desc, HaniyaExtError* err) {
    if (!Host(api).valid()) return fail(err, HANIYA_EXT_UNSUPPORTED, "the package was built for another engine");
    auto own = std::make_unique<Score>(api);
    const auto& host = own->host;
    struct Entry {
        const char *name, *signature;
        HaniyaTsNativeFn fn;
    };
    constexpr Entry functions[]{
        {"audio_configure", "(options: Float64Array) => void", run<configure>},
        {"audio_put", "(name: string, samples: Float32Array, rate: number, channels: number) => void", run<put>},
        {"audio_open", "(name: string, rate: number) => void", run<open>},
        {"audio_write", "(name: string, samples: Float32Array, channels: number) => void", run<write>},
        {"audio_end", "(name: string) => void", run<end>},
        {"audio_waiting", "(name: string) => number", run<waiting>},
        {"audio_drop", "(name: string) => boolean", run<drop>},
        {"audio_has", "(name: string) => boolean", run<has>},
        {"audio_play", "(sound: string, bus: string, entity: EntityId, values: Float64Array, when: Float64Array) => number", run<play>},
        {"audio_change", "(sound: number, values: Float64Array) => boolean", run<change>},
        {"audio_stop", "(sound: number, fade: number) => void", run<stop>},
        {"audio_seek", "(sound: number, seconds: number) => void", run<seek>},
        {"audio_time", "(sound: number) => number", run<time>},
        {"audio_pause", "(bus: string, paused: boolean) => void", run<pause>},
        {"audio_effects", "(bus: string, effects: Float64Array, by: string) => void", run<effects>},
        {"audio_about", "(track: Uint8Array) => Float64Array", run<about>},
        {"audio_list", "() => Float64Array", run<list>},
        {"audio_keys", "() => string", run<keys>},
        {"audio_save", "() => string", run<save>},
        {"audio_saved", "() => BigUint64Array", run<saved>},
        {"audio_restore", "(state: string, entities: BigUint64Array) => void", run<restore>},
    };
    for (const auto& f : functions)
        if (const auto code = host.registerFunction(f.name, f.signature, f.fn, own.get(), err)) return code;
    if (const auto code = registerPacking(host, err)) return code;
    constexpr HaniyaEventField ended[]{{"sound", HANIYA_FIELD_F64}, {"entity", HANIYA_FIELD_ENTITY}};
    if (const auto code = host.registerEvent("audio.Ended", ended, err)) return code;
    if (const auto code = host.registerMixer("audio-streaming", [](void* user, const HaniyaMixBlock* block) { static_cast<Score*>(user)->player.mix(*block); }, own.get(), err)) return code;
    constexpr const char* reads[]{"audio.Speaker", "audio.Room", "audio.Ears", "core.Transform", "core.Lens"};
    constexpr const char* plays[]{"audio.Speaker"};
    constexpr const char* writes[]{"audio.Ended"};
    if (const auto code = host.registerSystem("audio.ready", HANIYA_PHASE_BEGIN, {}, plays, ready, own.get(), {}, {}, err)) return code;
    if (const auto code = host.registerSystem("audio.step", HANIYA_PHASE_PUBLISH, reads, writes, step, own.get(), {}, {}, err)) return code;
    desc->struct_size = sizeof(*desc);
    desc->name = "audio_streaming", desc->version = "1.0.0", desc->license = "MIT";
    desc->state = own.release();
    return HANIYA_EXT_OK;
}
}
}

extern "C" HANIYA_EXT_EXPORT std::int32_t haniya_extension_register(const HaniyaHostApi* host, HaniyaExtensionDesc* desc, HaniyaExtError* err) { return audio::start(host, desc, err); }
extern "C" HANIYA_EXT_EXPORT void haniya_extension_unregister(void* state) { delete static_cast<audio::Score*>(state); }
