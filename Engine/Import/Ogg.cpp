// Ogg files with Vorbis or FLAC inside. Every page is checked before a decoder sees it: the decoders
// skip what they miss, which would turn a damaged file into a shorter sound.
#include "Samples.hpp"
#define STB_VORBIS_HEADER_ONLY
#include <stb_vorbis.c>
#include <array>
#include <memory>

namespace haniya::importers {
namespace {
unsigned u8(std::string_view b, std::size_t i) { return static_cast<unsigned char>(b[i]); }
std::uint32_t u32(std::string_view b, std::size_t i) { return u8(b, i) | u8(b, i + 1) << 8 | u8(b, i + 2) << 16 | u8(b, i + 3) << 24; }

// The checksum of a page, counting its own four bytes as zero.
std::uint32_t checksum(std::string_view page) {
    static constexpr auto table = [] {
        std::array<std::uint32_t, 256> out{};
        for (std::uint32_t i = 0; i < 256; ++i) {
            out[i] = i << 24;
            for (int bit = 0; bit < 8; ++bit) out[i] = out[i] << 1 ^ (out[i] >> 31 ? 0x04C11DB7u : 0u);
        }
        return out;
    }();
    std::uint32_t sum = 0;
    for (std::size_t i = 0; i < page.size(); ++i) sum = sum << 8 ^ table[sum >> 24 ^ (i >= 22 && i < 26 ? 0u : u8(page, i))];
    return sum;
}

// True when no packet ends on the page.
bool isInside(std::string_view page) {
    return page.substr(6, 8) == std::string_view("\xFF\xFF\xFF\xFF\xFF\xFF\xFF\xFF", 8) &&
           page.substr(27, u8(page, 26)).find_first_not_of('\xFF') == std::string_view::npos;
}

struct Stream {
    std::uint32_t serial, next;       // The number that its next page has to carry.
    std::string_view first;           // The packet that names the codec.
    std::vector<std::string_view> pages;
    bool ended = false;
    bool sound() const { return first.starts_with("\x01vorbis") || first.starts_with("\x7F" "FLAC"); }
};
// Streams that play at the same time. A file is one of these, or several one after the other.
struct Section {
    std::size_t at;
    std::vector<Stream> streams;
    bool started = false;  // Past the first pages of its streams.
};

std::vector<Section> readPages(std::string_view bytes) {
    std::vector<Section> out;
    std::size_t pos = 0;
    while (pos < bytes.size()) {
        const auto here = [&] { return "the page at byte " + std::to_string(pos); };
        const auto broken = [&](const std::string& why) { fail(ErrorCode::Corrupt, "pages", here() + why); };
        if (bytes.substr(pos, 4) != "OggS") {
            require(pos > 0, "header", "no Ogg page found");
            bool ended = true;
            for (const auto& stream : out.back().streams) ended = ended && stream.ended;
            if (!ended || bytes.find("OggS", pos) != std::string_view::npos)
                fail(ErrorCode::Corrupt, "pages", "expected another page at byte " + std::to_string(pos));
            break;  // Something else was appended, such as a tag.
        }
        require(bytes.size() - pos >= 27, "pages", "the file ends inside a page header");
        const std::size_t segments = u8(bytes, pos + 26), body = pos + 27 + segments;
        require(body <= bytes.size(), "pages", "the file ends inside a page header");
        std::size_t size = 0;
        for (std::size_t i = 0; i < segments; ++i) size += u8(bytes, pos + 27 + i);
        require(size <= bytes.size() - body, "pages", "the file ends inside a page");
        const auto page = bytes.substr(pos, body + size - pos);
        if (checksum(page) != u32(page, 22)) broken(" is damaged (wrong checksum)");
        const std::uint32_t serial = u32(page, 14), number = u32(page, 18);
        const bool begins = u8(page, 5) & 2, ends = u8(page, 5) & 4;

        Stream* stream = nullptr;
        if (!out.empty())
            for (auto& s : out.back().streams)
                if (s.serial == serial) stream = &s;
        if (begins) {
            // Streams that play together all begin before any of them continues.
            if (out.empty() || out.back().started || (stream && stream->ended)) out.push_back({pos, {}});
            else if (stream) broken(" repeats the start of its stream");
            stream = &out.back().streams.emplace_back(Stream{serial, number, bytes.substr(body, size), {}});
        } else {
            if (!stream) broken(" belongs to a stream whose first page is missing");
            if (stream->ended) broken(" follows the last page of its stream");
            if (number != stream->next)
                broken(" has number " + std::to_string(number) + " instead of " + std::to_string(stream->next) + ", so pages are " +
                       (number > stream->next ? "missing or out of order" : "repeated or out of order"));
            out.back().started = true;
        }
        stream->pages.push_back(page);
        stream->next = number + 1;
        stream->ended = ends;
        pos += page.size();
    }
    if (out.empty()) fail(ErrorCode::Corrupt, "header", "no Ogg page found");
    return out;
}

// Vorbis puts the centre between left and right and the low frequencies last. Every other format,
// and the mixer, use the order of WAVE: left, right, centre, low, back pair or centre, side pair.
void waveOrder(SoundAsset& sound) {
    static constexpr std::array<std::array<unsigned char, 8>, 9> from{{
        {}, {0}, {0, 1}, {0, 2, 1}, {0, 1, 2, 3}, {0, 2, 1, 3, 4}, {0, 2, 1, 5, 3, 4}, {0, 2, 1, 6, 5, 3, 4}, {0, 2, 1, 7, 5, 6, 3, 4}}};
    const std::size_t n = sound.channels;
    if (n < 3 || n == 4 || n > 8) return;  // The format gives more than eight channels no meaning.
    std::array<float, 8> frame{};
    for (std::size_t at = 0; at < sound.samples.size(); at += n) {
        for (std::size_t c = 0; c < n; ++c) frame[c] = sound.samples[at + from[n][c]];
        std::copy_n(frame.begin(), n, sound.samples.begin() + std::ptrdiff_t(at));
    }
}

SoundAsset readVorbis(std::string_view bytes, std::string_view first, const Settings& settings) {
    if (bytes.size() > INT32_MAX) fail(ErrorCode::OutOfRange, "header", "Ogg Vorbis files are read up to 2 GiB; split it, or convert it to FLAC or WAV");
    // The format also allows blocks of 64 and 128 samples, which no known encoder writes.
    const unsigned smaller = first.size() > 28 ? std::min(u8(first, 28) & 15, u8(first, 28) >> 4) : 0;
    if (smaller == 6 || smaller == 7)
        fail(ErrorCode::Unsupported, "header", "Ogg Vorbis with blocks of fewer than 256 samples is not read (planned for M3-G)");
    int error = 0;
    const std::unique_ptr<stb_vorbis, decltype(&stb_vorbis_close)> input(
        stb_vorbis_open_memory(reinterpret_cast<const unsigned char*>(bytes.data()), int(bytes.size()), &error, nullptr), stb_vorbis_close);
    if (!input) fail(ErrorCode::Corrupt, "header", "cannot decode Ogg Vorbis (code " + std::to_string(error) + ")");
    const auto info = stb_vorbis_get_info(input.get());
    SoundAsset sound;
    sound.channels = std::uint32_t(info.channels);
    sound.sampleRate = info.sample_rate;
    sound.sourceFormat = "vorbis";
    pull(sound, settings, 0, [&](float* out, std::size_t n) {
        return std::uint64_t(stb_vorbis_get_samples_float_interleaved(input.get(), info.channels, out, int(n) * info.channels));
    });
    // The pages are whole, so the decoder only stops early at a packet that it cannot read.
    if (const int stopped = stb_vorbis_get_error(input.get()); stopped != VORBIS__no_error)
        fail(ErrorCode::Corrupt, "data", "cannot decode Ogg Vorbis after sample " + std::to_string(sound.frames) + " (code " + std::to_string(stopped) + ")");
    waveOrder(sound);
    return sound;
}
}

SoundAsset readOgg(std::string_view bytes, const Settings& settings, std::vector<Loss>& losses) {
    SoundAsset whole;
    for (const auto& section : readPages(bytes)) {
        const Stream* chosen = nullptr;
        std::size_t others = 0;
        for (const auto& stream : section.streams) {
            if (!chosen && stream.sound()) chosen = &stream;
            else if (stream.sound() || !stream.first.starts_with(std::string_view("fishead", 8))) ++others;
        }
        if (!chosen) {
            for (const auto& stream : section.streams)
                if (stream.first.starts_with("OpusHead"))
                    fail(ErrorCode::Unsupported, "header", "Ogg Opus is not read yet (planned for M3-G); convert it to Ogg Vorbis");
            fail(ErrorCode::Unsupported, "header", "expected Ogg Vorbis or Ogg FLAC");
        }
        if (others) losses.push_back({"pages", "the first sound is read; " + std::to_string(others) + " more stream(s) that play with it are not"});
        if (!chosen->ended)
            losses.push_back({"pages", "the stream that begins at byte " + std::to_string(section.at) + " has no end marker, so its end may be missing"});

        // The decoders expect one stream. Its pages are already in one piece unless others are between them.
        // A page inside a long packet, such as a comment with a cover picture, has no place in time, which
        // the format writes as -1. stb_vorbis refuses that value and never needs it there, so it gets a 0.
        const auto& pages = chosen->pages;
        std::string joined;
        std::string_view stream(pages.front().data(), std::size_t(pages.back().data() + pages.back().size() - pages.front().data()));
        std::size_t length = 0;
        bool inside = false;
        for (const auto& page : pages) length += page.size(), inside = inside || isInside(page);
        if (length != stream.size() || inside) {
            joined.reserve(length);
            for (const auto& page : pages) {
                joined += page;
                if (isInside(page)) joined.replace(joined.size() - page.size() + 6, 8, 8, '\0');
            }
            stream = joined;
        }
        auto part = chosen->first.starts_with("\x01vorbis") ? readVorbis(stream, chosen->first, settings) : readFlac(stream, settings);
        if (!whole.frames) {
            whole = std::move(part);
            continue;
        }
        if (part.channels != whole.channels || part.sampleRate != whole.sampleRate)
            fail(ErrorCode::Unsupported, "pages",
                 "the sound that begins at byte " + std::to_string(section.at) + " has " + std::to_string(part.channels) + " channel(s) at " +
                 std::to_string(part.sampleRate) + " Hz, the one before it " + std::to_string(whole.channels) + " at " + std::to_string(whole.sampleRate) +
                 "; joined sounds that differ are not read (planned for M3-G), so split the file or convert it to one format");
        afford(settings, "data", double(whole.samples.size() + part.samples.size()) * 4);
        whole.samples.insert(whole.samples.end(), part.samples.begin(), part.samples.end());
        whole.frames += part.frames;
        whole.seconds = double(whole.frames) / whole.sampleRate;
    }
    return whole;
}
}
