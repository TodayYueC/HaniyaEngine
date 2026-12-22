// Every image, sound and font format: a good file, one cut short, and one with the wrong extension.
#include <haniya/import/Import.hpp>
#include <haniya/render/Half.hpp>
#define STB_IMAGE_WRITE_IMPLEMENTATION
#define STB_IMAGE_WRITE_STATIC
#define _CRT_SECURE_NO_WARNINGS
#if defined(__GNUC__)
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#endif
#include <stb_image_write.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>

namespace {
using namespace haniya;
using assets::Kind;
using base::ErrorCode;

void check(bool ok, const std::string& what) {
    if (!ok) throw std::runtime_error(what);
}
const assets::Importers table = importers::standard();

struct Loaded {
    std::optional<content::Value> value;
    base::Error error{};
    std::vector<content::Loss> losses;
};
Loaded load(const std::string& path, std::string_view bytes, Kind kind, const importers::Settings& settings = {}) {
    Loaded out;
    const auto none = [](std::string_view name) -> base::Result<std::string_view> {
        return base::Error{ErrorCode::MissingInput, std::string(name), "no such file"};
    };
    auto result = importers::load(table, {path, bytes, none, &table}, kind, settings, out.losses);
    if (auto* error = std::get_if<base::Error>(&result)) out.error = *error;
    else out.value = std::get<content::Value>(std::move(result));
    return out;
}
template<class T> T good(const std::string& path, std::string_view bytes, Kind kind, const importers::Settings& settings = {}) {
    auto out = load(path, bytes, kind, settings);
    check(out.value.has_value(), path + ": " + out.error.path + ": " + out.error.message);
    return std::get<T>(std::move(*out.value));
}
void bad(const std::string& path, std::string_view bytes, Kind kind, ErrorCode code, const std::string& says = {}) {
    const auto out = load(path, bytes, kind);
    check(!out.value, path + " should not load");
    check(out.error.code == code, path + ": unexpected " + std::string(base::codeName(out.error.code)) + ": " + out.error.message);
    check(out.error.path.starts_with(path), path + " is not named in " + out.error.path);
    check(out.error.message.find(says) != std::string::npos, path + ": \"" + out.error.message + "\" lacks \"" + says + "\"");
}
void append(void* to, void* data, int size) { static_cast<std::string*>(to)->append(static_cast<char*>(data), std::size_t(size)); }

constexpr int W = 24, H = 20;
// Four flat quarters, so that JPEG keeps them: red, green, blue, white from the top left.
std::vector<unsigned char> quarters() {
    std::vector<unsigned char> out;
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            const int q = (y >= H / 2) * 2 + (x >= W / 2);
            for (const int c : {q == 0 || q == 3, q == 1 || q == 3, q == 2 || q == 3}) out.push_back(static_cast<unsigned char>(c * 255));
        }
    return out;
}
std::string gif(bool second) {
    // 4 colours, and codes that never grow because the table is cleared before every pixel.
    std::string out("GIF89a", 6);
    const auto byte = [&](int v) { out += char(v); };
    const auto word = [&](int v) { byte(v & 255); byte(v >> 8); };
    word(W); word(H); byte(0x81); byte(0); byte(0);
    for (const int c : {0xff0000, 0x00ff00, 0x0000ff, 0xffffff}) { byte(c >> 16); byte(c >> 8 & 255); byte(c & 255); }
    for (int frame = 0; frame <= int(second); ++frame) {
        byte(0x2C); word(0); word(0); word(W); word(H); byte(0); byte(2);
        std::string bits;
        unsigned pending = 0, count = 0;
        const auto code = [&](unsigned v) {
            pending |= v << count;
            for (count += 3; count >= 8; count -= 8, pending >>= 8) bits += char(pending & 255);
        };
        for (int y = 0; y < H; ++y)
            for (int x = 0; x < W; ++x) { code(4); code(unsigned((y >= H / 2) * 2 + (x >= W / 2))); }
        code(5);
        if (count) bits += char(pending);
        for (std::size_t at = 0; at < bits.size(); at += 255) {
            const auto part = bits.substr(at, 255);
            byte(int(part.size()));
            out += part;
        }
        byte(0);
    }
    byte(0x3B);
    return out;
}
std::string big32(std::uint32_t v) { return {char(v >> 24), char(v >> 16), char(v >> 8), char(v)}; }
// RGB with 16 bits, stored without compression.
std::string deepPng(int w, int h, const std::vector<std::uint16_t>& rgb) {
    std::string raw;
    for (int y = 0; y < h; ++y) {
        raw += '\0';
        for (int i = 0; i < w * 3; ++i) {
            const auto v = rgb[std::size_t(y * w * 3 + i)];
            raw += {char(v >> 8), char(v)};
        }
    }
    std::string data("\x78\x01\x01", 3);
    data += {char(raw.size()), char(raw.size() >> 8), char(~raw.size()), char(~raw.size() >> 8)};
    data += raw + big32(0);
    const auto chunk = [](const std::string& type, const std::string& body) { return big32(std::uint32_t(body.size())) + type + body + big32(0); };
    return "\x89PNG\r\n\x1a\n" + chunk("IHDR", big32(std::uint32_t(w)) + big32(std::uint32_t(h)) + std::string("\x10\2\0\0\0", 5)) + chunk("IDAT", data) + chunk("IEND", "");
}

