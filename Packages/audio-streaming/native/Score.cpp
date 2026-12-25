#include "Score.hpp"

namespace audio {
using namespace haniya::ext;
namespace {
constexpr float kQuiet = 0.0003f;  // Some 70 dB below the loudest; not worth decoding.
V3 vec(const float* p) { return {p[0], p[1], p[2]}; }
Curve curveOf(std::string_view name) {
    if (name == "natural") return Curve::Natural;
    if (name == "linear") return Curve::Linear;
    if (name == "none") return Curve::None;
    wrong("curve \"" + std::string(name) + "\" is not \"natural\", \"linear\" or \"none\"");
}
}

Score::Score(const HaniyaHostApi* api)
    : host(api),
      speakers_("audio.Speaker", {textColumn("sound"), {"playing", HANIYA_DTYPE_U8}, {"loop", HANIYA_DTYPE_U8}, {"gain"}, {"rate"}, textColumn("bus"), {"near"}, {"far"}, textColumn("curve"),
                                  {"spread"}, {"inner"}, {"outer"}, {"outside"}, {"doppler"}, {"air"}, {"reverb"}, {"muffled"}, {"priority", HANIYA_DTYPE_I32}}),
      rooms_("audio.Room", {{"size", HANIYA_DTYPE_F32, 3}, {"decay"}, {"damping"}, {"scale"}, {"before"}, {"level"}, {"edge"}}),
      ears_("audio.Ears", {}) {}

std::shared_ptr<const Track> Score::track(const HaniyaSystemCtx* ctx, const std::string& key) {
    if (const auto found = put.find(key); found != put.end()) return found->second;
    auto& known = tracks_[key];
    auto old = known.lock();
    HaniyaBufferView data{};
    HaniyaSoundDesc sound{};
    std::uint64_t version = 0;
    char text[512]{};
    HaniyaExtError err{0, text, sizeof(text)};
    const bool raw = ctx->data(ctx->ctx, key.c_str(), &data, &version, &err) == HANIYA_EXT_OK;
    if (!raw && ctx->sound(ctx->ctx, key.c_str(), &sound, &version, &err) != HANIYA_EXT_OK) {
        if (old) return old;  // It was unloaded, and what plays keeps it.
        throw Failure{err.code, text};
    }
    if (old && old->version == version) return old;
    auto made = std::make_shared<Track>();
    made->key = key, made->version = version;
    if (raw) fill(*made, {static_cast<const char*>(data.data), data.count});
    else {
        made->rate = sound.sample_rate, made->frames = sound.frames, made->samples = sound.samples, made->channels = sound.channels;
        if (sound.loop_last) made->loop = {sound.loop_first, sound.loop_last + 1};
    }
    call([&](HaniyaExtError* e) { return ctx->hold(ctx->ctx, key.c_str(), &made->held, e); });
    known = made;
    return made;
}

std::uint64_t Score::play(Sound s) {
    s.id = next++;
    return sounds.emplace(s.id, std::move(s)).first->first;
}
void Score::stop(std::uint64_t id, float fade) {
    const auto s = sounds.find(id);
    if (s == sounds.end()) return;
    if (s->second.real) message_.stops.push_back({id, fade});
    for (auto& [_, other] : sounds) if (other.after == id) other.after = 0;
    sounds.erase(s);
}
void Score::seek(Sound& s, double seconds) {
    s.seconds = std::max(seconds, 0.), s.after = 0;
    s.real = false, s.fadeIn = 0;  // The next step starts it there, in place of the one that plays.
}
void Score::bus(const std::string& name, std::vector<EffectSettings> effects) {
    message_.buses[name] = effects;
    effects_[name] = std::move(effects);
}
bool Score::stands(const Sound& s) const {
    const auto is = [&](std::string_view name) { const auto found = paused.find(name); return found != paused.end() && found->second; };
    return is("master") || is(s.bus);
}

void Score::ready(const HaniyaSystemCtx* ctx) {
    if (restoring_) back();
    if (ended_.empty()) return;
    const std::uint64_t* list = nullptr;
    std::size_t count = 0;
    HaniyaMutBufferView playing{};
    call([&](HaniyaExtError* err) { return ctx->entities(ctx->ctx, "audio.Speaker", &list, &count, err); });
    call([&](HaniyaExtError* err) { return ctx->query_column(ctx->ctx, "audio.Speaker", "playing", 1, &playing, err); });
    for (std::size_t row = 0; row < count; ++row) if (std::ranges::find(ended_, list[row]) != ended_.end()) static_cast<std::uint8_t*>(playing.data)[row] = 0;
}

void Score::speakers(const HaniyaSystemCtx* ctx) {
    using C = SpeakerColumn;
    auto& t = speakers_;
    t.read(ctx);
    for (const auto e : t.gone())
        if (const auto own = own_.find(e); own != own_.end()) stop(own->second, 0.1f), own_.erase(own);
    for (std::size_t row = 0; row < t.size(); ++row) {
        const auto e = t.entity(row);
        const bool again = std::ranges::find(ended_, e) != ended_.end();  // `playing` was made false since; true is new, then.
        if (t.state(row) == Row::Same && !again) continue;
        auto own = own_.find(e);
        const bool fresh = again || t.state(row) == Row::New || t.changed(row, C::Sound);
        if (own != own_.end() && (!t.flag(C::Playing, row) || fresh)) stop(own->second, 0.05f), own_.erase(own), own = own_.end();
        if (!t.flag(C::Playing, row) || t.text(C::Sound, row).empty()) continue;
        if (own == own_.end()) {
            if (!fresh && !t.changed(row, C::Playing)) continue;  // It has ended.
            Sound s;
            s.key = t.text(C::Sound, row), s.entity = s.speaker = e, s.place = Place::On;
            own = own_.emplace(e, play(std::move(s))).first;
        }
        auto& s = sounds.at(own->second);
        const auto n = [&](std::size_t column) { return t.number(column, row); };
        const bool moved = s.bus != t.text(C::Bus, row);
        s.bus = t.text(C::Bus, row), s.loops = t.flag(C::Loop, row);
        if (moved && s.real) seek(s, s.seconds);
        s.gain.set(n(C::Gain), 0), s.rate.set(n(C::Rate), 0), s.muffled.set(n(C::Muffled), 0);
        s.how = {n(C::Near), n(C::Far), n(C::Spread), n(C::Inner), n(C::Outer), n(C::Outside), n(C::Doppler), n(C::Air), n(C::Reverb), curveOf(t.text(C::Curve, row)), *t.at<std::int32_t>(C::Priority, row)};
        if (!(s.rate.to > 0)) wrong("Speaker.rate of " + nameOf(ctx, e) + " must be above 0; playing stops it");
    }
    ended_.clear();
}

void Score::listen(const HaniyaSystemCtx* ctx, float dt) {
    ears_.read(ctx);
    Ears now;
    Entity at = ears_.size() ? ears_.entity(0) : 0;
    if (!at) {  // The first camera that shows the world.
        const char* lens = "core.Lens";
        std::int32_t lowest = std::numeric_limits<std::int32_t>::max();
        bool deep = false;
        call([&](HaniyaExtError* err) {
            return query(ctx, {&lens, 1}, [&](const HaniyaBatch& batch) -> std::int32_t {
                const auto flat = column<std::uint8_t>(batch, lens, "orthographic", err);
                const auto height = column<float>(batch, lens, "height", err);
                const auto order = column<std::int32_t>(batch, lens, "order", err);
                for (std::uint32_t i = 0; i < batch.count; ++i) {
                    const bool better = !at || (!flat[i] && !deep) || (deep == !flat[i] && order[i] < lowest);  // One with depth before an interface.
                    if (better) at = batch.entities[i], lowest = order[i], deep = !flat[i], now.flat = flat[i] != 0, now.height = height[i];
                }
                return HANIYA_EXT_OK;
            }, err);
        });
    }
    if (at) {
        HaniyaPose p{};
        call([&](HaniyaExtError* err) { return ctx->poses(ctx->ctx, &at, 1, &p, err); });
        now.there = true, now.at = vec(p.position), now.turned = {p.rotation[0], p.rotation[1], p.rotation[2], p.rotation[3]};
        if (ears.there) now.velocity = (now.at - ears.at) * (1 / dt);
    }
    ears = now;
}

void Score::places(const HaniyaSystemCtx* ctx, float dt) {
    for (auto& [id, s] : sounds) {
        if (s.place == Place::On) {
            HaniyaPose p{};
            if (ctx->poses(ctx->ctx, &s.entity, 1, &p, nullptr) != HANIYA_EXT_OK) s.place = Place::At, s.velocity = {}, s.entity = 0;  // It stays where that was.
            else {
                const V3 now = vec(p.position);
                s.velocity = s.known ? (now - s.at) * (1 / dt) : V3{};
                s.at = now, s.turned = {p.rotation[0], p.rotation[1], p.rotation[2], p.rotation[3]};
            }
        }
        arrive(s);
        s.known = true;
    }
}

void Score::pass(const HaniyaSystemCtx* ctx, float dt) {
    std::vector<std::pair<std::uint64_t, Entity>> ended;
    const bool any = std::ranges::any_of(sounds, [](const auto& s) { return s.second.after != 0; });
    for (auto& [id, s] : sounds) {
        if (s.after && !sounds.contains(s.after)) s.after = 0;
        s.gain.pass(dt), s.rate.pass(dt), s.pan.pass(dt), s.muffled.pass(dt);
        if (s.after || s.paused || stands(s)) continue;
        const double before = s.seconds;
        const double pace = s.rate.now * s.doppler;
        s.seconds += dt * pace;
        const auto& t = *s.track;
        // What waits for this one is later in the map, and passes this step as well.
        const auto starts = [&](Sound& other, double over) { other.after = 0, other.seconds = (over / pace - dt) * other.rate.now; };
        if (any)
            for (auto& [_, other] : sounds)
                if (other.after == id && other.mark > 0 && before < other.mark && s.seconds >= other.mark) starts(other, s.seconds - other.mark);
        if (t.live) {
            std::lock_guard guard(t.live->lock);
            const double there = double(t.live->all) / t.rate;
            if (s.seconds > there) {
                s.seconds = there;
                if (t.live->ended) ended.emplace_back(id, s.speaker);
            }
            continue;
        }
        const double first = double(t.loop.first) / t.rate, last = s.loops && t.loop.last ? double(t.loop.last) / t.rate : t.seconds();
        if (s.seconds < last) continue;
        if (s.loops && last > first) s.seconds = first + std::fmod(s.seconds - last, last - first);
        else {
            if (any) for (auto& [_, other] : sounds) if (other.after == id) starts(other, s.seconds - last);
            ended.emplace_back(id, s.speaker);
        }
    }
    for (const auto& [id, speaker] : ended) {
        sounds.erase(id);
        if (speaker) {
            own_.erase(speaker);
            ended_.push_back(speaker);
        }
        call([&](HaniyaExtError* err) { return emit(ctx, "audio.Ended", {{"sound", makeF64(double(id))}, {"entity", makeU64(speaker)}}, err); });
    }
}

// The loudest get a voice. The others go on in silence, and are where they would be when one hears them again.
void Score::choose() {
    std::vector<Sound*> order;
    std::vector<std::uint64_t> needed;
    for (auto& [_, s] : sounds) if (s.after) needed.push_back(s.after);
    for (auto& [id, s] : sounds) {
        const bool waited = std::ranges::find(needed, id) != needed.end();
        if (s.after || s.seconds < 0) { order.push_back(&s); continue; }  // Exact only when the player waits for it.
        if (waited || s.loud > (s.real ? kQuiet / 2 : kQuiet)) order.push_back(&s);
        else if (s.real) message_.stops.push_back({id, 0.05f}), s.real = false;
    }
    const auto weight = [](const Sound& s) { return std::pair{s.how.priority, s.loud * (s.real ? 1.25f : 1.f) + float(s.after != 0)}; };
    std::ranges::stable_sort(order, [&](const Sound* a, const Sound* b) { return weight(*a) > weight(*b); });
    for (std::size_t i = options.voices; i < order.size(); ++i)
        if (order[i]->real) message_.stops.push_back({order[i]->id, 0.05f}), order[i]->real = false;
    order.resize(std::min<std::size_t>(order.size(), options.voices));
    std::ranges::sort(order, {}, &Sound::id);
    ++group_;
    for (auto* s : order) {
        if (!s->real) {
            if (s->paused) continue;
            const auto& t = *s->track;
            Start start;
            start.id = s->id, start.bus = s->bus, start.aim = s->aim, start.after = s->after;
            if (const auto* first = find(s->after); first && s->mark > 0) start.at = std::max<std::uint64_t>(std::uint64_t(s->mark * first->track->rate), 1);
            start.wait = s->seconds < 0 ? -s->seconds / s->rate.now : 0;
            start.fade = s->seconds > 0 ? std::max(s->fadeIn, 0.02f) : s->fadeIn;
            const auto from = std::uint64_t(std::max(s->seconds, 0.) * t.rate);
            start.stream = std::make_shared<Stream>(s->track, s->loops, t.frames ? std::min(from, t.frames) : 0);
            if (!t.samples) start.group = group_, filler.add(start.stream);
            message_.starts.push_back(std::move(start));
            s->real = true, s->fadeIn = 0;
        }
        message_.tunes.push_back({s->id, s->aim, s->seconds, s->paused, s->loops});
    }
}

void Score::step(const HaniyaSystemCtx* ctx) {
    speakers(ctx);
    for (auto& [_, s] : sounds) {
        if (s.track) continue;
        s.track = track(ctx, s.key);
        if (std::exchange(s.asks, false)) s.loops = !s.track->file.empty() && s.track->loop.last > 0;
    }
    listen(ctx, ctx->dt);
    places(ctx, ctx->dt);
    rooms(ctx);
    choose();
    message_.step = ctx->dt;
    player.send(std::move(message_));
    message_ = {};
    pass(ctx, ctx->dt);
    ctx->set_metric(ctx->ctx, "audio.sounds", double(sounds.size()));
}
}
