#pragma once
#include <optional>
#include <string_view>

namespace haniya::base {
// Decodes one UTF-8 code point at `at`, advancing it; nullopt on malformed input.
[[nodiscard]] inline std::optional<char32_t> decodeUtf8(std::string_view s, std::size_t& at) {
    const auto byte = [&](std::size_t i) { return static_cast<unsigned char>(s[i]); };
    const unsigned char lead = byte(at);
    std::size_t length = lead < 0x80 ? 1 : (lead >> 5) == 6 ? 2 : (lead >> 4) == 14 ? 3 : (lead >> 3) == 30 ? 4 : 0;
    if (length == 0 || at + length > s.size())
        return std::nullopt;
    char32_t c = length == 1 ? lead : lead & (0x7f >> length);
    for (std::size_t i = 1; i < length; ++i) {
        if ((byte(at + i) >> 6) != 2)
            return std::nullopt;
        c = (c << 6) | (byte(at + i) & 0x3f);
    }
    static constexpr char32_t least[5] = {0, 0, 0x80, 0x800, 0x10000};
    if (c < least[length] || c > 0x10ffff || (c >= 0xd800 && c <= 0xdfff))
        return std::nullopt;
    at += length;
    return c;
}
}
