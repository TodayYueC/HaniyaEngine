#include "Ogg.hpp"
#include <vorbis/codec.h>
#include <algorithm>
#include <array>

namespace audio {
namespace {
// Vorbis puts the centre between left and right and the low frequencies last.
constexpr unsigned char kOrder[9][8]{{}, {0}, {0, 1}, {0, 2, 1}, {0, 1, 2, 3}, {0, 2, 1, 3, 4}, {0, 2, 1, 5, 3, 4}, {0, 2, 1, 6, 5, 3, 4}, {0, 2, 1, 7, 5, 6, 3, 4}};

class Vorbis final : public Decoder {
public:
    explicit Vorbis(std::string_view bytes) : ogg_(bytes) {
        vorbis_info_init(&info_), vorbis_comment_init(&comment_);
        Packet p{};
        std::string tags;
        for (int i = 0; i < 3; ++i) {
            if (!ogg_.next(p)) damaged();
            if (i == 1 && p.size > 7) tags.assign(reinterpret_cast<const char*>(p.data) + 7, p.size - 7);
            auto packet = of(p);
            packet.b_o_s = i == 0;
            packet.packetno = i;
            if (vorbis_synthesis_headerin(&info_, &comment_, &packet) != 0) damaged();
        }
        first_ = p.page + 1;
        format = {std::uint32_t(info_.rate), std::uint32_t(info_.channels)};
        loopOf(format, tags);
        if (vorbis_synthesis_init(&state_, &info_) != 0) damaged();
        vorbis_block_init(&state_, &block_);
        running_ = true;
        // A file cut from a longer one begins later than 0.
        std::int64_t frames = 0;
        for (long before = 0; ogg_.next(p);) {
            auto packet = of(p);
            const long size = std::max(vorbis_packet_blocksize(&info_, &packet), 0L);
            if (before && size) frames += (before + size) / 4;
            before = size ? size : before;
            if (p.time < 0) continue;
            begins_ = p.last ? 0 : std::max<std::int64_t>(p.time - frames, 0);
            break;
        }
        seek(0);
    }
    ~Vorbis() override { clear(); }

    void seek(std::uint64_t frame) override {
        vorbis_synthesis_restart(&state_);
        counts_ = true, number_ = 3, skip_ = frame;
        const auto page = ogg_.before(begins_ + std::int64_t(frame));
        if (page > first_ + 1) {
            // The last packet that ends on that page makes no sound by itself, but the next one overlaps with it: from there on
            // the time is known.
            ogg_.enter(std::uint32_t(page) - 1);
            Packet p{};
            while (ogg_.next(p)) {
                if (p.page != std::uint32_t(page) || p.time < 0) continue;
                counts_ = false;
                decode(p);
                skip_ = std::uint64_t(begins_ + std::int64_t(frame) - p.time);
                return;
            }
        }
        ogg_.enter(std::uint32_t(first_));
    }

private:
    [[noreturn]] static void damaged() { wrong("cannot decode the Ogg Vorbis file", HANIYA_EXT_CORRUPT); }
    static ogg_packet of(const Packet& p) {
        ogg_packet out{};
        out.packet = const_cast<unsigned char*>(p.data), out.bytes = long(p.size), out.granulepos = -1;  // It is only read.
        return out;
    }
    void decode(const Packet& p) {
        auto packet = of(p);
        packet.packetno = number_++;
        // libvorbis cuts both ends where the pages say so, which it can only while it counts from the start. After a jump the end
        // is where the track says.
        if (counts_) packet.granulepos = p.time, packet.e_o_s = p.last;
        if (!p.size) return;
        if (vorbis_synthesis(&block_, &packet) == 0) vorbis_synthesis_blockin(&state_, &block_);  // A damaged one is a gap.
    }
    std::size_t raw(float* out, std::size_t frames) override {
        const auto n = format.channels;
        for (;;) {
            float** planes = nullptr;
            const int ready = vorbis_synthesis_pcmout(&state_, &planes);
            if (ready > 0) {
                const auto over = std::min<std::uint64_t>(skip_, std::uint64_t(ready));
                skip_ -= over;
                const auto count = std::min(std::size_t(ready) - std::size_t(over), frames);
                for (std::uint32_t c = 0; c < n; ++c)
                    for (std::size_t i = 0; i < count; ++i) out[i * n + c] = planes[n < 9 ? kOrder[n][c] : c][over + i];
                vorbis_synthesis_read(&state_, int(over + count));
                if (count) return count;
                continue;
            }
            Packet p{};
            if (!ogg_.next(p)) return 0;
            decode(p);
        }
    }
    void clear() {
        if (running_) vorbis_block_clear(&block_), vorbis_dsp_clear(&state_);
        vorbis_comment_clear(&comment_), vorbis_info_clear(&info_);
    }

    Ogg ogg_;
    vorbis_info info_{};
    vorbis_comment comment_{};
    vorbis_dsp_state state_{};
    vorbis_block block_{};
    bool running_ = false, counts_ = true;
    std::int64_t first_ = 0;  // The page behind the headers.
    std::int64_t begins_ = 0, number_ = 0;
    std::uint64_t skip_ = 0;
};
}
std::unique_ptr<Decoder> openVorbis(std::string_view bytes) { return std::make_unique<Vorbis>(bytes); }
}
