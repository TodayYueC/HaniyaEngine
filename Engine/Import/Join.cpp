// Sounds that follow each other in one file, each in a format of its own.
#include "Ogg.hpp"
#include <algorithm>
#include <cmath>
#include <numbers>
#include <span>

namespace haniya::importers {
namespace {
enum Place : unsigned char { Left, Right, Centre, Low, BackLeft, BackRight, Back, SideLeft, SideRight };
std::span<const Place> placesOf(std::size_t channels) {  // The order of WAVE.
    static constexpr Place one[]{Centre}, two[]{Left, Right}, three[]{Left, Right, Centre}, four[]{Left, Right, BackLeft, BackRight},
        five[]{Left, Right, Centre, BackLeft, BackRight}, six[]{Left, Right, Centre, Low, BackLeft, BackRight},
        seven[]{Left, Right, Centre, Low, Back, SideLeft, SideRight}, eight[]{Left, Right, Centre, Low, BackLeft, BackRight, SideLeft, SideRight};
    static constexpr std::span<const Place> all[]{{}, one, two, three, four, five, six, seven, eight};
    return channels < std::size(all) ? all[channels] : std::span<const Place>{};
}

// Which channels take over from one that is missing: as loud as before for the ear, and on its side.
std::vector<Place> instead(Place p, std::span<const Place> there) {
    const auto has = [&](Place other) { return std::ranges::find(there, other) != there.end(); };
    if (has(p)) return {p};
    switch (p) {
    case Centre: return {Left, Right};
    case Back: return has(BackLeft) ? std::vector{BackLeft, BackRight} : std::vector{Left, Right};
    case BackLeft: return {has(SideLeft) ? SideLeft : Left};
    case BackRight: return {has(SideRight) ? SideRight : Right};
    case SideLeft: return {has(BackLeft) ? BackLeft : Left};
    case SideRight: return {has(BackRight) ? BackRight : Right};
    default: return {};
    }
}

void widen(SoundAsset& sound, std::uint32_t channels) {
    const std::size_t from = sound.channels;
    std::vector<float> gains(from * channels);
    const auto old = placesOf(from), now = placesOf(channels);
    for (std::size_t c = 0; c < from; ++c) {
        if (old.empty() || now.empty()) {  // No layout gives them a place.
            gains[c * channels + c] = 1;
            continue;
        }
        const auto to = instead(old[c], now);
        // A mono sound is as loud in both ears as it would be on its own.
        const float gain = to.size() > 1 && from > 1 ? std::numbers::sqrt2_v<float> / 2 : 1;
        for (const auto place : to) gains[c * channels + std::size_t(std::ranges::find(now, place) - now.begin())] += gain;
    }
    std::vector<float> out(std::size_t(sound.frames * channels));
    for (std::size_t f = 0; f < sound.frames; ++f)
        for (std::size_t c = 0; c < from; ++c)
            for (std::size_t to = 0; to < channels; ++to) out[f * channels + to] += sound.samples[f * from + c] * gains[c * channels + to];
    sound.samples = std::move(out);
    sound.channels = channels;
}

// To a higher rate, with a windowed sinc over 32 samples to each side. Nothing of the old sound is above the new limit.
void raise(SoundAsset& sound, std::uint32_t rate) {
    constexpr int reach = 32;
    constexpr double pi = std::numbers::pi;
    const std::size_t n = sound.channels;
    const auto frames = std::uint64_t(std::llround(double(sound.frames) * rate / sound.sampleRate));
    std::vector<float> out(std::size_t(frames * n));
    for (std::uint64_t f = 0; f < frames; ++f) {
        // Split so that long sounds keep their precision.
        const std::uint64_t whole = f / rate * sound.sampleRate + f % rate * sound.sampleRate / rate;
        const double part = double(f % rate * sound.sampleRate % rate) / rate;
        const double turned = std::sin(pi * part);
        for (int k = 1 - reach; k <= reach; ++k) {
            const auto at = std::int64_t(whole) + k;
            if (at < 0 || at >= std::int64_t(sound.frames)) continue;
            const double x = part - k;
            const double sinc = std::abs(x) < 1e-9 ? 1 : (k % 2 ? -turned : turned) / (pi * x);
            const double y = x / reach, window = .42 + .5 * std::cos(pi * y) + .08 * std::cos(2 * pi * y);
            const auto weight = float(sinc * window);
            for (std::size_t c = 0; c < n; ++c) out[std::size_t(f * n + c)] += sound.samples[std::size_t(at) * n + c] * weight;
        }
    }
    sound.samples = std::move(out);
    sound.frames = frames;
    sound.sampleRate = rate;
}
}

void append(SoundAsset& whole, SoundAsset part, const Settings& settings) {
    const auto rate = std::max(whole.sampleRate, part.sampleRate), channels = std::max(whole.channels, part.channels);
    const double seconds = double(whole.frames) / whole.sampleRate + double(part.frames) / part.sampleRate;
    afford(settings, "data", seconds * rate * channels * 4);
    for (auto* sound : {&whole, &part}) {
        if (sound->channels != channels) widen(*sound, channels);
        if (sound->sampleRate != rate) raise(*sound, rate);
    }
    whole.samples.insert(whole.samples.end(), part.samples.begin(), part.samples.end());
    whole.frames += part.frames;
    whole.seconds = double(whole.frames) / whole.sampleRate;
}
}
