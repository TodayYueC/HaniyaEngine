// Opus, packet by packet from pages that are known to be whole. It always plays at 48 kHz, whatever was recorded.
#include "OggPackets.hpp"
#include <opus_multistream.h>
#include <algorithm>
#include <cmath>
#include <memory>

namespace haniya::importers {
SoundAsset readOpus(const std::vector<std::string_view>& pages, const Settings& settings) {
    Packets packets(pages);
    ogg_packet packet{};
    const auto broken = [](const std::string& what) { fail(ErrorCode::Corrupt, "header", "cannot decode Ogg Opus: " + what); };
    const auto byte = [&](int i) { return unsigned(packet.packet[i]); };
    if (!packets.next(packet) || packet.bytes < 19) broken("the first header is too short");
    if (byte(8) & 0xF0) broken("version " + std::to_string(byte(8)) + " is not known");
    const unsigned channels = byte(9), skipped = byte(10) | byte(11) << 8, family = byte(18);
    const float gain = std::pow(10.0f, float(std::int16_t(byte(16) | byte(17) << 8)) / (20 * 256));
    if (!channels) broken("it has no channels");
    unsigned streams = 1, coupled = channels - 1;
    std::array<unsigned char, 256> mapping{0, 1};
    if (family) {
        if (family != 1 && family != 255)
            fail(ErrorCode::Unsupported, "header", "the channels are of family " + std::to_string(family) + ", such as those of a sphere around the listener; export it with speakers, as stereo for example");
        if (packet.bytes < 21 + long(channels)) broken("the table of channels is too short");
        streams = byte(19), coupled = byte(20);
        for (unsigned i = 0; i < channels; ++i) mapping[i] = packet.packet[21 + i];
    } else if (channels > 2) {
        broken("more than two channels need a table");
    }
    if (family == 1 && channels > 8) broken("speakers are at most 8 channels");
    int code = 0;
    const std::unique_ptr<OpusMSDecoder, decltype(&opus_multistream_decoder_destroy)> decoder(
        opus_multistream_decoder_create(48000, int(channels), int(streams), int(coupled), mapping.data(), &code), opus_multistream_decoder_destroy);
    if (!decoder) broken("the table of channels makes no sense");
    if (!packets.next(packet) || packet.bytes < 8 || std::string_view(reinterpret_cast<const char*>(packet.packet), 8) != "OpusTags") broken("the comment header is damaged");
    const std::string tags(reinterpret_cast<const char*>(packet.packet) + 8, std::size_t(packet.bytes) - 8);

    SoundAsset sound;
    sound.channels = channels;
    sound.sampleRate = 48000;
    sound.sourceFormat = "opus";
    const auto order = waveOrder(family == 255 ? 255 : channels);  // Of 255 only the file's maker knows what they are.
    constexpr int longest = 5760;  // 120 ms, the most that a packet holds.
    std::vector<float> block(std::size_t(longest) * channels);
    // Pages say how much was heard when they end. The first says where the file begins, the last where it is cut.
    std::int64_t decoded = 0, begins = -1;
    std::size_t at = 0, ready = 0, skip = skipped;
    pull(sound, settings, 0, [&](float* out, std::size_t most) -> std::uint64_t {
        while (at == ready) {
            if (!packets.next(packet)) return 0;
            const int got = opus_multistream_decode_float(decoder.get(), packet.packet, opus_int32(packet.bytes), block.data(), longest, 0);
            if (got < 0) fail(ErrorCode::Corrupt, "data", "cannot decode Ogg Opus after sample " + std::to_string(sound.frames) + ": packet " + std::to_string(packet.packetno) + " is damaged");
            decoded += got, ready = std::size_t(got);
            if (packet.granulepos >= 0) {
                if (begins < 0) begins = packet.e_o_s ? 0 : std::max<std::int64_t>(packet.granulepos - decoded, 0);
                if (packet.e_o_s) ready -= std::size_t(std::clamp<std::int64_t>(begins + decoded - packet.granulepos, 0, got));
            }
            at = std::min(skip, ready), skip -= at;
        }
        const auto count = std::min(ready - at, most);
        for (std::size_t i = 0; i < count; ++i)
            for (std::size_t c = 0; c < channels; ++c) out[i * channels + c] = block[(at + i) * channels + order[c]] * gain;
        at += count;
        return count;
    });
    std::vector<std::string_view> comments;
    std::size_t place = 0;
    const auto next = [&] {  // Vendor, number of comments, comments; each text with its length before it.
        if (tags.size() - place < 4) return std::uint32_t(0);
        std::uint32_t v = 0;
        for (std::size_t i = 4; i-- > 0;) v = v << 8 | static_cast<unsigned char>(tags[place + i]);
        return place += 4, v;
    };
    place += std::min<std::size_t>(next(), tags.size() - place);
    for (auto left = next(); left && place < tags.size(); --left) {
        const auto size = std::min<std::size_t>(next(), tags.size() - place);
        comments.emplace_back(tags.data() + place, size);
        place += size;
    }
    loopOf(sound, comments);
    return sound;
}
}