std::map<std::string, std::string> pictures() {
    const auto pixels = quarters();
    std::map<std::string, std::string> files;
    stbi_write_png_to_func(append, &files["png"], W, H, 3, pixels.data(), W * 3);
    stbi_write_jpg_to_func(append, &files["jpg"], W, H, 3, pixels.data(), 95);
    stbi_write_bmp_to_func(append, &files["bmp"], W, H, 3, pixels.data());
    stbi_write_tga_to_func(append, &files["tga"], W, H, 3, pixels.data());
    files["gif"] = gif(false);
    std::vector<float> light(pixels.size());
    for (std::size_t i = 0; i < light.size(); ++i) light[i] = pixels[i] ? 6.5f : .25f;
    stbi_write_hdr_to_func(append, &files["hdr"], W, H, 3, light.data());
    return files;
}

void images() {
    const auto files = pictures();
    for (const auto& [ext, bytes] : files) {
        const auto image = good<content::ImageAsset>("Art/wall." + ext, bytes, Kind::Image);
        const auto& t = image.texture;
        check(t.width == W && t.height == H, ext + " size");
        for (int q = 0; q < 4; ++q) {
            const std::size_t at = std::size_t(((q >> 1) * H / 2 + 4) * W + (q & 1) * W / 2 + 4) * 4;
            for (int c = 0; c < 3; ++c) {
                const bool on = q == c || q == 3;
                if (ext == "hdr") {
                    std::uint16_t half;
                    std::memcpy(&half, &t.pixels[(at + std::size_t(c)) * 2], 2);
                    check(t.format == render::PixelFormat::RGBA16F && std::abs(render::fromHalf(half) - (on ? 6.5f : .25f)) < .05f, "hdr keeps values above 1");
                } else {
                    check(t.format == render::PixelFormat::RGBA8 && std::abs(int(t.pixels[at + std::size_t(c)]) - (on ? 255 : 0)) < 12,
                          ext + " pixels");
                }
            }
        }
        bad("Art/cut." + ext, std::string_view(bytes).substr(0, bytes.size() / 2), Kind::Image, ErrorCode::Corrupt);
        // The content decides, even for TGA, whose header only makes sense when it is one.
        const std::string name = ext == "jpg" ? "jpeg" : ext;
        bad(ext == "png" ? "Art/wall.jpg" : "Art/wall.png", bytes, Kind::Image, ErrorCode::InvalidValue, "the content is " + name);
        check(good<content::ImageAsset>("Art/wall", bytes, Kind::Image) == image, ext + " without an extension");
    }
    bad("Art/wall.png", "this is text", Kind::Image, ErrorCode::Corrupt);
    bad("Art/wall.webp", "RIFF....WEBPVP8 ", Kind::Image, ErrorCode::Unsupported, ".png");
    check(load("a.gif", gif(true), Kind::Image).losses.at(0).what.find("first of 2") != std::string::npos, "later GIF frames are reported");

    const std::vector<std::uint16_t> steps{0, 1, 2, 30000, 30001, 65535};
    importers::Settings data;
    data.usage = content::Usage::Data;
    const auto height = good<content::ImageAsset>("height.png", deepPng(2, 1, steps), Kind::Image, data);
    check(height.texture.format == render::PixelFormat::RGBA32F && height.bitDepth == 16, "16-bit data becomes 32-bit float");
    for (const auto& [value, slot] : {std::pair{0, 0}, {1, 1}, {2, 2}, {3, 4}, {4, 5}, {5, 6}}) {
        float v;
        std::memcpy(&v, &height.texture.pixels[std::size_t(slot) * 4], 4);
        check(std::lround(v * 65535.f) == steps[std::size_t(value)], "all 16 bits survive");
    }
    check(good<content::ImageAsset>("sky.png", deepPng(2, 1, steps), Kind::Image).texture.format == render::PixelFormat::RGBA16F, "16-bit colour is not cut to 8");
}

