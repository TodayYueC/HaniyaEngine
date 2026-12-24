// Radiance HDR: colours with a shared exponent, in lines that are run-length coded in one of two ways or not at all.
#include "ImageParts.hpp"
#include <array>
#include <charconv>
#include <cmath>
#include <cstring>

namespace haniya::importers {
void readHdr(ImageAsset& image, std::string_view bytes, const Settings& settings) {
    std::size_t at = 0;
    const auto line = [&] {
        const auto end = bytes.find('\n', at);
        require(end != bytes.npos, "header", "the file ends inside its header");
        const auto text = bytes.substr(at, end - at);
        at = end + 1;
        return text.ends_with('\r') ? text.substr(0, text.size() - 1) : text;
    };
    require(line().starts_with("#?"), "header", "invalid image header: not a Radiance picture");
    for (auto text = line(); !text.empty(); text = line())
        if (text.starts_with("FORMAT=") && text != "FORMAT=32-bit_rle_rgbe")
            fail(ErrorCode::Unsupported, "header", "only RGBE colours are read, not \"" + std::string(text.substr(7)) + "\"");

    // Two axes with the direction in which they are stored, the slower one first, such as "-Y 512 +X 1024".
    const auto size = line();
    std::array<char, 2> sign{}, axis{};
    std::array<std::uint32_t, 2> count{};
    const char *from = size.data(), *const end = from + size.size();
    for (int i = 0; i < 2; ++i) {
        while (from < end && *from == ' ') ++from;
        require(end - from > 3, "header", "invalid image header: no size");
        sign[i] = *from++, axis[i] = *from++;
        while (from < end && *from == ' ') ++from;
        const auto read = std::from_chars(from, end, count[i]);
        require(read.ec == std::errc{} && count[i] && (sign[i] == '-' || sign[i] == '+') && (axis[i] == 'X' || axis[i] == 'Y'), "header", "invalid image header: no size");
        from = read.ptr;
    }
    require(axis[0] != axis[1], "header", "invalid image header: no size");
    const std::size_t rows = count[0], width = count[1];
    sized(image, settings, double(width), double(rows), 16);
    image.bitDepth = 32, image.sourceChannels = 3, image.sourceFormat = "rgbe32";

    std::vector<float> values(rows * width * 4);
    std::vector<std::uint8_t> row(width * 4);
    std::array<float, 256> scale{};
    for (int e = 1; e < 256; ++e) scale[std::size_t(e)] = std::ldexp(1.f, e - 136);
    const auto need = [&](std::size_t n) { require(n <= bytes.size() - at, "pixels", "the file ends before the image does"); };
    const auto byte = [&](std::size_t i) { return static_cast<unsigned char>(bytes[at + i]); };
    for (std::size_t y = 0; y < rows; ++y) {
        need(4);
        if (width >= 8 && width < 32768 && byte(0) == 2 && byte(1) == 2 && byte(2) < 128) {  // One channel after the other.
            require((std::size_t(byte(2)) << 8 | byte(3)) == width, "pixels", "a line of the image has another width");
            at += 4;
            for (std::size_t c = 0; c < 4; ++c)
                for (std::size_t x = 0; x < width;) {
                    need(1);
                    const std::size_t code = byte(0), n = code > 128 ? code - 128 : code;
                    ++at;
                    require(n && n <= width - x, "pixels", "a line of the image is too long");
                    need(code > 128 ? 1 : n);
                    for (std::size_t i = 0; i < n; ++i) row[(x + i) * 4 + c] = byte(code > 128 ? 0 : i);
                    at += code > 128 ? 1 : n, x += n;
                }
        } else {
            int shift = 0;
            for (std::size_t x = 0; x < width; at += 4) {
                need(4);
                if (byte(0) == 1 && byte(1) == 1 && byte(2) == 1) {  // As in the oldest files: the last colour again.
                    const std::size_t n = shift < 24 ? std::size_t(byte(3)) << shift : 0;
                    require(x && n <= width - x, "pixels", "a line of the image is too long");
                    for (std::size_t i = 0; i < n; ++i) std::memcpy(&row[(x + i) * 4], &row[(x - 1) * 4], 4);
                    x += n, shift += 8;
                } else std::memcpy(&row[x++ * 4], bytes.data() + at, 4), shift = 0;
            }
        }
        auto* to = &values[y * width * 4];
        for (std::size_t x = 0; x < width; ++x, to += 4) {
            const float unit = scale[row[x * 4 + 3]];
            for (std::size_t c = 0; c < 3; ++c) to[c] = float(row[x * 4 + c]) * unit;
            to[3] = 1;
        }
    }
    storeFloat(image, std::move(values), false);
    const bool down = sign[0] == '-', right = sign[1] == '+';
    if (axis[0] == 'Y') turn(image.texture, down ? (right ? 1 : 2) : (right ? 4 : 3));
    else turn(image.texture, down ? (right ? 7 : 6) : (right ? 8 : 5));  // The second axis is Y, and its + is upwards.
}
}
