#include "Effects.hpp"

namespace audio {
namespace {
constexpr std::size_t kPart = 32;  // Samples between two looks at settings that glide.
constexpr float kGlide = 0.05f;    // Seconds.

// The filters of Robert Bristow-Johnson's cookbook.
class Filter final : public Effect {
public:
    Filter(EffectKind kind, float rate) : kind_(kind), rate_(rate) {}
    void set(const EffectSettings& s, bool atOnce) override {
        const float parts = atOnce ? 0 : kGlide * rate_ / kPart;
        hz_.set(std::log2(std::clamp(s.v[0], 10.f, rate_ * 0.49f)), parts), q_.set(std::max(s.v[1], 0.05f), parts), db_.set(s.v[2], parts);
    }
    void run(std::span<float> x, const float*) override {
        for (std::size_t i = 0; i < x.size(); i += 2) {
            if (i % (kPart * 2) == 0) tune();
            for (std::size_t c = 0; c < 2; ++c) {
                const float in = x[i + c], out = b_[0] * in + one_[c];
                one_[c] = b_[1] * in - a_[0] * out + two_[c], two_[c] = b_[2] * in - a_[1] * out;
                x[i + c] = out;
            }
        }
    }

private:
    void tune() {
        const float w = 2 * kPi * std::exp2(hz_.next()) / rate_, cos = std::cos(w), alpha = std::sin(w) / (2 * q_.next());
        const float a = std::pow(10.f, db_.next() / 40), root = 2 * std::sqrt(a) * alpha;
        float b0 = 1, b1 = 0, b2 = 0, a0 = 1 + alpha, a1 = -2 * cos, a2 = 1 - alpha;
        switch (kind_) {
        case EffectKind::LowPass: b1 = 1 - cos, b0 = b2 = b1 / 2; break;
        case EffectKind::HighPass: b1 = -1 - cos, b0 = b2 = -b1 / 2; break;
        case EffectKind::BandPass: b0 = alpha, b1 = 0, b2 = -alpha; break;
        case EffectKind::Notch: b0 = b2 = 1, b1 = -2 * cos; break;
        case EffectKind::Peak: b0 = 1 + alpha * a, b1 = -2 * cos, b2 = 1 - alpha * a, a0 = 1 + alpha / a, a2 = 1 - alpha / a; break;
        case EffectKind::LowShelf:
            b0 = a * (a + 1 - (a - 1) * cos + root), b1 = 2 * a * (a - 1 - (a + 1) * cos), b2 = a * (a + 1 - (a - 1) * cos - root);
            a0 = a + 1 + (a - 1) * cos + root, a1 = -2 * (a - 1 + (a + 1) * cos), a2 = a + 1 + (a - 1) * cos - root;
            break;
        default:  // HighShelf
            b0 = a * (a + 1 + (a - 1) * cos + root), b1 = -2 * a * (a - 1 + (a + 1) * cos), b2 = a * (a + 1 + (a - 1) * cos - root);
            a0 = a + 1 - (a - 1) * cos + root, a1 = 2 * (a - 1 - (a + 1) * cos), a2 = a + 1 - (a - 1) * cos - root;
        }
        b_ = {b0 / a0, b1 / a0, b2 / a0}, a_ = {a1 / a0, a2 / a0};
    }
    EffectKind kind_;
    float rate_;
    Glide hz_{10}, q_{1}, db_{0};
    std::array<float, 3> b_{1, 0, 0};
    std::array<float, 2> a_{}, one_{}, two_{};
};

class Room final : public Effect {
public:
    explicit Room(float rate) : rate_(rate), reverb_(rate) {}
    void set(const EffectSettings& s, bool atOnce) override {
        reverb_.set({s.v[0], s.v[1], s.v[2], s.v[3]});
        wet_.set(s.v[4], atOnce ? 0 : kGlide * rate_), dry_.set(s.v[5], atOnce ? 0 : kGlide * rate_);
    }
    void run(std::span<float> x, const float*) override {
        for (std::size_t i = 0; i < x.size(); i += 2) {
            float left, right;
            reverb_.next(x[i], x[i + 1], left, right);
            const float wet = wet_.next(), dry = dry_.next();
            x[i] = x[i] * dry + left * wet, x[i + 1] = x[i + 1] * dry + right * wet;
        }
    }

private:
    float rate_;
    Reverb reverb_;
    Glide wet_, dry_;
};

class Delay final : public Effect {  // seconds, feedback, wet, damping, crosses
public:
    explicit Delay(float rate) : rate_(rate) {}
    void set(const EffectSettings& s, bool atOnce) override {
        const float frames = std::max(s.v[0] * rate_, 1.f);
        if (std::size_t(frames) + 1 > lines_[0].most())
            for (auto& line : lines_) line = Line(std::size_t(frames) + 2);
        time_.set(frames, atOnce ? 0 : kGlide * 4 * rate_), back_ = std::clamp(s.v[1], 0.f, 0.98f), wet_.set(s.v[2], atOnce ? 0 : kGlide * rate_);
        damp_ = std::clamp(s.v[3], 0.f, 1.f) * 0.9f, crosses_ = s.v[4] != 0;
    }
    void run(std::span<float> x, const float*) override {
        for (std::size_t i = 0; i < x.size(); i += 2) {
            const float time = time_.next() - 1, wet = wet_.next();
            float heard[2];
            for (std::size_t c = 0; c < 2; ++c) heard[c] = lines_[c].get(time), low_[c] += (heard[c] - low_[c]) * (1 - damp_);
            if (crosses_) lines_[0].put((x[i] + x[i + 1]) * 0.5f + low_[1] * back_), lines_[1].put(low_[0] * back_);
            else lines_[0].put(x[i] + low_[0] * back_), lines_[1].put(x[i + 1] + low_[1] * back_);
            x[i] += heard[0] * wet, x[i + 1] += heard[1] * wet;
        }
    }

private:
    float rate_, back_ = 0, damp_ = 0, low_[2]{};
    bool crosses_ = false;
    Glide time_, wet_;
    Line lines_[2];
};

class Chorus final : public Effect {  // hz, seconds, wet
public:
    explicit Chorus(float rate) : rate_(rate) {
        for (auto& line : lines_) line = Line(std::size_t(rate * 0.06f));
    }
    void set(const EffectSettings& s, bool atOnce) override {
        hz_ = std::max(s.v[0], 0.f), deep_.set(std::clamp(s.v[1], 0.f, 0.02f) * rate_, atOnce ? 0 : kGlide * rate_), wet_.set(s.v[2], atOnce ? 0 : kGlide * rate_);
    }
    void run(std::span<float> x, const float*) override {
        for (std::size_t i = 0; i < x.size(); i += 2) {
            turn_ = std::fmod(turn_ + hz_ / rate_, 1.f);
            const float deep = deep_.next(), wet = wet_.next();
            for (std::size_t c = 0; c < 2; ++c) {
                lines_[c].put(x[i + c]);
                const float at = std::sin(2 * kPi * (turn_ + float(c) * 0.25f));
                x[i + c] = x[i + c] * (1 - wet * 0.5f) + lines_[c].get(0.012f * rate_ + deep * (1 + at)) * wet;
            }
        }
    }

private:
    float rate_, hz_ = 0, turn_ = 0;
    Glide deep_, wet_;
    Line lines_[2];
};

class Drive final : public Effect {  // times, wet
public:
    explicit Drive(float rate) : rate_(rate) {}
    void set(const EffectSettings& s, bool atOnce) override { much_.set(std::max(s.v[0], 1.f), atOnce ? 0 : kGlide * rate_), wet_.set(s.v[1], atOnce ? 0 : kGlide * rate_); }
    void run(std::span<float> x, const float*) override {
        for (std::size_t i = 0; i < x.size(); i += 2) {
            const float much = much_.next(), wet = wet_.next(), level = 1 / std::sqrt(much);  // About as loud as before.
            for (std::size_t c = 0; c < 2; ++c) x[i + c] += (std::tanh(x[i + c] * much) * level - x[i + c]) * wet;
        }
    }

private:
    float rate_;
    Glide much_{1}, wet_;
};

class Compressor final : public Effect {  // threshold dB, ratio, attack, release, makeup dB
public:
    explicit Compressor(float rate) : rate_(rate) {}
    void set(const EffectSettings& s, bool) override {
        from_ = s.v[0], part_ = 1 - 1 / std::max(s.v[1], 1.f), more_ = s.v[4];
        faster_ = std::exp(-1 / (std::max(s.v[2], 0.0001f) * rate_)), slower_ = std::exp(-1 / (std::max(s.v[3], 0.001f) * rate_));
    }
    void run(std::span<float> x, const float* key) override {
        for (std::size_t i = 0; i < x.size(); i += 2) {
            const float peak = std::max(std::abs(key[i]), std::abs(key[i + 1]));
            const float over = std::max(20 * std::log10(std::max(peak, 1e-6f)) - from_, 0.f) * part_;
            const float keep = over > down_ ? faster_ : slower_;
            down_ = over + (down_ - over) * keep;
            const float gain = ofDecibels(more_ - down_);
            x[i] *= gain, x[i + 1] *= gain;
        }
    }

private:
    float rate_, from_ = 0, part_ = 0, more_ = 0, faster_ = 0, slower_ = 0, down_ = 0;
};
}

std::unique_ptr<Effect> make(EffectKind kind, float rate) {
    switch (kind) {
    case EffectKind::Reverb: return std::make_unique<Room>(rate);
    case EffectKind::Delay: return std::make_unique<Delay>(rate);
    case EffectKind::Chorus: return std::make_unique<Chorus>(rate);
    case EffectKind::Drive: return std::make_unique<Drive>(rate);
    case EffectKind::Compressor: return std::make_unique<Compressor>(rate);
    default: return std::make_unique<Filter>(kind, rate);
    }
}
}