constexpr int side = 8192;
std::string ground() {
    std::string bytes;
    std::vector<unsigned char> gray(std::size_t(side) * side);
    for (int y = 0; y < side; ++y) std::memset(&gray[std::size_t(y) * side], y >> 5, side);
    stbi_write_jpg_to_func(append, &bytes, side, side, 1, gray.data(), 90);
    return bytes;
}

// 8192 x 8192 was refused before: the limit was 16,777,216 pixels.
void large() {
    const auto bytes = ground();
    const auto image = good<content::ImageAsset>("Art/ground.jpg", bytes, Kind::Image);
    check(image.texture.width == side && image.texture.pixels.size() == std::size_t(side) * side * 4, "8K size");
    check(std::abs(int(image.texture.pixels[(std::size_t(side) * 8000 + 5) * 4]) - 250) < 4, "8K pixels");
    importers::Settings small;
    small.limit.bytes = 64 << 20;
    const auto refused = load("Art/ground.jpg", bytes, Kind::Image, small);
    check(!refused.value && refused.error.code == ErrorCode::OutOfRange && refused.error.message.find("limits.resourceMemoryMiB") != std::string::npos &&
          refused.error.message.find("256") != std::string::npos && refused.error.message.find("64") != std::string::npos,
          "the budget error names the need, the value and the setting: " + refused.error.message);
}

std::string read(const std::filesystem::path& file) {
    std::ifstream in(file, std::ios::binary);
    check(bool(in), "cannot read " + file.string());
    return {std::istreambuf_iterator<char>(in), {}};
}

