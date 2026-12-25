#include "Player.hpp"

namespace audio {
namespace {
constexpr float kSoft = 0.008f;   // Seconds; hides the step where something begins or ends in the middle.
constexpr float kOpen = 20000;    // A low-pass above does nothing.
constexpr std::uint32_t kHead = 64;  // Frames, more than sound takes around a head.

float between(float a, float b, float c, float d, float t) {  // As the mixer of the engine: four points, exact at whole positions.
    const float c1 = 0.5f * (c - a), c2 = a - 2.5f * b + 2 * c - 0.5f * d, c3 = 0.5f * (d - a) + 1.5f * (b - c);
    return ((c3 * t + c2) * t + c1) * t + b;
}
}

void Player::send(Message&& m) {
    std::lock_guard guard(lock_);
    if (m.silence) waiting_.starts.clear(), waiting_.stops.clear(), waiting_.silence = true;
    std::ranges::move(m.starts, std::back_inserter(waiting_.starts));
    waiting_.stops.insert(waiting_.stops.end(), m.stops.begin(), m.stops.end());
    waiting_.tunes = std::move(m.tunes);
    for (auto& [bus, chain] : m.buses) waiting_.buses[bus] = std::move(chain);
    if (m.rooms) waiting_.rooms = m.rooms;
    waiting_.step = m.step;
}

void Player::tune(Voice& v, const Aim& a, float frames) {
    v.left.set(a.left, frames), v.right.set(a.right, frames), v.together.set(a.together, frames), v.send.set(a.send, frames);
    v.cut.set(a.cut >= kOpen ? 1 : cutOf(a.cut), frames), v.rate.set(a.rate, frames);
    for (std::size_t c = 0; c < 2; ++c) v.later[c].set(a.later[c] * rate_, frames), v.shades[c].set(a.shade[c], frames);
    if (v.delay.empty() && (a.later[0] != 0 || a.later[1] != 0)) v.delay.resize(kHead * 2);
}

void Player::begin(Start&& s) {
    auto v = std::make_unique<Voice>();
    for (auto& old : voices_)
        if (old->of.id == s.id) old->of.id = 0, old->stops = true, old->envelope.set(0, kSoft * rate_), v->leads |= old->leads;
    v->of = std::move(s);
    tune(*v, v->of.aim, 0);
    if (v->of.fade > 0) v->envelope = Glide(0), v->envelope.set(1, v->of.fade * rate_);
    if (v->of.after) {  // When that one is gone there is nothing to wait for.
        const auto there = std::ranges::find_if(voices_, [&](const auto& other) { return other->of.id == v->of.after; });
        if (there == voices_.end()) v->of.after = 0;
        else (*there)->leads = true;
    }
    v->from = std::int64_t(v->of.wait * rate_);
    const auto id = v->of.id;
    const bool leads = v->leads;
    voices_.push_back(std::move(v));
    if (leads) std::ranges::stable_partition(voices_, [&](const auto& other) { return other->of.after != id; });  // They stay behind it.
}

void Player::take() {
    {
        std::lock_guard guard(lock_);
        std::swap(now_, waiting_);
        waiting_ = {};
        waiting_.step = now_.step;
    }
    const auto end = [&](Voice& v, float fade) {
        v.of.id = 0, v.stops = true;
        v.envelope.set(0, std::max(fade, kSoft) * rate_);
        if (v.waits || v.paused) v.envelope = Glide(0);
    };
    if (now_.silence) for (auto& v : voices_) end(*v, 0.03f);
    for (auto& s : now_.starts) begin(std::move(s));
    for (const auto& s : now_.stops)
        for (auto& v : voices_) if (v->of.id == s.id) end(*v, s.fade);
    const float glide = std::max(now_.step, 0.01f) * rate_;
    for (const auto& t : now_.tunes) {
        const auto found = std::ranges::find_if(voices_, [&](const auto& v) { return v->of.id == t.id; });
        if (found == voices_.end()) continue;
        auto& v = **found;
        tune(v, t.aim, v.waits ? 0 : glide);
        if (v.paused != t.paused) {
            v.paused = t.paused;
            v.envelope.set(t.paused ? 0.f : 1.f, kSoft * rate_);
        }
        v.of.stream->loops(t.loops);
        // The clock of the sound and that of the game are not the same one. Far less than anybody hears brings them together again.
        const auto& track = v.of.stream->track();
        const double off = track.live || v.waits ? 0 : t.seconds - double(v.of.stream->place()) / track.rate;
        v.drift = std::abs(off) < 0.05 || std::abs(off) > 30 ? 1 : off > 0 ? 1.002 : 0.998;
    }
    for (auto& [bus, chain] : now_.buses) change(bus, std::move(chain));
    if (now_.rooms)
        for (std::size_t i = 0; i < kRooms; ++i) {
            auto& hall = halls_[i];
            const auto& to = (*now_.rooms)[i];
            if (to.level > 0 && !hall.reverb) hall.reverb = std::make_unique<Reverb>(rate_), hall.settings = {};
            if (hall.reverb && to.level > 0 && !(hall.settings == to.settings)) hall.reverb->set(hall.settings = to.settings);
            hall.level.set(to.level, glide);
        }
    now_ = {};
}

void Player::release() {
    // Streams of one step wait until the last of them has something to play.
    for (auto& v : voices_) {
        if (!v->waits || v->of.after || !v->of.group) continue;
        const auto group = v->of.group;
        const bool ready = std::ranges::all_of(voices_, [&](const auto& other) { return other->of.group != group || !other->waits || other->of.stream->begun(); });
        if (ready) for (auto& other : voices_) if (other->of.group == group) other->of.group = 0;
    }
    for (auto& v : voices_) if (v->waits && !v->of.after && !v->of.group) v->waits = false;
}

// The voice went from one frame of its track to another, at this frame of the block. What waited for that begins there.
void Player::follow(const Voice& v, std::uint64_t before, std::uint64_t after, std::int64_t frame, bool ended) {
    for (auto& other : voices_) {
        if (other->of.after != v.of.id || !v.of.id) continue;
        const auto at = other->of.at;
        const bool passed = at && (before <= after ? before < at && at <= after : before < at || at <= after);  // Or it went round.
        if (!passed && !ended) continue;
        other->of.after = 0, other->of.group = 0, other->waits = false;
        other->from = frame;
    }
}

bool Player::render(Voice& v, const HaniyaMixBlock& block, Bus bus) {
    auto& s = *v.of.stream;
    const auto& track = s.track();
    if (v.stops && v.envelope.now == 0) return false;
    if (v.waits || bus.state.halted) return true;
    if (v.from >= block.frames) return v.from -= block.frames, true;
    if (v.paused && v.envelope.now == 0) return true;
    const double pace = double(track.rate) / block.rate * (block.patient ? 1 : v.drift);
    float next[2]{}, later[2]{}, now[2]{};
    for (std::uint32_t i = std::uint32_t(v.from); i < block.frames; ++i) {
        const float envelope = v.envelope.next();
        if (envelope == 0 && v.envelope.step == 0) {
            if (v.stops) return false;
            if (v.paused) break;
        }
        // The frame that is played, and two behind it.
        while (!s.peek(0, now[0], now[1])) {
            if (s.over()) return follow(v, 0, 0, i, true), false;
            if (!block.patient) break;
            s.fill(Stream::kStart);
            if (track.live) break;  // More comes only with the next step.
        }
        if (!s.peek(0, now[0], now[1])) {
            if (!std::exchange(v.starving, true) && !track.live) ++starved_;
            break;
        }
        if (v.part != 0 && (!s.peek(1, next[0], next[1]) || !s.peek(2, later[0], later[1]))) {
            if (block.patient) s.fill(Stream::kStart);
            if (!s.peek(1, next[0], next[1])) next[0] = next[1] = 0;
            if (!s.peek(2, later[0], later[1])) later[0] = later[1] = 0;
        }
        v.starving = false;
        float x[2];
        for (std::size_t c = 0; c < 2; ++c) x[c] = v.part == 0 ? now[c] : between(v.last[c], now[c], next[c], later[c], float(v.part));
        const double step = pace * v.rate.next();
        v.part += step;
        if (v.part >= 1) {
            const auto whole = std::uint64_t(v.part);
            v.part -= double(whole);
            if (whole == 1) v.last[0] = now[0], v.last[1] = now[1];
            else if (!s.peek(std::size_t(whole - 1), v.last[0], v.last[1])) v.last[0] = v.last[1] = 0;
            const auto before = s.place();
            s.take(std::size_t(whole));
            if (v.leads) follow(v, before, s.place(), i + 1, false);
        }
        const float cut = v.cut.next(), one = v.together.next();
        if (cut < 1)
            for (std::size_t c = 0; c < 2; ++c) v.low[c] += (x[c] - v.low[c]) * cut, v.lower[c] += (v.low[c] - v.lower[c]) * cut, x[c] = v.lower[c];
        else v.low[0] = v.lower[0] = x[0], v.low[1] = v.lower[1] = x[1];
        const float middle = (x[0] + x[1]) * 0.5f;
        const float gain = envelope * track.gain;
        x[0] = (x[0] + (middle - x[0]) * one) * gain, x[1] = (x[1] + (middle - x[1]) * one) * gain;
        if (const float send = v.send.next() * bus.state.gain; send > 0) send_[i * 2] += x[0] * send, send_[i * 2 + 1] += x[1] * send;
        if (!v.delay.empty()) {
            v.delay[v.delayAt * 2] = x[0], v.delay[v.delayAt * 2 + 1] = x[1];
            for (std::uint32_t c = 0; c < 2; ++c) {
                const float back = std::min(v.later[c].next(), float(kHead - 2)), part = back - std::floor(back);
                const auto at = [&](std::uint32_t more) { return v.delay[((v.delayAt + kHead - std::uint32_t(back) - more) % kHead) * 2 + c]; };
                const float heard = at(0) + (at(1) - at(0)) * part;
                // A shelf at the frequency where a head begins to cast a shadow.
                const float k = 2 * 343 / 0.0875f, w = 2 * float(block.rate), a = v.shades[c].next(), out = ((k + a * w) * heard + (k - a * w) * v.ear[c] - (k - w) * v.shade[c]) / (k + w);
                v.ear[c] = heard, v.shade[c] = out, x[c] = out;
            }
            v.delayAt = (v.delayAt + 1) % kHead;
        }
        bus.samples[i * 2] += x[0] * v.left.next(), bus.samples[i * 2 + 1] += x[1] * v.right.next();
    }
    v.from = 0;
    return true;
}

void Player::voices(const HaniyaMixBlock& block) {
    std::map<std::string_view, Bus> buses;
    HaniyaBusState all{};
    block.bus(block.ctx, "master", &all);
    for (std::size_t i = 0; i < voices_.size();) {  // One that waits for another comes behind it.
        auto& v = *voices_[i];
        const auto [found, fresh] = buses.try_emplace(v.of.bus);
        if (fresh) {
            found->second.samples = block.bus(block.ctx, v.of.bus.empty() ? "master" : v.of.bus.c_str(), &found->second.state);
            found->second.state.halted |= all.halted;
            if (v.of.bus.empty() || v.of.bus == "master") found->second.state.gain = 1;
        }
        if (render(v, block, found->second)) ++i;
        else {
            if (v.stops) follow(v, 0, 0, 0, true);
            for (auto& other : voices_) if (other->of.after && other->of.after == v.of.id) other->of.after = 0;
            voices_.erase(voices_.begin() + std::ptrdiff_t(i));
        }
    }
    playing_ = voices_.size();
    if (!block.patient) filler_.hurry();
}

void Player::change(const std::string& bus, std::vector<EffectSettings>&& to) {
    auto& chain = chains_[bus];
    const bool same = chain.settings.size() == to.size() && std::ranges::equal(chain.settings, to, {}, &EffectSettings::kind, &EffectSettings::kind);
    if (!same) {
        chain.old = std::move(chain.effects), chain.oldSettings = std::move(chain.settings);
        chain.effects.clear();
        for (const auto& s : to) chain.effects.push_back(make(s.kind, rate_)), chain.effects.back()->set(s, true);
        chain.mix = Glide(0), chain.mix.set(1, 0.03f * rate_);
    } else {
        for (std::size_t i = 0; i < to.size(); ++i) if (!(to[i] == chain.settings[i])) chain.effects[i]->set(to[i], false);
    }
    chain.settings = std::move(to);
}

void Player::effects(const HaniyaMixBlock& block, Chain& chain, float* samples) {
    const std::span<float> all(samples, std::size_t(block.frames) * 2);
    const auto run = [&](auto& effects, const auto& settings, std::span<float> x) {
        for (std::size_t i = 0; i < effects.size(); ++i) effects[i]->run(x, settings[i].by.empty() ? x.data() : block.bus(block.ctx, settings[i].by.c_str(), nullptr));
    };
    if (chain.mix.step == 0) {
        chain.old.clear();
        return run(chain.effects, chain.settings, all);
    }
    copy_.assign(all.begin(), all.end());
    run(chain.old, chain.oldSettings, copy_);
    run(chain.effects, chain.settings, all);
    for (std::size_t i = 0; i < all.size(); i += 2) {
        const float m = chain.mix.next();
        for (std::size_t c = i; c < i + 2; ++c) all[c] = copy_[c] + (all[c] - copy_[c]) * m;
    }
}

void Player::rooms(const HaniyaMixBlock& block) {
    const bool sends = std::ranges::any_of(send_, [](float v) { return std::abs(v) > 1e-6f; });
    quiet_ = sends ? 0 : quiet_ + float(block.frames) / rate_;
    float* out = nullptr;
    for (auto& hall : halls_) {
        if (!hall.reverb || quiet_ > hall.settings.decay * 1.5f + 1) continue;
        if (!out) out = block.bus(block.ctx, "rooms", nullptr);
        for (std::uint32_t i = 0; i < block.frames; ++i) {
            const float level = hall.level.next();
            float left, right;
            hall.reverb->next(send_[i * 2] * level, send_[i * 2 + 1] * level, left, right);
            out[i * 2] += left, out[i * 2 + 1] += right;
        }
    }
}

void Player::mix(const HaniyaMixBlock& block) {
    if (block.stage == HANIYA_MIX_SOUNDS) {
        rate_ = float(block.rate), frames_ = block.frames;
        take();
        if (block.patient) for (auto& v : voices_) if (v->waits) v->of.stream->fill(Stream::kStart);
        release();
        send_.assign(std::size_t(block.frames) * 2, 0);
        voices(block);
        rooms(block);
    } else if (block.stage == HANIYA_MIX_BUSES) {
        for (auto& [name, chain] : chains_)
            if (name != "master") effects(block, chain, block.bus(block.ctx, name.c_str(), nullptr));
    } else if (const auto found = chains_.find("master"); found != chains_.end()) effects(block, found->second, block.bus(block.ctx, "master", nullptr));
}
}
