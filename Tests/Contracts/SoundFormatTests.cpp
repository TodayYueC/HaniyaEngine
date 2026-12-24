// Ogg files with Vorbis and FLAC: channels, pages, damage, sounds one after the other and at the same time.
#include "MemoryFiles.hpp"
#include "VorbisWriter.hpp"
#include <algorithm>
#include <cmath>
#include <iostream>
#include <map>

namespace {
// How strong a tone is in one channel, over whole periods of it.
double tone(const std::vector<float>& samples, std::size_t channels, std::size_t channel, double hz) {
    double s = 0, c = 0;
    constexpr std::size_t from = 1200, count = 2400;  // 50 ms at 48 kHz, away from both ends.
    for (std::size_t i = 0; i < count; ++i) {
        const double angle = 2 * 3.14159265358979323846 * hz * double(i) / 48000, v = samples[(from + i) * channels + channel];
        s += v * std::sin(angle), c += v * std::cos(angle);
    }
    return std::hypot(s, c) * 2 / count;
}

// Every channel of a file has a tone of its own, so a swap shows whichever two channels it hits.
void surround(const std::filesystem::path& fixtures) {
    enum Side { Left = 1, Right = 2, Both = 3, Low = 0 };
    const std::map<std::size_t, std::vector<Side>> layouts{{3, {Left, Right, Both}}, {4, {Left, Right, Left, Right}}, {5, {Left, Right, Both, Left, Right}},
        {6, {Left, Right, Both, Low, Left, Right}}, {7, {Left, Right, Both, Low, Both, Left, Right}}, {8, {Left, Right, Both, Low, Left, Right, Left, Right}}};
    for (const auto& [n, sides] : layouts) {
        const std::string file = n == 6 ? "surround.ogg" : "surround" + std::to_string(n) + ".ogg";
        const auto sound = good<content::SoundAsset>("Sounds/" + file, read(fixtures / file), Kind::Sound);
        check(sound.channels == n && sound.frames == 4800, file + " size");
        const auto two = importers::stereo(sound);
        for (std::size_t c = 0; c < n; ++c) {
            const bool low = sides[c] == Low;
            const double hz = low ? 100 : 400. * double(c + 1), strength = double(c + 1) / 10;
            for (std::size_t in = 0; in < n; ++in) {  // The encoder makes the low one stronger.
                const double heard = tone(sound.samples, n, in, hz), wanted = in == c ? strength : 0;
                check(std::abs(heard - wanted) < (low && in == c ? .15 : .012), file + ": the tone of channel " + std::to_string(c) + " has strength " +
                      std::to_string(heard) + " in channel " + std::to_string(in));
            }
            for (const std::size_t ear : {0u, 1u}) {
                const double wanted = sides[c] & (1 << ear) ? strength * (c < 2 ? 1 : std::sqrt(.5)) : 0;
                check(std::abs(tone(two, 2, ear, hz) - wanted) < .012, file + ": channel " + std::to_string(c) + " folds to stereo on the wrong side");
            }
        }
    }
}

// Gives every page of an Ogg file the right checksum again, so that damage reaches the decoder.
void sealPages(std::string& ogg) {
    for (std::size_t pos = 0; pos + 27 <= ogg.size() && ogg.compare(pos, 4, "OggS") == 0;) {
        std::size_t end = pos + 27 + std::uint8_t(ogg[pos + 26]);
        if (end > ogg.size()) return;
        for (std::size_t i = pos + 27, last = end; i < last; ++i) end += std::uint8_t(ogg[i]);
        if (end > ogg.size()) return;
        std::uint32_t sum = 0;
        ogg.replace(pos + 22, 4, 4, '\0');
        for (std::size_t i = pos; i < end; ++i) {
            sum ^= std::uint32_t(std::uint8_t(ogg[i])) << 24;
            for (int bit = 0; bit < 8; ++bit) sum = sum << 1 ^ (sum >> 31 ? 0x04C11DB7u : 0u);
        }
        for (std::size_t i = 0; i < 4; ++i) ogg[pos + 22 + i] = char(sum >> (8 * i));
        pos = end;
    }
}

std::vector<std::string> pagesOf(const std::string& ogg) {
    std::vector<std::string> out;
    for (std::size_t pos = 0; pos < ogg.size();) {
        const auto next = std::min(ogg.size(), ogg.find("OggS", pos + 4));
        out.push_back(ogg.substr(pos, next - pos));
        pos = next;
    }
    return out;
}
std::string join(const std::vector<std::string>& pages) {
    std::string out;
    for (const auto& page : pages) out += page;
    return out;
}
void number(std::string& page, std::size_t at, std::uint32_t value) {
    for (std::size_t i = 0; i < 4; ++i) page[at + i] = char(value >> (8 * i));
}
// The file with a comment as long as a cover picture, which fills several pages. No packet ends on
// some of them, and the format marks those with a position of -1.
std::string withCover(const std::string& ogg) {
    auto pages = pagesOf(ogg);
    std::string& headers = pages[1];  // The comment and the set-up of the decoder.
    const std::size_t segments = std::uint8_t(headers[26]), body = 27 + segments;
    std::string packet;
    std::size_t used = 0, size = 0;
    do size += std::uint8_t(headers[27 + used]);
    while (std::uint8_t(headers[27 + used++]) == 255);
    packet = headers.substr(body, size);
    const std::size_t vendor = packet.find("vorbis") + 6;
    std::size_t count = vendor + 4;
    for (std::size_t i = 0; i < 4; ++i) count += std::size_t(std::uint8_t(packet[vendor + i])) << (8 * i);
    const std::string cover = "METADATA_BLOCK_PICTURE=" + std::string(200000, 'A');
    std::string length(4, '\0');
    number(length, 0, std::uint32_t(cover.size()));
    packet.insert(count + 4, length + cover);
    packet[count] = char(packet[count] + 1);

    std::vector<std::string> out{pages[0]};
    for (std::size_t at = 0; at <= packet.size();) {
        const std::size_t left = packet.size() - at, full = std::min<std::size_t>(left / 255, 255);
        const bool last = full < 255;
        std::string page = headers.substr(0, 26);
        page[5] = char(at ? 1 : 0);
        if (!last) page.replace(6, 8, 8, '\xFF');
        page += char(full + last);
        page.append(full, '\xFF');
        if (last) page += char(left % 255);
        page += packet.substr(at, last ? left : full * 255);
        out.push_back(std::move(page));
        at += last ? left + 1 : full * 255;
    }
    // What followed the comment on its page, then the rest.
    std::string rest = headers.substr(0, 26) + char(segments - used) + headers.substr(27 + used, segments - used) + headers.substr(body + size);
    out.push_back(std::move(rest));
    out.insert(out.end(), pages.begin() + 2, pages.end());
    for (std::size_t i = 0; i < out.size(); ++i) number(out[i], 18, std::uint32_t(i));
    auto all = join(out);
    sealPages(all);
    return all;
}

// Lost, repeated, swapped and joined pages. Each of them has a right checksum.
void oggPages(const std::filesystem::path& fixtures) {
    const std::string flac = read(fixtures / "pages.oga");
    const auto native = good<content::SoundAsset>("Sounds/pages.oga", flac, Kind::Sound);
    check(native.sourceFormat == "flac16" && native.sampleRate == 8000 && native.channels == 1, "FLAC in Ogg");
    // A FLAC stream may leave out its length, and then nothing but the pages tells that some are gone.
    std::string unstated = flac;
    const std::size_t info = unstated.find("fLaC") + 8;
    unstated[info + 13] = char(unstated[info + 13] & 0xF0);
    unstated.replace(info + 14, 4, 4, '\0');
    sealPages(unstated);
    const std::string vorbis = read(fixtures / "pages.ogg"), cover = withCover(vorbis);
    check(cover.size() > vorbis.size() + 200000 && good<content::SoundAsset>("a.ogg", cover, Kind::Sound) == good<content::SoundAsset>("a.ogg", vorbis, Kind::Sound),
          "a cover picture changes the sound");
    for (const std::string& file : {vorbis, flac, unstated, cover}) {
        const std::string name = "Sounds/pages.ogg";
        const auto pages = pagesOf(file);
        const auto whole = good<content::SoundAsset>(name, file, Kind::Sound);
        check(pages.size() > 5, "the fixture has too few pages");
        const auto refused = [&](const std::vector<std::string>& damaged, const std::string& says, const std::string& what) {
            const auto out = load(name, join(damaged), Kind::Sound);
            check(!out.value && out.error.code == ErrorCode::Corrupt && out.error.path == name + "#pages", what + " was read");
            check(out.error.message.find(says) != std::string::npos, what + ": \"" + out.error.message + "\" lacks \"" + says + "\"");
        };
        std::size_t at = 0;
        for (std::size_t i = 0; i < pages.size(); at += pages[i++].size()) {
            const std::string here = "at byte " + std::to_string(at), page = "page " + std::to_string(i);
            auto damaged = pages;
            damaged.erase(damaged.begin() + std::ptrdiff_t(i));
            if (i + 1 < pages.size()) refused(damaged, here, "a file without " + page);
            else {
                const auto cut = load(name, join(damaged), Kind::Sound);  // Nothing after it shows that a page is gone.
                if (cut.value) check(cut.losses.size() == 1 && cut.losses[0].what.find("no end marker") != std::string::npos, "a lost end is reported");
                else check(cut.error.code == ErrorCode::Corrupt, "a lost end");
                importers::Settings strict;
                strict.strict = true;
                check(!load(name, join(damaged), Kind::Sound, strict).value, "strict refuses a lost end");
            }
            damaged = pages;
            damaged.insert(damaged.begin() + std::ptrdiff_t(i), pages[i]);
            refused(damaged, "at byte " + std::to_string(at + pages[i].size()), "a file with " + page + " twice");
            if (i + 1 < pages.size()) {
                damaged = pages;
                std::swap(damaged[i], damaged[i + 1]);
                refused(damaged, here, "a file with " + page + " after the next one");
            }
        }
        // One file after another, with the same stream number and with a new one.
        auto other = pages;
        for (auto& page : other) number(page, 14, 77);
        auto second = join(other);
        sealPages(second);
        for (const std::string& next : {file, second}) {
            const auto both = load(name, file + next, Kind::Sound);
            check(both.value && both.losses.empty(), "joined files: " + both.error.message);
            const auto& sound = std::get<content::SoundAsset>(*both.value);
            auto twice = whole.samples;
            twice.insert(twice.end(), whole.samples.begin(), whole.samples.end());
            check(sound.samples == twice && sound.frames == 2 * whole.frames && std::abs(sound.seconds - 2 * whole.seconds) < 1e-9, "both parts of joined files");
        }
        refused({file, join({pages.begin() + 1, pages.end()})}, "at byte " + std::to_string(file.size()), "a second part without its first page");
        // Two streams at the same time: the first one is read, the other is reported.
        std::vector<std::string> mixed;
        other = pagesOf(second);
        for (std::size_t i = 0; i < pages.size(); ++i) mixed.push_back(pages[i]), mixed.push_back(other[i]);
        const auto one = load(name, join(mixed), Kind::Sound);
        check(one.value && std::get<content::SoundAsset>(*one.value) == whole && one.losses.size() == 1, "interleaved streams: " + one.error.message);
    }
}

// Broken Ogg Vorbis: the lengths and counts of its comments, then random damage anywhere in the file.
void brokenVorbis(const std::filesystem::path& fixtures, int rounds) {
    const std::string name = "Sounds/broken.ogg", ogg = read(fixtures / "spark.ogg"), six = read(fixtures / "surround.ogg");
    const auto u32 = [&](std::size_t at) {
        std::uint32_t value = 0;
        for (std::size_t i = 4; i-- > 0;) value = value << 8 | std::uint8_t(ogg[at + i]);
        return value;
    };
    const auto put = [](std::string& to, std::size_t at, std::uint32_t value) {
        for (std::size_t i = 0; i < 4; ++i) to[at + i] = char(value >> (8 * i));
    };
    std::string sealed = ogg;
    sealPages(sealed);
    check(sealed == ogg, "the checksums of the fixture");
    const std::size_t vendor = ogg.find("\x03" "vorbis") + 7;
    const std::size_t count = vendor + 4 + u32(vendor), first = count + 4;
    check(first + 4 < ogg.size() && u32(count) == 1, "the fixture holds one comment");
    struct Case { std::size_t at; std::uint32_t value, length; };
    for (const Case& c : {Case{count, 20000, 0xFFFFFFFE}, Case{count, 0x20000001, 0}, Case{count, 0x7FFFFFFF, 0},
             Case{vendor, 0xFFFFFFFF, 0}, Case{vendor, 0x7FFFFFFF, 0}, Case{vendor, 0xFFFFFFF8, 0},
             Case{count, 1, 0x7FFFFFFF}, Case{count, 1, 0xFFFFFFFF}}) {
        std::string broken = ogg;
        put(broken, first, c.length);
        put(broken, c.at, c.value);
        bad(name, broken, Kind::Sound, ErrorCode::Corrupt, "is damaged (wrong checksum)");
        sealPages(broken);
        bad(name, broken, Kind::Sound, ErrorCode::Corrupt, "cannot decode Ogg Vorbis");
    }
    bad(name, ogg.substr(0, ogg.rfind("OggS")) + "tail", Kind::Sound, ErrorCode::Corrupt, "expected another page at byte ");
    check(good<content::SoundAsset>(name, ogg + "tail", Kind::Sound) == good<content::SoundAsset>(name, ogg, Kind::Sound), "a tag after the last page");

    // The set-up of the decoder is dense, so half of the damage goes there. With the checksums made
    // right again a file may still load; without them only a cut between two pages may.
    std::uint32_t state = 1;
    const auto next = [&](std::size_t below) {
        state ^= state << 13, state ^= state >> 17, state ^= state << 5;
        return std::size_t(state) % below;
    };
    int refused = 0;
    for (int round = 0; round < rounds; ++round) {
        std::string broken = round % 3 ? ogg : six;
        if (round % 4 == 0) broken.resize(next(broken.size()));
        const std::string before = broken;
        for (std::size_t n = next(8) + (round % 4 != 0); n && !broken.empty(); --n)
            broken[next(round % 2 ? std::min<std::size_t>(broken.size(), 4096) : broken.size())] = char(next(256));
        const std::string what = "round " + std::to_string(round);
        const auto raw = load(name, broken, Kind::Sound);
        check(raw.value ? broken == before && (round % 4 || !raw.losses.empty()) : raw.error.code == ErrorCode::Corrupt, what + " passed or named another error");
        check(raw.value || raw.error.path.starts_with(name), what + " names no file");
        sealPages(broken);
        const auto decoded = load(name, broken, Kind::Sound);
        check(decoded.value || decoded.error.path.starts_with(name), what + " names no file");
        refused += !decoded.value;
    }
    std::cout << rounds << " damaged Ogg files with right checksums: " << refused << " refused, " << rounds - refused << " decoded\n";
}

// Blocks of every size after each other, among them those of 64 and 128 samples, against what the format says they sound like.
struct Written {
    std::string bytes;
    std::vector<double> wave;
};
Written written(int small, int large, int rate, std::vector<vorbiswriter::Block> blocks, std::uint32_t serial = 5, std::uint64_t missing = 0) {
    Written out{{}, vorbiswriter::wave(small, large, blocks)};
    std::vector<std::uint64_t> ends;
    std::uint64_t end = 0;
    for (std::size_t b = 0; b < blocks.size(); ++b) {
        if (b) end += ((1u << (blocks[b - 1].large ? large : small)) + (1u << (blocks[b].large ? large : small))) / 4;
        ends.push_back(end);
    }
    ends.back() -= missing;
    out.wave.resize(out.wave.size() - missing);
    out.bytes = vorbiswriter::ogg(vorbiswriter::packets(small, large, rate, blocks), ends, serial);
    sealPages(out.bytes);
    return out;
}
void same(const content::SoundAsset& sound, std::size_t channel, std::size_t from, const std::vector<double>& wave, const std::string& what) {
    check(sound.frames >= from + wave.size(), what + " has " + std::to_string(sound.frames) + " samples");
    for (std::size_t i = 0; i < wave.size(); ++i)
        check(std::abs(sound.samples[(from + i) * sound.channels + channel] - wave[i]) < .002, what + ": sample " + std::to_string(i) + " is " +
              std::to_string(sound.samples[(from + i) * sound.channels + channel]) + " instead of " + std::to_string(wave[i]));
}
std::vector<vorbiswriter::Block> noise(int small, std::uint32_t seed) {
    std::vector<vorbiswriter::Block> blocks;
    for (const bool large : {false, false, true, true, false, true, false, false}) {
        auto& block = blocks.emplace_back(vorbiswriter::Block{large, {}});
        for (int i = 0; i < 1 << (small - 1); ++i) seed = seed * 1103515245 + 12345, block.spectrum.push_back(int(seed >> 16 & 15) - 8);
    }
    return blocks;
}
void smallBlocks() {
    for (const auto& [small, large] : {std::pair{6, 6}, {6, 7}, {7, 7}, {7, 8}, {6, 13}, {8, 11}}) {
        const auto file = written(small, large, 8000, noise(small, 7));
        const auto what = "blocks of 2^" + std::to_string(small) + " and 2^" + std::to_string(large);
        const auto sound = good<content::SoundAsset>("Sounds/small.ogg", file.bytes, Kind::Sound);
        check(sound.frames == file.wave.size() && sound.channels == 1 && sound.sampleRate == 8000, what);
        same(sound, 0, 0, file.wave, what);
    }
    const auto cut = written(6, 7, 8000, noise(6, 9), 5, 11);  // The last page says that the sound ends before its block does.
    const auto sound = good<content::SoundAsset>("Sounds/small.ogg", cut.bytes, Kind::Sound);
    check(sound.frames == cut.wave.size(), "the end inside a block");
    same(sound, 0, 0, cut.wave, "the end inside a block");
}

// Sounds that play at the same time, and sounds in formats of their own one after the other.
void tracks(const std::filesystem::path& fixtures) {
    const auto low = written(6, 7, 8000, {{true, {4}}, {true, {3, 1}}, {false, {2}}, {true, {-3, 2}}, {true, {1}}, {true, {4}}}), noisy = written(6, 7, 8000, noise(6, 3), 6);
    const auto one = pagesOf(low.bytes), two = pagesOf(noisy.bytes);
    std::string both = one[0] + two[0];
    for (std::size_t i = 1; i < std::max(one.size(), two.size()); ++i) both += (i < one.size() ? one[i] : "") + (i < two.size() ? two[i] : "");
    importers::Settings settings;
    for (const std::uint32_t track : {0u, 1u}) {
        settings.track = track;
        const auto chosen = load("a.ogg", both, Kind::Sound, settings);
        check(chosen.value && chosen.losses.empty(), "track " + std::to_string(track) + ": " + chosen.error.message);
        same(std::get<content::SoundAsset>(*chosen.value), 0, 0, (track ? noisy : low).wave, "track " + std::to_string(track));
    }
    settings.track = 2;
    const auto third = load("a.ogg", both, Kind::Sound, settings);
    check(!third.value && third.error.code == ErrorCode::OutOfRange && third.error.message.find("has 2 sound(s)") != std::string::npos, "a track that does not exist");
    settings.track = 1;
    check(load("a.flac", read(fixtures / "spark.flac"), Kind::Sound, settings).error.code == ErrorCode::OutOfRange, "a track of another format");

    // 8 kHz mono, then 48 kHz with six channels: both get what the second one has, and lose nothing.
    const std::string six = read(fixtures / "surround.ogg");
    const auto wide = good<content::SoundAsset>("a.ogg", six, Kind::Sound);
    const auto joined = load("a.ogg", low.bytes + six, Kind::Sound);
    check(joined.value && joined.losses.empty(), "joined sounds that differ: " + joined.error.message);
    const auto& sound = std::get<content::SoundAsset>(*joined.value);
    const std::size_t first = low.wave.size() * 6;
    check(sound.sampleRate == 48000 && sound.channels == 6 && sound.frames == first + wide.frames, "the format of joined sounds");
    check(std::equal(wide.samples.begin(), wide.samples.end(), sound.samples.begin() + std::ptrdiff_t(first * 6)), "the part that had the format already");
    for (std::size_t i = 0; i < first; ++i) {
        const auto& at = low.wave;
        const std::size_t n = i / 6;
        const double part = double(i % 6) / 6, wanted = at[n] + ((n + 1 < at.size() ? at[n + 1] : 0) - at[n]) * part;  // It changes slowly.
        const bool edge = n < 40 || n + 40 > at.size();  // Where silence begins at once, any filter rings.
        for (std::size_t c = 0; c < 6; ++c) {
            const float heard = sound.samples[i * 6 + c];
            check(std::abs(heard - (c == 2 ? wanted : 0)) < (i % 6 == 0 ? .002 : edge ? 1 : .06), "sample " + std::to_string(i) + " of channel " + std::to_string(c) + " is " + std::to_string(heard) + " instead of " + std::to_string(wanted));
        }
    }
    const auto stereo = load("a.ogg", low.bytes + read(fixtures / "spark.ogg"), Kind::Sound);
    check(stereo.value.has_value(), "mono before " + stereo.error.message);
}

// A sound with 2.5 GiB of something else between its pages, too large for the usual run.
void huge() {
    const auto file = written(6, 7, 8000, noise(6, 3));
    const auto pages = pagesOf(file.bytes);
    std::string picture = std::string("OggS\0\0", 6) + std::string(8, '\xFF') + std::string("\x09\0\0\0", 4) + std::string(8, '\0') + '\xFF' + std::string(255, '\xFF') + std::string(255 * 255, 'x');
    std::string start = picture.substr(0, 26) + "\1\4film";
    start[5] = 2;
    sealPages(start);
    std::string all = pages[0] + start;
    all.reserve(std::size_t(2700) << 20);
    std::uint32_t at = 1;
    const auto more = [&](std::size_t until) {
        for (; all.size() < until; ++at) number(picture, 18, at), sealPages(picture), all += picture;
    };
    all += pages[1] + pages[2] + pages[3];
    more(std::size_t(2560) << 20);
    for (std::size_t i = 4; i < pages.size(); ++i) all += pages[i];
    picture[5] = 4, more(all.size() + 1);
    const auto sound = load("a.ogg", all, Kind::Sound);
    check(sound.value && sound.losses.size() == 1, "a file of " + std::to_string(all.size()) + " bytes: " + sound.error.message);
    same(std::get<content::SoundAsset>(*sound.value), 0, 0, file.wave, "a file of " + std::to_string(all.size()) + " bytes");
    std::cout << "read " << all.size() << " bytes of Ogg\n";
}
}

int main(int argc, char** argv) try {
    check(argc == 2 || argc == 3, "usage: SoundFormatTests <fixtures> [rounds of random damage, or huge]");
    if (argc == 3 && std::string_view(argv[2]) == "huge") return huge(), 0;
    surround(argv[1]);
    oggPages(argv[1]);
    smallBlocks();
    tracks(argv[1]);
    brokenVorbis(argv[1], argc == 3 ? std::stoi(argv[2]) : 500);
    std::cout << "SoundFormatTests: all passed\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr << "SoundFormatTests: " << e.what() << "\n";
    return 1;
}
