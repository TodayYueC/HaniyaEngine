#include "Ogg.hpp"
#include <opus_multistream.h>
#include <algorithm>
#include <cmath>

namespace audio {
namespace {
constexpr unsigned char kOrder[9][8]{{}, {0}, {0, 1}, {0, 2, 1}, {0, 1, 2, 3}, {0, 2, 1, 3, 4}, {0, 2, 1, 5, 3, 4}, {0, 2, 1, 6, 5, 3, 4}, {0, 2, 1, 7, 5, 6, 3, 4}};
constexpr int kLongest = 5760;
constexpr std::uint64_t kSettles = 3840;  // Samples until a decoder that starts in the middle is where it would be.

class Opus final : public Decoder {
public:
    explicit Opus(std::string_view bytes) : ogg_(bytes) {
        Packet p{};
        if (!ogg_.next(p) || p.size < 19) damaged();
        const unsigned channels = p.data[9], family = p.data[18];
        skipped_ = p.data[10] | p.data[11] << 8;
        gain_ = std::pow(10.f, float(std::int16_t(p.data[16] | p.data[17] << 8)) / 5120);
        unsigned streams = 1, coupled = channels - 1;
        unsigned char mapping[256]{0, 1};
        if (family > 1 && family != 255) wrong("the channels of the Opus file are those of a sphere; export it as stereo", HANIYA_EXT_UNSUPPORTED);
        if (family) {
            if (p.size < 21 + std::size_t(channels) || (family == 1 && channels > 8)) damaged();
            streams = p.data[19], coupled = p.data[20];
            std::copy_n(p.data + 21, channels, mapping);
        } else if (channels > 2) damaged();
        int code = 0;
        decoder_.reset(channels ? opus_multistream_decoder_create(48000, int(channels), int(streams), int(coupled), mapping, &code) : nullptr);
        if (!decoder_ || !ogg_.next(p)) damaged();
        for (unsigned c = 0; c < channels; ++c) order_[c] = family == 1 ? kOrder[channels][c] : static_cast<unsigned char>(c);
        format = {48000, channels};
        if (p.size > 8) loopOf(format, {reinterpret_cast<const char*>(p.data) + 8, p.size - 8});
        first_ = p.page + 1;
        block_.resize(std::size_t(kLongest) * channels);
        // A file cut from a longer one begins later than 0.
        std::int64_t frames = 0;
        while (ogg_.next(p)) {
            frames += std::max(opus_packet_get_nb_samples(p.data, opus_int32(p.size), 48000), 0);
            if (p.time < 0) continue;
            begins_ = p.last ? 0 : std::max<std::int64_t>(p.time - frames, 0);
            break;
        }
        ends_ = ogg_.ends();
        seek(0);
    }

    void seek(std::uint64_t frame) override {
        opus_multistream_decoder_ctl(decoder_.get(), OPUS_RESET_STATE);
        at_ = ready_ = 0;
        const auto target = frame + skipped_;
        const auto page = target > kSettles ? ogg_.before(begins_ + std::int64_t(target - kSettles)) : -1;
        if (page > first_ + 1) {
            ogg_.enter(std::uint32_t(page) - 1);
            Packet p{};
            while (ogg_.next(p))
                if (p.page == std::uint32_t(page) && p.time >= 0) {
                    decoded_ = p.time, skip_ = std::uint64_t(begins_ + std::int64_t(target) - p.time);
                    return;
                }
        }
        ogg_.enter(std::uint32_t(first_));
        decoded_ = begins_, skip_ = target;
    }

private:
    [[noreturn]] static void damaged() { wrong("cannot decode the Ogg Opus file", HANIYA_EXT_CORRUPT); }
    std::size_t raw(float* out, std::size_t frames) override {
        const auto n = format.channels;
        while (at_ == ready_) {
            Packet p{};
            if (!ogg_.next(p)) return 0;
            const int got = opus_multistream_decode_float(decoder_.get(), p.data, opus_int32(p.size), block_.data(), kLongest, 0);
            if (got <= 0) continue;  // A damaged one is a gap.
            decoded_ += got;
            ready_ = std::size_t(got - std::clamp<std::int64_t>(decoded_ - ends_, 0, got));
            at_ = std::size_t(std::min<std::uint64_t>(skip_, ready_)), skip_ -= at_;
        }
        const auto count = std::min(ready_ - at_, frames);
        for (std::size_t i = 0; i < count; ++i)
            for (std::uint32_t c = 0; c < n; ++c) out[i * n + c] = block_[(at_ + i) * n + order_[c]] * gain_;
        at_ += count;
        return count;
    }

    struct Destroy { void operator()(OpusMSDecoder* d) const { opus_multistream_decoder_destroy(d); } };
    Ogg ogg_;
    std::unique_ptr<OpusMSDecoder, Destroy> decoder_;
    std::vector<float> block_;
    unsigned char order_[256]{};
    float gain_ = 1;
    std::uint64_t skipped_ = 0, skip_ = 0;
    std::int64_t first_ = 0, begins_ = 0, decoded_ = 0, ends_ = 0;
    std::size_t at_ = 0, ready_ = 0;
};
}
std::unique_ptr<Decoder> openOpus(std::string_view bytes) { return std::make_unique<Opus>(bytes); }
}
