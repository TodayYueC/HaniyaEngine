#pragma once
// What can be done with the sound on a bus. All of it runs on the audio thread, left and right in turn, in place.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace audio {
constexpr float kPi = 3.14159265f;
inline float ofDecibels(float db) { return std::pow(10.f, db / 20); }

// A value that glides to where it was sent.
struct Glide {
    float now = 0, to = 0, step = 0;
    explicit Glide(float value = 0) : now(value), to(value) {}
    void set(float next, float frames) {
        to = next;
        if (frames < 1) now = next, step = 0;
        else step = (next - now) / frames;
    }
    float next() {
        if (step == 0) return now;
        now += step;
        if ((step > 0) == (now >= to)) now = to, step = 0;
        return now;
    }
};

class Line {  // A delay.
public:
    explicit Line(std::size_t most = 2) : all_(std::max<std::size_t>(most + 2, 4)) {}
    void put(float v) { all_[at_] = v, at_ = at_ + 1 == all_.size() ? 0 : at_ + 1; }
    // What was put so many samples before the last one.
    float get(std::size_t back) const { return all_[(at_ + all_.size() - 1 - back) % all_.size()]; }
    float get(float back) const {
        const auto whole = std::size_t(back);
        const float part = back - float(whole);
        return get(whole) + (get(whole + 1) - get(whole)) * part;
    }
    std::size_t most() const { return all_.size() - 2; }

private:
    std::vector<float> all_;
    std::size_t at_ = 0;
};

struct ReverbSettings {
    float decay = 1.5f;     // Seconds until it is 60 dB softer.
    float damping = 0.4f;   // How much sooner the high ones are gone, 0 to 1.
    float size = 1;         // 1 is a hall of some 12 metres.
    float before = 0.01f;   // Seconds until it begins.
    bool operator==(const ReverbSettings&) const = default;
};
class Reverb {
public:
    explicit Reverb(float rate);
    void set(const ReverbSettings& s);
    void next(float inLeft, float inRight, float& left, float& right);

private:
    static constexpr std::size_t kLines = 8;
    float rate_, turn_ = 0;
    float before_ = 0, damp_ = 0;
    std::array<float, kLines> length_{}, gain_{}, low_{};
    std::array<Line, kLines> lines_;
    std::array<Line, 4> spread_;
    Line wait_[2];
};

enum class EffectKind : std::uint32_t { LowPass, HighPass, BandPass, Notch, Peak, LowShelf, HighShelf, Reverb, Delay, Chorus, Drive, Compressor };
struct EffectSettings {
    EffectKind kind{};
    std::array<float, 8> v{};  // By kind, as src/index.ts sends them.
    std::string by;            // The bus that a compressor listens to; its own when empty.
    bool operator==(const EffectSettings&) const = default;
};

class Effect {
public:
    virtual ~Effect() = default;
    // Another setting of the same kind; glides there.
    virtual void set(const EffectSettings& s, bool atOnce) = 0;
    // `key` is the bus of EffectSettings::by.
    virtual void run(std::span<float> samples, const float* key) = 0;
};
std::unique_ptr<Effect> make(EffectKind kind, float rate);
}
