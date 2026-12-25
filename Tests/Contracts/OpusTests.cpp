// Ogg Opus: tones and where they are, the times on the pages, channels, damage. The sounds are made here by its encoder.
// OpusTests write <file> [seconds] [comments] keeps one: a tone of 440 Hz at the left and one of 660 Hz at the right, half as loud after half of the time.
#include "MemoryFiles.hpp"
#include <opus_multistream.h>
#include <cmath>
#include <fstream>
#include <functional>
#include <iostream>

namespace {
using Wave = std::function<float(std::size_t frame, unsigned channel)>;
constexpr double turn = 2 * 3.14159265358979323846;

struct Options {
    unsigned channels = 2;
    std::size_t frames = 48000;
    int gain = 0;              // 1/256 dB, in the header.
    std::int64_t begins = 0;   // What the first page says was heard before.
    std::size_t perPage = 20;  // Packets.
    std::vector<std::string> tags{};
};

void put(std::string& to, std::size_t at, std::uint64_t value, std::size_t bytes) {
    for (std::size_t i = 0; i < bytes; ++i) to[at + i] = char(value >> (8 * i));
}
std::string page(const std::vector<std::string>& packets, std::uint64_t time, std::uint32_t number, int flags) {
    std::string sizes, body, out = "OggS";
    for (const auto& p : packets) sizes.append(p.size() / 255, '\xFF'), sizes += char(p.size() % 255), body += p;
    out.resize(27), out[5] = char(flags), put(out, 6, time, 8), put(out, 14, 9, 4), put(out, 18, number, 4), out[26] = char(sizes.size());
    out += sizes + body;
    std::uint32_t sum = 0;
    for (const char c : out) {
        sum ^= std::uint32_t(std::uint8_t(c)) << 24;
        for (int bit = 0; bit < 8; ++bit) sum = sum << 1 ^ (sum >> 31 ? 0x04C11DB7u : 0u);
    }
    put(out, 22, sum, 4);
    return out;
}

std::string encode(const Options& o, const Wave& wave) {
    int streams = 1, coupled = int(o.channels) - 1, code = 0, skipped = 0;
    unsigned char mapping[8]{0, 1};
    auto* encoder = o.channels > 2 ? opus_multistream_surround_encoder_create(48000, int(o.channels), 1, &streams, &coupled, mapping, OPUS_APPLICATION_AUDIO, &code)
                                   : opus_multistream_encoder_create(48000, int(o.channels), streams, coupled, mapping, OPUS_APPLICATION_AUDIO, &code);
    check(encoder, "no encoder");
    opus_multistream_encoder_ctl(encoder, OPUS_SET_BITRATE(int(o.channels) * 96000));
    opus_multistream_encoder_ctl(encoder, OPUS_GET_LOOKAHEAD(&skipped));
    std::string head = "OpusHead";
    head.resize(19), head[8] = 1, head[9] = char(o.channels), put(head, 10, std::uint64_t(skipped), 2), put(head, 12, 44100, 4), put(head, 16, std::uint64_t(o.gain), 2);
    if (o.channels > 2) head[18] = 1, head += char(streams), head += char(coupled), head.append(reinterpret_cast<const char*>(mapping), o.channels);
    std::string tags = "OpusTags";
    tags.resize(16);
    put(tags, 12, o.tags.size(), 4);
    for (const auto& t : o.tags) tags.resize(tags.size() + 4), put(tags, tags.size() - 4, t.size(), 4), tags += t;
    std::string out = page({head}, 0, 0, 2) + page({tags}, 0, 1, 0);
    constexpr std::size_t block = 960;
    std::vector<float> in(block * o.channels);
    std::vector<unsigned char> packed(4000 * o.channels);
    std::vector<std::string> packets;
    const std::size_t whole = o.frames + std::size_t(skipped);
    std::uint32_t number = 2;
    for (std::size_t at = 0; at < whole; at += block) {
        for (std::size_t i = 0; i < block; ++i)
            for (unsigned c = 0; c < o.channels; ++c) in[i * o.channels + c] = at + i < o.frames ? wave(at + i, c) : 0;
        const auto size = opus_multistream_encode_float(encoder, in.data(), int(block), packed.data(), opus_int32(packed.size()));
        check(size > 0, "encoding failed");
        packets.emplace_back(reinterpret_cast<const char*>(packed.data()), std::size_t(size));
        const bool last = at + block >= whole;
        if (packets.size() == o.perPage || last) out += page(packets, std::uint64_t(o.begins) + (last ? whole : at + block), number++, last ? 4 : 0), packets.clear();
    }
    opus_multistream_encoder_destroy(encoder);
    return out;
}

double tone(const content::SoundAsset& s, unsigned channel, double hz, std::size_t from, std::size_t count = 9600) {
    double a = 0, b = 0;
    for (std::size_t i = 0; i < count; ++i) {
        const double v = s.samples[(from + i) * s.channels + channel], angle = turn * hz * double(from + i) / 48000;
        a += v * std::sin(angle), b += v * std::cos(angle);
    }
    return std::hypot(a, b) * 2 / double(count);
}
float two(std::size_t i, unsigned channel) { return float(.4 * std::sin(turn * (channel ? 660 : 440) * double(i) / 48000)); }

void stereo() {
    const auto s = good<content::SoundAsset>("a.opus", encode({}, two), Kind::Sound);
    check(s.channels == 2 && s.sampleRate == 48000 && s.sourceFormat == "opus", "format");
    check(s.frames == 48000, "length is " + std::to_string(s.frames));  // What the encoder put before and after is gone.
    for (const unsigned c : {0u, 1u}) {
        check(std::abs(tone(s, c, c ? 660 : 440, 9600) - .4) < .02, "the tone of channel " + std::to_string(c) + " has strength " + std::to_string(tone(s, c, c ? 660 : 440, 9600)));
        check(tone(s, c, c ? 440 : 660, 9600) < .02, "a tone in the other channel");
    }
    double off = 0;  // Nothing is late: the samples are those that went in.
    for (std::size_t i = 4800; i < 43200; ++i) off = std::max(off, double(std::abs(s.samples[i * 2] - two(i, 0))));
    check(off < .05, "samples are off by " + std::to_string(off));
    const auto half = good<content::SoundAsset>("a.ogg", encode({.gain = -1541}, two), Kind::Sound);  // -6.02 dB
    check(std::abs(tone(half, 0, 440, 9600) - .2) < .01, "the gain of the header");
    const auto later = good<content::SoundAsset>("a.opus", encode({.begins = 480000}, two), Kind::Sound);  // Cut from something longer.
    check(later == s, "a sound that begins later");
    for (const std::size_t frames : {1u, 700u, 961u}) {
        const auto little = good<content::SoundAsset>("a.opus", encode({.channels = 1, .frames = frames}, two), Kind::Sound);
        check(little.frames == frames && little.channels == 1, std::to_string(frames) + " samples became " + std::to_string(little.frames));
    }
    const auto again = good<content::SoundAsset>("a.opus", encode({}, two) + encode({.channels = 1, .frames = 4800}, two), Kind::Sound);
    check(again.frames == 52800 && again.channels == 2, "one after the other");
}

void surround() {
    // Written in the order of Opus: left, centre, right, left and right behind, low.
    constexpr double hz[]{400, 500, 600, 700, 800, 60};
    const auto s = good<content::SoundAsset>("a.opus", encode({.channels = 6}, [&](std::size_t i, unsigned c) { return float(.3 * std::sin(turn * hz[c] * double(i) / 48000)); }), Kind::Sound);
    constexpr double wanted[]{400, 600, 500, 60, 700, 800};
    check(s.channels == 6 && s.frames == 48000, "six channels");
    for (unsigned c = 0; c < 6; ++c) check(std::abs(tone(s, c, wanted[c], 9600) - .3) < .03, "channel " + std::to_string(c) + " has another tone");
}

void repeats() {
    const auto loop = [](std::vector<std::string> tags) { return good<content::SoundAsset>("a.opus", encode({.tags = std::move(tags)}, two), Kind::Sound).loop; };
    using Part = std::pair<std::uint64_t, std::uint64_t>;
    check(!loop({"TITLE=x"}) && !loop({"LOOPLENGTH=5"}) && !loop({"LOOPSTART=48000"}), "no loop");
    check(loop({"TITLE=x", "LoopStart=1000", "LOOPLENGTH=2000"}) == Part{1000, 2999}, "LOOPLENGTH");
    check(loop({"LOOPSTART=1000", "LOOPEND=99999"}) == Part{1000, 47999} && loop({"LOOPSTART=0"}) == Part{0, 47999}, "LOOPEND");
}

void damaged() {
    const auto file = encode({.frames = 9600}, two);
    auto sphere = encode({.channels = 6, .frames = 9600}, two);
    bad("a.opus", file.substr(0, file.size() / 2), Kind::Sound, ErrorCode::Corrupt, "ends inside a page");
    auto bent = file;
    bent[bent.size() / 2] = char(bent[bent.size() / 2] ^ 1);
    bad("a.opus", bent, Kind::Sound, ErrorCode::Corrupt, "wrong checksum");
    const auto headed = [&](std::string head) { return page({std::move(head)}, 0, 0, 2) + page({"OpusTags" + std::string(8, '\0')}, 0, 1, 4); };
    std::string head = "OpusHead" + std::string("\1\2\0\0\0\0\0\0\0\0\0", 11);
    bad("a.opus", headed(head), Kind::Sound, ErrorCode::Corrupt, "no samples");
    bad("a.opus", headed(head.substr(0, 12)), Kind::Sound, ErrorCode::Corrupt, "too short");
    auto changed = head;
    changed[8] = 0x20;
    bad("a.opus", headed(changed), Kind::Sound, ErrorCode::Corrupt, "version 32");
    changed = head, changed[9] = 3;
    bad("a.opus", headed(changed), Kind::Sound, ErrorCode::Corrupt, "need a table");
    changed = head, changed[9] = 4, changed[18] = 2, changed += std::string("\4\0\0\1\2\3", 6);
    bad("a.opus", headed(changed), Kind::Sound, ErrorCode::Unsupported, "a sphere around the listener");
    changed[18] = 1, changed[19] = 1, changed[20] = 5;
    bad("a.opus", headed(changed), Kind::Sound, ErrorCode::Corrupt, "makes no sense");
    bad("a.opus", page({head}, 0, 0, 2) + page({"OpusTags" + std::string(8, '\0')}, 0, 1, 0) + page({std::string("\xFF\xFF\xFF", 3)}, 960, 2, 4), Kind::Sound, ErrorCode::Corrupt, "packet 2 is damaged");
}
}

int main(int argc, char** argv) try {
    if (argc > 2 && std::string_view(argv[1]) == "write") {
        const auto frames = std::size_t(48000 * (argc > 3 ? std::stod(argv[3]) : 1.));
        const auto file = encode({.frames = frames, .perPage = 50, .tags = {argv + std::min(argc, 4), argv + argc}}, [&](std::size_t i, unsigned c) { return two(i, c) * (i * 2 < frames ? 1 : .5f); });
        std::ofstream(argv[2], std::ios::binary) << file;
        return 0;
    }
    stereo();
    surround();
    repeats();
    damaged();
    std::cout << "OpusTests: all passed\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr << "OpusTests: " << e.what() << "\n";
    return 1;
}
