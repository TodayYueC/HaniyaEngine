// Vorbis, packet by packet from pages that are known to be whole.
#include "OggPackets.hpp"
#include <vorbis/codec.h>
#include <algorithm>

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
}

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
    std::vector<std::string_view> comments;
    for (int i = 0; i < d.comment.comments; ++i) comments.emplace_back(d.comment.user_comments[i], std::size_t(d.comment.comment_lengths[i]));
    loopOf(sound, comments);
    return sound;
}
}
