// Every image, sound and font format: a good file, one cut short, and one with the wrong extension.
#include "MemoryFiles.hpp"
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
#include <iostream>

namespace {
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
struct GifFrame {
    int x, y, width, height;
    int disposal, clear, centiseconds;  // What becomes of it, and which colour is transparent; without them as in GIF87a.
    std::vector<unsigned> colors;       // 0 to 3.
};
std::string gif(int width, int height, const std::vector<GifFrame>& frames) {
    // 4 colours, and codes that never grow because the table is cleared before every pixel.
    std::string out("GIF89a", 6);
    const auto byte = [&](int v) { out += char(v); };
    const auto word = [&](int v) { byte(v & 255); byte(v >> 8); };
    word(width); word(height); byte(0x81); byte(0); byte(0);
    for (const int c : {0xff0000, 0x00ff00, 0x0000ff, 0xffffff}) { byte(c >> 16); byte(c >> 8 & 255); byte(c & 255); }
    for (const auto& frame : frames) {
        if (frame.disposal || frame.clear >= 0 || frame.centiseconds) {
            byte(0x21); byte(0xF9); byte(4); byte(frame.disposal << 2 | (frame.clear >= 0)); word(frame.centiseconds); byte(std::max(frame.clear, 0)); byte(0);
        }
        byte(0x2C); word(frame.x); word(frame.y); word(frame.width); word(frame.height); byte(0); byte(2);
        std::string bits;
        unsigned pending = 0, count = 0;
        const auto code = [&](unsigned v) {
            pending |= v << count;
            for (count += 3; count >= 8; count -= 8, pending >>= 8) bits += char(pending & 255);
        };
        for (const auto color : frame.colors) code(4), code(color);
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
std::string gif(bool second) {
    std::vector<unsigned> colors;
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) colors.push_back(unsigned((y >= H / 2) * 2 + (x >= W / 2)));
    return gif(W, H, std::vector<GifFrame>(second ? 2 : 1, {0, 0, W, H, 0, -1, 0, colors}));
}
std::string big32(std::uint32_t v) { return {char(v >> 24), char(v >> 16), char(v >> 8), char(v)}; }
std::uint32_t crc(std::string_view bytes) {
    static const auto sums = [] {
        std::array<std::uint32_t, 256> out{};
        for (std::uint32_t i = 0; i < 256; ++i) {
            out[i] = i;
            for (int bit = 0; bit < 8; ++bit) out[i] = out[i] >> 1 ^ (out[i] & 1 ? 0xEDB88320u : 0u);
        }
        return out;
    }();
    std::uint32_t sum = ~0u;
    for (const char c : bytes) sum = sum >> 8 ^ sums[(sum ^ std::uint8_t(c)) & 255];
    return ~sum;
}
// The lines of a picture, each behind a byte that says how it is filtered, stored without compression.
std::string png(int w, int h, int depth, int type, std::string_view raw) {
    std::uint32_t a = 1, b = 0;
    for (std::size_t at = 0; at < raw.size();) {
        for (const auto end = std::min(raw.size(), at + 5000); at < end; ++at) a += std::uint8_t(raw[at]), b += a;
        a %= 65521, b %= 65521;
    }
    const auto chunk = [](const std::string& type, std::string body) {
        body.insert(0, type);
        return big32(std::uint32_t(body.size() - 4)) + body + big32(crc(body));
    };
    std::string out = "\x89PNG\r\n\x1a\n" + chunk("IHDR", big32(std::uint32_t(w)) + big32(std::uint32_t(h)) + char(depth) + char(type) + std::string(3, '\0'));
    for (std::size_t at = 0; at < raw.size();) {
        std::string data = at ? "" : "\x78\x01";
        for (int i = 0; i < 1000 && at < raw.size(); ++i) {
            const auto part = raw.substr(at, 65535);
            at += part.size();
            data += at == raw.size() ? '\1' : '\0';
            data += {char(part.size()), char(part.size() >> 8), char(~part.size()), char(~part.size() >> 8)};
            data += part;
        }
        if (at == raw.size()) data += big32(b << 16 | a);
        out += chunk("IDAT", std::move(data));
    }
    return out + chunk("IEND", "");
}
// RGB with 16 bits.
std::string deepPng(int w, int h, const std::vector<std::uint16_t>& rgb) {
    std::string raw;
    for (int y = 0; y < h; ++y) {
        raw += '\0';
        for (int i = 0; i < w * 3; ++i) {
            const auto v = rgb[std::size_t(y * w * 3 + i)];
            raw += {char(v >> 8), char(v)};
        }
    }
    return png(w, h, 16, 2, raw);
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
    bad("Art/wall.webp", "RIFF....WEBPVP8 ", Kind::Image, ErrorCode::Corrupt, "webp");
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
    auto damaged = deepPng(2, 1, steps);
    damaged[damaged.find("IDAT") + 14] ^= 1;
    bad("height.png", damaged, Kind::Image, ErrorCode::Corrupt, "bad checksum");
}

// Frames that cover a part, let the last one through, and go away again.
void animated() {
    const auto bytes = gif(3, 1, {{0, 0, 3, 1, 1, -1, 4, {0, 1, 2}}, {1, 0, 2, 1, 2, 3, 20, {3, 0}}, {0, 0, 1, 1, 3, -1, 0, {2}}, {2, 0, 1, 1, 0, -1, 1, {1}}});
    importers::Settings settings;
    settings.frames = importers::Frames::Array;
    const auto image = good<content::ImageAsset>("a.gif", bytes, Kind::Image, settings);
    check(image.texture.layers == 4 && image.frameSeconds == std::vector{.04f, .2f, .1f, .1f}, "how long the frames show");
    std::string seen;
    for (std::size_t i = 0; i < image.texture.pixels.size(); i += 4) {
        const auto* p = &image.texture.pixels[i];
        seen += !p[3] ? '.' : p[0] ? 'r' : p[1] ? 'g' : 'b';
    }
    check(seen == "rgb" "rgr" "b.." "r.g", "the frames of a GIF: " + seen);
    bad("a.gif", std::string_view(bytes).substr(0, bytes.size() - 6), Kind::Image, ErrorCode::Corrupt, "before its frames do");
}

// All ways to store the lines, and the oldest way to repeat a colour.
void radiance() {
    const auto file = [](const std::string& size, const std::vector<int>& colors) {
        std::string out = "#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n" + size + "\n";
        for (const int c : colors) out += c < 0 ? std::string("\1\1\1", 3) + char(-c) : std::string{char(c), char(0), char(0), '\x88'};
        return out;
    };
    const auto shown = [](const content::ImageAsset& image) {
        std::string out = std::to_string(image.texture.width) + ":";
        for (std::size_t i = 0; i < image.texture.pixels.size(); i += 8) {
            std::uint16_t half;
            std::memcpy(&half, &image.texture.pixels[i], 2);
            out += std::to_string(std::lround(render::fromHalf(half)));
        }
        return out;
    };
    // Two lines of three, seen as 123 above 456.
    const std::map<std::string, std::vector<int>> ways{{"-Y 2 +X 3", {1, 2, 3, 4, 5, 6}}, {"-Y 2 -X 3", {3, 2, 1, 6, 5, 4}}, {"+Y 2 +X 3", {4, 5, 6, 1, 2, 3}}, {"+Y 2 -X 3", {6, 5, 4, 3, 2, 1}},
        {"+X 3 -Y 2", {1, 4, 2, 5, 3, 6}}, {"+X 3 +Y 2", {4, 1, 5, 2, 6, 3}}, {"-X 3 -Y 2", {3, 6, 2, 5, 1, 4}}, {"-X 3 +Y 2", {6, 3, 5, 2, 4, 1}}};
    for (const auto& [size, colors] : ways) {
        const auto seen = shown(good<content::ImageAsset>("a.hdr", file(size, colors), Kind::Image));
        check(seen == "3:123456", size + " shows " + seen);
    }
    check(shown(good<content::ImageAsset>("a.hdr", file("-Y 1 +X 7", {4, -3, 9, 8, 8}), Kind::Image)) == "7:4444988", "a repeated colour");
    bad("a.hdr", file("-Y 1 +X 3", {4, -3}), Kind::Image, ErrorCode::Corrupt, "too long");
    bad("a.hdr", file("-Y 2 +X 3", {4, 5, 6, 7}), Kind::Image, ErrorCode::Corrupt, "ends before");
}

// Pictures of more than 2 GiB, too large for the usual run.
void huge() {
    constexpr int w = 32768, h = 16400;
    const auto shade = [](int x, int y) { return std::uint8_t((x >> 7) + (y >> 7)); };
    const auto look = [&](const std::string& name, const std::string& bytes, int off) {
        const auto image = good<content::ImageAsset>(name, bytes, Kind::Image);
        check(image.texture.width == w && image.texture.height == h && image.texture.pixels.size() > std::size_t(INT32_MAX), name);
        for (const int y : {0, 5000, h - 1})
            for (const int x : {0, 20000, w - 1})
                check(std::abs(int(image.texture.pixels[(std::size_t(y) * w + std::size_t(x)) * 4 + 1]) - shade(x, y)) <= off, name + " at " + std::to_string(x) + ", " + std::to_string(y));
        std::cout << name << ": " << bytes.size() << " bytes, " << image.texture.pixels.size() << " decoded\n";
    };
    std::vector<unsigned char> gray(std::size_t(w) * h);
    std::string raw;
    raw.reserve(gray.size() + h);
    for (int y = 0; y < h; ++y) {
        raw += '\0';
        for (int x = 0; x < w; ++x) raw += char(gray[std::size_t(y) * w + std::size_t(x)] = shade(x, y));
    }
    look("huge.png", png(w, h, 8, 0, raw), 0);
    raw = {};
    std::string bytes;
    stbi_write_jpg_to_func(append, &bytes, w, h, 1, gray.data(), 90);
    look("huge.jpg", bytes, 3);
    bytes = std::string("\0\0\2\0\0\0\0\0\0\0\0\0", 12);  // 32 bits, from the bottom left.
    for (const int v : {w, h}) bytes += {char(v), char(v >> 8)};
    bytes += {char(32), char(8)};
    bytes.reserve(gray.size() * 4 + 18);
    for (int y = h; y-- > 0;)
        for (int x = 0; x < w; ++x) bytes.append(3, char(gray[std::size_t(y) * w + std::size_t(x)])), bytes += '\xFF';
    look("huge.tga", bytes, 0);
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
    if (argc == 2 && std::string_view(argv[1]) == "huge") return huge(), 0;
    check(argc == 3, "usage: FormatTests <fixtures> <samples>");
    images();
    animated();
    radiance();
    large();
    sounds(argv[1], argv[2]);
    fonts();
    std::cout << "FormatTests: all passed\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr << "FormatTests: " << e.what() << "\n";
    return 1;
}