void sounds(const std::filesystem::path& fixtures, const std::filesystem::path& samples) {
    std::map<std::string, std::string> files{{"wav", read(samples / "Sounds/spark.wav")}};
    for (const char* ext : {"mp3", "ogg", "flac"}) files[ext] = read(fixtures / (std::string("spark.") + ext));
    for (const auto& [ext, bytes] : files) {
        const auto sound = good<content::SoundAsset>("Sounds/spark." + ext, bytes, Kind::Sound);
        check(sound.sampleRate >= 8000 && sound.frames > 100 && sound.samples.size() == sound.frames * sound.channels, ext + " samples");
        float peak = 0;
        for (const float v : sound.samples) peak = std::max(peak, std::abs(v));
        check(peak > .01f && peak < 1.5f, ext + " is audible");
        bad("Sounds/cut." + ext, std::string_view(bytes).substr(0, bytes.size() * 2 / 3), Kind::Sound, ErrorCode::Corrupt);
        bad(ext == "wav" ? "a.ogg" : "a.wav", bytes, Kind::Sound, ErrorCode::InvalidValue, "the content is " + ext);
        check(good<content::SoundAsset>("a", bytes, Kind::Sound) == sound, ext + " without an extension");
        bad("Sounds/spark." + ext, "nothing to hear", Kind::Sound, ErrorCode::Corrupt);
    }
    bad("Art/spark.png", files["ogg"], Kind::Image, ErrorCode::InvalidValue, "is a sound (ogg)");
    // Coupled channels: tones of five strengths, and one for the bass, which the encoder changes.
    const auto six = good<content::SoundAsset>("Sounds/surround.ogg", read(fixtures / "surround.ogg"), Kind::Sound);
    check(six.channels == 6 && six.frames == 4800, "5.1 Ogg Vorbis");
    std::array<double, 6> strength{};
    for (std::size_t at = 1200; at < 3600; ++at)
        for (std::size_t c = 0; c < 6; ++c) strength[c] += std::pow(six.samples[at * 6 + c], 2) / 1200;
    for (const double tone : {.1, .2, .3, .5, .6})
        check(std::any_of(strength.begin(), strength.end(), [&](double s) { return std::abs(std::sqrt(s) - tone) < .01; }),
              "5.1 Ogg Vorbis lost the tone of strength " + std::to_string(tone));
    content::SoundAsset wide;
    wide.sampleRate = 48000;
    wide.channels = 6;
    wide.frames = 1;
    wide.samples = {.1f, .2f, .3f, 1.f, .4f, .5f};
    const auto two = importers::stereo(wide);
    const float share = std::sqrt(.5f);
    check(two.size() == 2 && std::abs(two[0] - (.1f + .7f * share)) < 1e-5f && std::abs(two[1] - (.2f + .8f * share)) < 1e-5f, "5.1 folds to stereo");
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

    std::string small = ogg;
    small[small.find("\x01" "vorbis") + 28] = '\x66';
    sealPages(small);
    bad(name, small, Kind::Sound, ErrorCode::Unsupported, "blocks of fewer than 256 samples");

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

// The smallest file with the tables a font needs; `at` shifts its offsets inside a collection.
std::string font(bool cff, std::uint32_t at = 0) {
    std::string out(cff ? std::string("OTTO") : std::string("\0\1\0\0", 4));
    out += std::string("\0\3\0\0\0\0\0\0", 8);
    std::uint32_t offset = at + 12 + 3 * 16;
    for (const std::string tag : {cff ? "CFF " : "glyf", "cmap", "head"}) {
        out += tag + big32(0) + big32(offset) + big32(4);
        offset += 4;
    }
    return out + std::string(12, '\1');
}
void fonts() {
    const std::uint32_t one = std::uint32_t(font(false).size());
    const std::string head = "ttcf" + std::string("\0\1\0\0", 4) + big32(2) + big32(20) + big32(20 + one);
    const std::map<std::string, std::string> files{{"ttf", font(false)}, {"otf", font(true)},
        {"ttc", head + font(false, 20) + font(false, 20 + one)}, {"otc", head + font(true, 20) + font(true, 20 + one)}};
    for (const auto& [ext, bytes] : files) {
        importers::Settings last;
        last.face = ext.back() == 'c' ? 1 : 0;
        const auto face = good<content::FontAsset>("Fonts/a." + ext, bytes, Kind::Font, last);
        check(face.sourceFormat == ext && face.face == last.face && face.faces == last.face + 1, ext);
        bad("Fonts/cut." + ext, std::string_view(bytes).substr(0, bytes.size() - 6), Kind::Font, ErrorCode::Corrupt);
        bad("Fonts/a.png", bytes, Kind::Font, ErrorCode::InvalidValue, "the content is font");
        check(good<content::FontAsset>("Fonts/a", bytes, Kind::Font).sourceFormat == ext, ext + " without an extension");
        last.face = 7;
        check(load("Fonts/a." + ext, bytes, Kind::Font, last).error.code == ErrorCode::OutOfRange, "a face that does not exist");
    }
}
}

int main(int argc, char** argv) try {
    // --write <folder>: the pictures as files, for the tests that render them.
    if (argc == 3 && std::string_view(argv[1]) == "--write") {
        auto files = pictures();
        files["8k.jpg"] = ground();
        for (const auto& [ext, bytes] : files)
            std::ofstream(std::filesystem::path(argv[2]) / ("wall." + ext), std::ios::binary) << bytes;
        return 0;
    }
    check(argc == 3 || argc == 4, "usage: FormatTests <fixtures> <samples> [rounds of random damage]");
    images();
    large();
    sounds(argv[1], argv[2]);
    brokenVorbis(argv[1], argc == 4 ? std::stoi(argv[3]) : 500);
    fonts();
    std::cout << "FormatTests: all passed\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr << "FormatTests: " << e.what() << "\n";
    return 1;
}
