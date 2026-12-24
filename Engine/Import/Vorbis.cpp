// Vorbis, packet by packet from pages that are known to be whole.
#include "Ogg.hpp"
#include <vorbis/codec.h>
#include <algorithm>
#include <array>
#include <climits>
#include <string>

namespace haniya::importers {
namespace {
struct Vorbis {
    vorbis_info info{};
    vorbis_comment comment{};
    vorbis_dsp_state state{};
    vorbis_block block{};
    bool running = false;
    Vorbis() { vorbis_info_init(&info), vorbis_comment_init(&comment); }
    ~Vorbis() {
        if (running) vorbis_block_clear(&block), vorbis_dsp_clear(&state);
        vorbis_comment_clear(&comment), vorbis_info_clear(&info);
    }
    Vorbis(const Vorbis&) = delete;
    Vorbis& operator=(const Vorbis&) = delete;
};

// The packets of a stream in their order. One that lies on several pages is put together.
class Packets {
public:
    explicit Packets(const std::vector<std::string_view>& pages) : pages_(pages) {}
    bool next(ogg_packet& out) {
        joined_.clear();
        bool begun = false;
        for (; page_ < pages_.size(); ++page_, segment_ = 0) {
            const auto page = pages_[page_];
            const auto byte = [&](std::size_t i) { return static_cast<unsigned char>(page[i]); };
            const std::size_t segments = byte(26);
            if (!segment_) {
                at_ = 27 + segments;
                require(bool(byte(5) & 1) == begun, "pages", "a packet lacks the page where it begins or goes on");
                last_ = segments;  // Behind the last packet that ends here: the time of the page is that of its end.
                while (last_ && byte(26 + last_) == 255) --last_;
            }
            const std::size_t from = at_;
            bool ends = false;
            while (segment_ < segments && !ends) at_ += byte(27 + segment_), ends = byte(27 + segment_++) != 255;
            const auto piece = page.substr(from, at_ - from);
            if (!ends) {
                joined_ += piece, begun = begun || !piece.empty();
                continue;
            }
            if (begun) joined_ += piece;
            const std::string_view whole = begun ? std::string_view(joined_) : piece;
            require(whole.size() <= LONG_MAX, "data", "a packet is larger than the decoder can address", ErrorCode::OutOfRange);
            out = {};
            out.packet = reinterpret_cast<unsigned char*>(const_cast<char*>(whole.data()));  // It is only read.
            out.bytes = long(whole.size());
            out.b_o_s = number_ == 0;
            out.packetno = number_++;
            out.granulepos = -1;
            if (segment_ == last_) {
                std::uint64_t time = 0;
                for (std::size_t i = 8; i-- > 0;) time = time << 8 | byte(6 + i);
                out.granulepos = std::int64_t(time);
                out.e_o_s = page_ + 1 == pages_.size() && byte(5) & 4;
            }
            return true;
        }
        require(!begun, "data", "the sound ends inside a packet");
        return false;
    }

private:
    const std::vector<std::string_view>& pages_;
    std::string joined_;
    std::size_t page_ = 0, segment_ = 0, at_ = 0, last_ = 0;
    std::int64_t number_ = 0;
};

// Vorbis puts the centre between left and right and the low frequencies last. Every other format,
// and the mixer, use the order of WAVE: left, right, centre, low, back pair or centre, side pair.
std::array<unsigned char, 256> waveOrder(std::size_t channels) {
    static constexpr std::array<std::array<unsigned char, 8>, 9> from{{
        {}, {0}, {0, 1}, {0, 2, 1}, {0, 1, 2, 3}, {0, 2, 1, 3, 4}, {0, 2, 1, 5, 3, 4}, {0, 2, 1, 6, 5, 3, 4}, {0, 2, 1, 7, 5, 6, 3, 4}}};
    std::array<unsigned char, 256> order{};
    for (std::size_t i = 0; i < order.size(); ++i) order[i] = static_cast<unsigned char>(i);  // The format gives more than eight no meaning.
    if (channels < from.size()) std::ranges::copy(from[channels], order.begin());
    return order;
}
}

SoundAsset readVorbis(const std::vector<std::string_view>& pages, const Settings& settings) {
    Vorbis d;
    Packets packets(pages);
    ogg_packet packet{};
    const auto broken = [](const std::string& where) { fail(ErrorCode::Corrupt, "header", "cannot decode Ogg Vorbis: " + where + " is damaged"); };
    for (const char* header : {"the first header", "the comment header", "the header with the set-up of the decoder"})
        if (!packets.next(packet) || vorbis_synthesis_headerin(&d.info, &d.comment, &packet) != 0) broken(header);
    if (vorbis_synthesis_init(&d.state, &d.info) != 0) broken("the set-up of the decoder");
    d.running = true;
    vorbis_block_init(&d.state, &d.block);

    SoundAsset sound;
    sound.channels = std::uint32_t(d.info.channels);
    sound.sampleRate = std::uint32_t(d.info.rate);
    sound.sourceFormat = "vorbis";
    const auto order = waveOrder(sound.channels);
    int ready = 0;
    float** planes = nullptr;
    pull(sound, settings, 0, [&](float* out, std::size_t most) -> std::uint64_t {
        while ((ready = vorbis_synthesis_pcmout(&d.state, &planes)) <= 0) {
            if (!packets.next(packet)) return 0;
            if (!packet.bytes) continue;  // Some encoders fill gaps with them.
            // The pages are whole, so a packet that makes no sense was written that way.
            if (vorbis_synthesis(&d.block, &packet) != 0 || vorbis_synthesis_blockin(&d.state, &d.block) != 0)
                fail(ErrorCode::Corrupt, "data", "cannot decode Ogg Vorbis after sample " + std::to_string(sound.frames) + ": packet " + std::to_string(packet.packetno) + " is damaged");
        }
        const auto count = std::min(std::size_t(ready), most);
        for (std::size_t c = 0; c < sound.channels; ++c)
            for (std::size_t i = 0; i < count; ++i) out[i * sound.channels + c] = planes[order[c]][i];
        vorbis_synthesis_read(&d.state, int(count));
        return count;
    });
    return sound;
}
}
