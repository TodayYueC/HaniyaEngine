// Ogg files with Vorbis, Opus or FLAC inside. Every page is checked before a decoder sees it: the decoders
// skip what they miss, which would turn a damaged file into a shorter sound.
#include "Ogg.hpp"
#include <algorithm>
#include <array>
#include <charconv>
#include <optional>
#include <string>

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

struct Stream {
    std::uint32_t serial, next;       // The number that its next page has to carry.
    std::string_view first;           // The packet that names the codec.
    std::vector<std::string_view> pages;
    bool ended = false;
    bool sound() const { return first.starts_with("\x01vorbis") || first.starts_with("\x7F" "FLAC") || opus(); }
    bool opus() const { return first.starts_with("OpusHead"); }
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

// dr_flac expects one piece of memory with nothing but its stream. `joined` holds it where other pages are between.
std::string_view contiguous(const std::vector<std::string_view>& pages, std::string& joined) {
    const std::string_view span(pages.front().data(), std::size_t(pages.back().data() + pages.back().size() - pages.front().data()));
    std::size_t length = 0;
    for (const auto& page : pages) length += page.size();
    if (length == span.size()) return span;
    joined.reserve(length);
    for (const auto& page : pages) joined += page;
    return joined;
}
}

SoundAsset readOgg(std::string_view bytes, const Settings& settings, std::vector<Loss>& losses) {
    SoundAsset whole;
    for (const auto& section : readPages(bytes)) {
        std::vector<const Stream*> sounds;
        std::size_t others = 0;
        for (const auto& stream : section.streams) {
            if (stream.sound()) sounds.push_back(&stream);
            else others += !stream.first.starts_with(std::string_view("fishead", 8));
        }
        if (sounds.empty()) fail(ErrorCode::Unsupported, "header", "expected Vorbis, Opus or FLAC in the Ogg file");
        const auto where = "the part that begins at byte " + std::to_string(section.at);
        const auto track = settings.track.value_or(0);
        if (track >= sounds.size())
            fail(ErrorCode::OutOfRange, "track", "track " + std::to_string(track) + ": " + where + " has " + std::to_string(sounds.size()) + " sound(s) that play at the same time, counted from 0");
        if (sounds.size() > 1 && !settings.track)
            losses.push_back({"pages", "the first of " + std::to_string(sounds.size()) + " sounds that play at the same time is read; track: 1 reads the next one"});
        if (others) losses.push_back({"pages", std::to_string(others) + " stream(s) that are no Vorbis, Opus or FLAC sound are left out"});
        const auto& chosen = *sounds[track];
        if (!chosen.ended)
            losses.push_back({"pages", "the stream that begins at byte " + std::to_string(section.at) + " has no end marker, so its end may be missing"});
        std::string joined;
        auto part = chosen.first.starts_with("\x01vorbis") ? readVorbis(chosen.pages, settings) : chosen.opus() ? readOpus(chosen.pages, settings) : readFlac(contiguous(chosen.pages, joined), settings);
        if (whole.frames) append(whole, std::move(part), settings);
        else whole = std::move(part);
    }
    return whole;
}

void loopOf(SoundAsset& sound, const std::vector<std::string_view>& comments) {
    const auto number = [&](std::string_view name) -> std::optional<std::uint64_t> {
        for (const auto& c : comments) {
            const auto same = [](char a, char b) { return (a >= 'a' && a <= 'z' ? a - 32 : a) == b; };
            if (c.size() <= name.size() || c[name.size()] != '=' || !std::equal(name.begin(), name.end(), c.begin(), [&](char a, char b) { return same(b, a); })) continue;
            std::uint64_t v = 0;
            if (std::from_chars(c.data() + name.size() + 1, c.data() + c.size(), v).ec == std::errc{}) return v;
        }
        return {};
    };
    const auto start = number("LOOPSTART");
    if (!start) return;
    const auto length = number("LOOPLENGTH"), end = number("LOOPEND");
    repeat(sound, *start, length ? *start + *length : end ? *end : sound.frames);
}
}
