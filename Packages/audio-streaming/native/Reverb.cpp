// Eight delays that feed each other, as in a room where every wall answers all others.
#include "Effects.hpp"

namespace audio {
namespace {
constexpr float kSeconds[8]{.0297f, .0371f, .0411f, .0437f, .0533f, .0599f, .0677f, .0731f};
constexpr float kSpread[4]{.0047f, .0036f, .0127f, .0093f};
constexpr float kLargest = 4, kLongestBefore = 0.5f;
}

Reverb::Reverb(float rate) : rate_(rate) {
    for (std::size_t i = 0; i < kLines; ++i) lines_[i] = Line(std::size_t(kSeconds[i] * kLargest * rate) + 16);
    for (std::size_t i = 0; i < 4; ++i) spread_[i] = Line(std::size_t(kSpread[i] * rate) + 1);
    for (auto& w : wait_) w = Line(std::size_t(kLongestBefore * rate) + 1);
    set({});
}

void Reverb::set(const ReverbSettings& s) {
    const float size = std::clamp(s.size, 0.1f, kLargest);
    before_ = std::clamp(s.before, 0.f, kLongestBefore) * rate_;
    damp_ = std::clamp(s.damping, 0.f, 1.f) * 0.8f;
    for (std::size_t i = 0; i < kLines; ++i) {
        const float seconds = kSeconds[i] * size;
        length_[i] = seconds * rate_;
        gain_[i] = std::pow(10.f, -3 * seconds / std::max(s.decay, 0.05f));
    }
}

void Reverb::next(float inLeft, float inRight, float& left, float& right) {
    wait_[0].put(inLeft), wait_[1].put(inRight);
    float in[2]{wait_[0].get(before_), wait_[1].get(before_)};
    for (std::size_t i = 0; i < 4; ++i) {  // Smears each click into many.
        auto& line = spread_[i];
        const float old = line.get(std::size_t(kSpread[i] * rate_));
        const float into = in[i % 2] + old * 0.6f;
        line.put(into), in[i % 2] = old - into * 0.6f;
    }
    turn_ += 0.7f / rate_;
    if (turn_ >= 1) turn_ -= 1;
    const float swing = (turn_ < 0.5f ? turn_ : 1 - turn_) * 16;  // Up to 8 samples, so that no tone of its own is heard.
    float out[kLines], sum = 0;
    for (std::size_t i = 0; i < kLines; ++i) {
        const float heard = lines_[i].get(length_[i] + (i % 2 ? swing : 8 - swing));
        low_[i] += (heard - low_[i]) * (1 - damp_);
        out[i] = low_[i] * gain_[i];
        sum += out[i];
    }
    sum *= 2.f / kLines;
    for (std::size_t i = 0; i < kLines; ++i) lines_[i].put(out[i] - sum + in[i % 2]);
    left = (out[0] - out[2] + out[4] - out[6]) * 0.5f, right = (out[1] - out[3] + out[5] - out[7]) * 0.5f;
}
}
