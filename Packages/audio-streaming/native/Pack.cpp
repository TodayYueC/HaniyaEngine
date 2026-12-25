// gen.track: looks through a file while the game is built, so that damage is found then, and what a player needs to know is there.
#include "Pack.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace audio {
namespace {
// Loudness as ITU-R BS.1770 and EBU R 128 measure it: two filters for what ears notice, the mean of 400 ms, without the quiet parts.
class Loudness {
public:
    explicit Loudness(double rate) : part_(std::size_t(rate / 10)) {
        const auto shelf = [&](double f, double g, double q) {
            const double k = std::tan(3.14159265358979 * f / rate), vh = std::pow(10, g / 20), vb = std::pow(vh, 0.4996667741545416), a = 1 + k / q + k * k;
            first_ = {(vh + vb * k / q + k * k) / a, 2 * (k * k - vh) / a, (vh - vb * k / q + k * k) / a, 2 * (k * k - 1) / a, (1 - k / q + k * k) / a};
        };
        shelf(1681.974450955533, 3.999843853973347, 0.7071752369554196);
        const double k = std::tan(3.14159265358979 * 38.13547087602444 / rate), q = 0.5003270373238773, a = 1 + k / q + k * k;
        second_ = {1, -2, 1, 2 * (k * k - 1) / a, (1 - k / q + k * k) / a};
    }
    void put(const float* x) {
        for (std::size_t c = 0; c < 2; ++c) {
            const double y = second_.run(first_.run(x[c], state_[c][0]), state_[c][1]);
            sum_ += y * y;
        }
        if (++n_ == part_) parts_.push_back(sum_ / double(part_)), sum_ = 0, n_ = 0;
    }
    double lufs() {
        if (n_ && parts_.size() < 4) parts_.push_back(sum_ / double(n_));
        std::vector<double> blocks;
        const std::size_t wide = std::min<std::size_t>(4, parts_.size());
        for (std::size_t i = 0; i + wide <= parts_.size() && wide; ++i) {
            double all = 0;
            for (std::size_t k = 0; k < wide; ++k) all += parts_[i + k];
            blocks.push_back(all / double(wide));
        }
        const auto mean = [&](double above) {
            double all = 0, n = 0;
            for (const double b : blocks) if (b > above) all += b, ++n;
            return n > 0 ? all / n : 0;
        };
        const double loud = mean(std::pow(10, (-70 + 0.691) / 10));
        const double gated = loud > 0 ? mean(loud / 10) : 0;
        return gated > 0 ? -0.691 + 10 * std::log10(gated) : -70;
    }

private:
    struct Filter {
        double b0, b1, b2, a1, a2;
        double run(double x, std::array<double, 2>& s) const {
            const double y = b0 * x + s[0];
            s[0] = b1 * x - a1 * y + s[1], s[1] = b2 * x - a2 * y;
            return y;
        }
    };
    Filter first_{}, second_{};
    std::array<double, 2> state_[2][2]{};
    std::size_t part_, n_ = 0;
    double sum_ = 0;
    std::vector<double> parts_;
};
}

std::string pack(std::string_view file, double loopFrom, double loopTo, double wanted) {
    Head h;
    h.codec = codecOf(file);
    const auto entries = h.codec == Codec::Mp3 ? entriesOf(file) : std::vector<Entry>{};
    const auto decoder = open(h.codec, file);
    h.rate = decoder->format.rate, h.entries = std::uint32_t(entries.size());
    if (!h.rate || !decoder->format.channels) wrong("the sound has no sample rate or channels", HANIYA_EXT_CORRUPT);
    Loudness loudness(h.rate);
    std::vector<float> part(8192);
    while (const auto got = decoder->read(part.data(), part.size() / 2)) {
        h.frames += got;
        for (std::size_t i = 0; i < got; ++i) loudness.put(&part[i * 2]);
        for (std::size_t i = 0; i < got * 2; ++i) h.peak = std::max(h.peak, std::abs(part[i]));
    }
    if (!h.frames) wrong("the sound is empty", HANIYA_EXT_CORRUPT);
    h.loudness = float(loudness.lufs());
    if (wanted > -70 && h.loudness > -70) h.gain = float(std::pow(10, (wanted - h.loudness) / 20));
    const double seconds = double(h.frames) / h.rate;
    if (loopFrom >= 0) {
        if (loopTo <= 0) loopTo = seconds;
        if (loopFrom >= loopTo || loopTo > seconds + 0.5 / h.rate) wrong("loop: the part from " + std::to_string(loopFrom) + " to " + std::to_string(loopTo) + " seconds is not in a sound of " + std::to_string(seconds), HANIYA_EXT_OUT_OF_RANGE);
        h.loop = {std::uint64_t(std::llround(loopFrom * h.rate)), std::min(std::uint64_t(std::llround(loopTo * h.rate)), h.frames)};
    } else if (const auto& own = decoder->format; loopFrom > -2 && own.loop < std::min(own.loopEnd, h.frames)) h.loop = {own.loop, std::min(own.loopEnd, h.frames)};
    std::string out(reinterpret_cast<const char*>(&h), sizeof(h));
    out.append(reinterpret_cast<const char*>(entries.data()), entries.size() * sizeof(Entry));
    out += file;
    return out;
}

namespace {
constexpr HaniyaOpParamDesc kParams[]{{"from", -1}, {"to", 0}, {"loudness", -70}};

std::int32_t bake(void*, const HaniyaOpRequest* r, const HaniyaContentOutput* out, HaniyaExtError* err) {
    using namespace haniya::ext;
    return caught(err, [&] {
        const auto& in = r->inputs[0];
        const auto value = [&](std::size_t i) { return paramOf(r, kParams[i].name, kParams[i].default_value); };
        const auto packed = pack({static_cast<const char*>(in.data), in.data_size}, value(0), value(1), value(2));
        out->data(out->ctx, "audio-streaming track", packed.data(), packed.size());
    });
}
}

std::int32_t registerPacking(const haniya::ext::Host& host, HaniyaExtError* err) {
    static const HaniyaOpInputDesc inputs[]{{"file", HANIYA_CONTENT_DATA, 0}};
    HaniyaOperatorDesc d{};
    d.name = "track", d.version = 1, d.output = HANIYA_CONTENT_DATA;
    d.summary = "A sound file that is decoded while it plays. audio.track(path) of @haniya/audio-streaming makes them.";
    d.params = kParams, d.param_count = std::uint32_t(std::size(kParams)), d.inputs = inputs, d.input_count = 1, d.evaluate = bake;
    return host.registerOperator(d, err);
}
}
