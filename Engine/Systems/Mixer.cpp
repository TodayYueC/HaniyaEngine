#include <haniya/systems/Mixer.hpp>
#include <algorithm>
#include <cmath>
#include <utility>

namespace haniya::systems {
namespace {
constexpr float declick = 0.005f;  // Seconds; hides the step when a sound stops or pauses.
constexpr float limiterRelease = 0.1f;

// Four-point Hermite interpolation; exact at whole positions.
float sample(const SoundClip& clip, double position, std::uint32_t channel, bool loop) {
    const auto count = std::int64_t(clip.frames());
    const auto base = std::int64_t(position);
    const float t = float(position - double(base));
    const auto at = [&](std::int64_t i) {
        if (loop) i = (i % count + count) % count;
        else if (i < 0 || i >= count) return 0.0f;
        return clip.at(std::size_t(i), channel);
    };
    const float b = at(base);
    if (t == 0) return b;
    const float a = at(base - 1), c = at(base + 1), d = at(base + 2);
    const float c1 = 0.5f * (c - a), c2 = a - 2.5f * b + 2 * c - 0.5f * d, c3 = 0.5f * (d - a) + 1.5f * (b - c);
    return ((c3 * t + c2) * t + c1) * t + b;
}
}  // namespace

void Mixer::Ramp::to(float next, float frames) noexcept {
    target = next;
    if (frames < 1) {
        value = next;
        step = 0;
    } else {
        step = (next - value) / frames;
    }
}
void Mixer::Ramp::advance() noexcept {
    if (step == 0) return;
    value += step;
    if ((step > 0 && value >= target) || (step < 0 && value <= target)) {
        value = target;
        step = 0;
    }
}

Mixer::Mixer(std::uint32_t voices, std::uint32_t outputRate) : rate_(outputRate), voices_(voices) { buses_.push_back({"master", {}, {}, false}); }

void Mixer::add(std::string cue, SoundClip clip) {
    std::lock_guard guard(lock_);
    clips_[std::move(cue)] = std::make_shared<const SoundClip>(std::move(clip));
}
bool Mixer::knows(std::string_view cue) const {
    std::lock_guard guard(lock_);
    return clips_.contains(cue) || streams_.contains(cue);
}

void Mixer::open(std::string cue, std::uint32_t rate, std::uint32_t channels) {
    std::lock_guard guard(lock_);
    auto stream = std::make_shared<Stream>();
    stream->clip.rate = rate;
    stream->clip.channels = channels;
    streams_[std::move(cue)] = std::move(stream);
}
void Mixer::feed(std::string_view cue, std::span<const float> samples) {
    std::lock_guard guard(lock_);
    const auto found = streams_.find(cue);
    if (found == streams_.end() || found->second->ended) return;
    auto& pcm = found->second->clip.pcm;
    pcm.insert(pcm.end(), samples.begin(), samples.end());
}
void Mixer::end(std::string_view cue) {
    std::lock_guard guard(lock_);
    if (const auto found = streams_.find(cue); found != streams_.end()) found->second->ended = true;
}
void Mixer::remove(std::string_view cue) {
    std::lock_guard guard(lock_);
    if (const auto found = clips_.find(cue); found != clips_.end()) clips_.erase(found);
    if (const auto found = streams_.find(cue); found != streams_.end()) {
        found->second->ended = true;
        streams_.erase(found);
    }
}
std::vector<std::pair<std::string, std::size_t>> Mixer::levels() const {
    std::lock_guard guard(lock_);
    std::vector<std::pair<std::string, std::size_t>> out;
    for (const auto& [cue, stream] : streams_) {
        const auto frames = stream->clip.frames();
        out.emplace_back(cue, frames - std::min(frames, std::size_t(stream->position)));
    }
    return out;
}

std::size_t Mixer::busNamed(std::string_view name) {
    if (name.empty()) return 0;
    for (std::size_t i = 0; i < buses_.size(); ++i)
        if (buses_[i].name == name) return i;
    buses_.push_back({std::string(name), {}, {}, false});
    return buses_.size() - 1;
}

Mixer::Voice* Mixer::claim(std::int32_t priority, float gain) {
    Voice* weakest = nullptr;
    const auto weaker = [](const Voice& a, const Voice& b) {
        if (a.stopping != b.stopping) return a.stopping;
        if (a.priority != b.priority) return a.priority < b.priority;
        if (a.gain.target != b.gain.target) return a.gain.target < b.gain.target;
        return a.order < b.order;
    };
    for (auto& voice : voices_) {
        if (!voice.audible()) return &voice;
        if (!weakest || weaker(voice, *weakest)) weakest = &voice;
    }
    if (!weakest) return nullptr;
    if (!weakest->stopping && (weakest->priority > priority || (weakest->priority == priority && weakest->gain.target > gain)))
        return nullptr;
    ++stats_.stolen;
    return weakest;
}

void Mixer::play(const AudioCue& cue) {
    std::lock_guard guard(lock_);
    const auto found = clips_.find(cue.cue);
    const auto streamed = streams_.find(cue.cue);
    const bool stream = streamed != streams_.end();
    if (!stream && (found == clips_.end() || !found->second->frames())) return;
    if (stream)
        for (auto& other : voices_)
            if (other.stream == streamed->second) other = {};
    auto* voice = claim(cue.priority, cue.gain);
    if (!voice) {
        ++stats_.refused;
        return;
    }
    ++stats_.started;
    *voice = {};
    if (stream) {
        voice->stream = streamed->second;
        voice->clip = {voice->stream, &voice->stream->clip};
    } else {
        voice->clip = found->second;
    }
    voice->ids = cue.ids;
    voice->bus = busNamed(cue.bus);
    voice->loop = cue.loop && !stream;
    voice->priority = cue.priority;
    voice->order = ++order_;
    voice->gain.to(cue.gain, 0);
    voice->pan.to(cue.pan, 0);
    voice->rate.to(cue.rate, 0);
    voice->position = double(cue.startAt) * voice->clip->rate;
    if (voice->loop) voice->position = std::fmod(voice->position, double(voice->clip->frames()));
    if (cue.fadeIn > 0) {
        voice->envelope.to(0, 0);
        voice->envelope.to(1, frames(cue.fadeIn));
    }
}

void Mixer::control(const SoundControl& c) {
    std::lock_guard guard(lock_);
    if (c.kind == SoundControl::Kind::Bus) {
        auto& bus = buses_[busNamed(c.bus)];
        if (c.gain) bus.gain.to(*c.gain, frames(c.fade));
        if (c.paused) {
            bus.paused = *c.paused;
            bus.envelope.to(*c.paused ? 0.0f : 1.0f, frames(std::max(c.fade, declick)));
        }
        return;
    }
    for (auto& voice : voices_) {
        if (!voice.audible() || std::find(voice.ids.begin(), voice.ids.end(), c.id) == voice.ids.end()) continue;
        switch (c.kind) {
        case SoundControl::Kind::Stop:
            voice.stopping = true;
            voice.envelope.to(0, frames(std::max(c.fade, declick)));
            if (voice.paused) voice = {};
            break;
        case SoundControl::Kind::Pause:
        case SoundControl::Kind::Resume:
            if (voice.stopping) break;
            voice.paused = c.kind == SoundControl::Kind::Pause;
            voice.envelope.to(voice.paused ? 0.0f : 1.0f, frames(declick));
            break;
        case SoundControl::Kind::Set:
            if (c.gain) voice.gain.to(*c.gain, frames(c.fade));
            if (c.pan) voice.pan.to(*c.pan, frames(c.fade));
            if (c.rate) voice.rate.to(*c.rate, frames(c.fade));
            if (c.loop && !voice.stream) voice.loop = *c.loop;
            break;
        case SoundControl::Kind::Bus: break;
        }
        return;
    }
}

// Whether a stream has what interpolation at its position needs.
bool Mixer::ready(Stream& stream) {
    if (stream.ended || stream.position + 3 <= double(stream.clip.frames())) {
        stream.starved = false;
        return true;
    }
    if (!std::exchange(stream.starved, true)) ++stats_.starved;
    return false;
}

void Mixer::mix(std::span<float> out) {
    std::lock_guard guard(lock_);
    std::fill(out.begin(), out.end(), 0.0f);
    const auto count = out.size() / 2;
    // Bus gains for this block, one row per bus with master already applied.
    busGains_.resize(buses_.size() * count);
    for (std::size_t b = 0; b < buses_.size(); ++b) {
        auto& bus = buses_[b];
        for (std::size_t i = 0; i < count; ++i) {
            bus.gain.advance();
            bus.envelope.advance();
            busGains_[b * count + i] = bus.gain.value * bus.envelope.value * (b ? busGains_[i] : 1.0f);
        }
    }
    const auto halted = [](const Bus& bus) { return bus.paused && bus.envelope.value == 0; };
    for (auto& voice : voices_) {
        if (!voice.audible() || halted(buses_[voice.bus]) || halted(buses_[0]) || (voice.paused && voice.envelope.value == 0)) continue;
        const auto& clip = *voice.clip;
        const auto stream = voice.stream;
        const double length = double(clip.frames()), perFrame = double(clip.rate) / rate_;
        const float* busGain = &busGains_[voice.bus * count];
        double& position = stream ? stream->position : voice.position;
        for (std::size_t i = 0; i < count; ++i) {
            if (stream && !ready(*stream)) break;
            if (position >= length) {
                if (!voice.loop) {
                    voice = {};
                    break;
                }
                position = std::fmod(position, length);
            }
            voice.gain.advance();
            voice.pan.advance();
            voice.rate.advance();
            voice.envelope.advance();
            const float angle = (voice.pan.value + 1.0f) * 0.78539816f;
            const float gain = voice.gain.value * voice.envelope.value * busGain[i];
            out[i * 2] += sample(clip, position, 0, voice.loop) * gain * std::cos(angle);
            out[i * 2 + 1] += sample(clip, position, 1, voice.loop) * gain * std::sin(angle);
            position += perFrame * voice.rate.value;
            if (voice.envelope.value == 0 && voice.envelope.step == 0) {
                if (voice.stopping) voice = {};
                if (!voice.audible() || voice.paused) break;
            }
        }
        if (stream) {  // What was played goes, but for the frame before.
            if (const auto played = std::size_t(position); played > 1) {
                auto& pcm = stream->clip.pcm;
                const auto gone = std::min(played - 1, stream->clip.frames());
                pcm.erase(pcm.begin(), pcm.begin() + std::ptrdiff_t(gone * stream->clip.channels));
                position -= double(gone);
            }
        }
    }
    // Hold peaks at full scale instead of clipping them, then recover smoothly.
    const float recover = 1.0f / (limiterRelease * float(rate_));
    for (std::size_t i = 0; i < count; ++i) {
        const float peak = std::max(std::abs(out[i * 2]), std::abs(out[i * 2 + 1]));
        limiter_ = std::min(1.0f, limiter_ + recover);
        if (peak * limiter_ > 1.0f) limiter_ = 1.0f / peak;
        out[i * 2] = std::clamp(out[i * 2] * limiter_, -1.0f, 1.0f);
        out[i * 2 + 1] = std::clamp(out[i * 2 + 1] * limiter_, -1.0f, 1.0f);
    }
}

Mixer::Stats Mixer::stats() const {
    std::lock_guard guard(lock_);
    auto out = stats_;
    out.active = std::size_t(std::count_if(voices_.begin(), voices_.end(), [](const Voice& v) { return v.audible(); }));
    out.limiterGain = limiter_;
    return out;
}
}
