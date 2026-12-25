#include "Ogg.hpp"
#include <cstdlib>
#include <algorithm>

namespace audio {
namespace {
unsigned u8(std::string_view b, std::size_t i) { return static_cast<unsigned char>(b[i]); }
template<class T> T number(std::string_view b, std::size_t at) {
    T out = 0;
    for (std::size_t i = sizeof(T); i-- > 0;) out = T(out << 8 | T(u8(b, at + i)));
    return out;
}
[[noreturn]] void broken(const std::string& why) { wrong("the Ogg file is damaged: " + why, HANIYA_EXT_CORRUPT); }
}

Ogg::Ogg(std::string_view bytes) : bytes_(bytes) {
    std::uint32_t serial = 0;
    for (std::size_t at = 0; at < bytes.size();) {
        if (bytes.substr(at, 4) != "OggS") break;  // A tag behind the end.
        if (bytes.size() - at < 27 || bytes.size() - at < 27u + u8(bytes, at + 26)) broken("it ends inside a page");
        const std::size_t segments = u8(bytes, at + 26);
        std::size_t size = 27 + segments;
        for (std::size_t i = 0; i < segments; ++i) size += u8(bytes, at + 27 + i);
        if (size > bytes.size() - at) broken("it ends inside a page");
        const auto own = number<std::uint32_t>(bytes, at + 14);
        if (u8(bytes, at + 5) & 2) {
            if (!pages_.empty()) wrong("the Ogg file holds several sounds; play it with asset.sound, or export the one to play", HANIYA_EXT_UNSUPPORTED);
            serial = own;
        }
        if (own == serial) pages_.push_back({at, std::int64_t(number<std::uint64_t>(bytes, at + 6))});
        at += size;
    }
    if (pages_.empty()) broken("it has no pages");
}

bool Ogg::next(Packet& out) {
    joined_.clear();
    for (bool begun = false; page_ < pages_.size(); ++page_, segment_ = 0) {
        const auto page = bytes_.substr(pages_[page_].at);
        const std::uint32_t segments = u8(page, 26);
        if (!segment_) {
            body_ = 27 + segments;
            if (!begun && u8(page, 5) & 1)  // The rest of a packet that began before the page where reading was entered.
                while (segment_ < segments) {
                    const auto size = u8(page, 27 + segment_++);
                    body_ += size;
                    if (size < 255) break;
                }
        }
        const std::size_t from = body_;
        bool ends = false;
        while (segment_ < segments && !ends) body_ += u8(page, 27 + segment_), ends = u8(page, 27 + segment_++) != 255;
        const auto piece = page.substr(from, body_ - from);
        if (!ends) {
            joined_ += piece, begun = begun || !piece.empty();
            continue;
        }
        if (begun) joined_ += piece;
        const std::string_view whole = begun ? std::string_view(joined_) : piece;
        bool other = false;  // Whether another one ends here, too.
        for (auto i = segment_; i < segments; ++i) other = other || u8(page, 27 + i) != 255;
        out = {reinterpret_cast<const unsigned char*>(whole.data()), whole.size(), other ? -1 : pages_[page_].time, page_, !other && page_ + 1 == pages_.size()};
        return true;
    }
    return false;
}

void Ogg::enter(std::uint32_t page) { page_ = page, segment_ = 0; }

std::int64_t Ogg::before(std::int64_t time) const {
    // Pages without an end have no time; the one before them counts.
    std::int64_t low = -1, high = std::int64_t(pages_.size());
    while (high - low > 1) {
        const auto middle = (low + high) / 2;
        auto at = middle;
        while (at > low && pages_[std::size_t(at)].time < 0) --at;
        if (at == low || pages_[std::size_t(at)].time <= time) low = middle;
        else high = middle;
    }
    while (low >= 0 && pages_[std::size_t(low)].time < 0) --low;
    return low;
}

void loopOf(Format& format, std::string_view in) {
    const auto next = [&]() -> std::string_view {  // A text with its length before it.
        if (in.size() < 4) return in = {};
        std::uint32_t size = 0;
        for (std::size_t i = 4; i-- > 0;) size = size << 8 | static_cast<unsigned char>(in[i]);
        in.remove_prefix(4);
        const auto text = in.substr(0, size);
        in.remove_prefix(text.size());
        return text;
    };
    next();  // Who wrote it.
    if (in.size() < 4) return;
    in.remove_prefix(4);
    std::uint64_t start = 0, length = 0, end = 0;
    bool any = false;
    while (!in.empty()) {
        std::string text(next());
        const auto at = text.find('=');
        if (at == text.npos) continue;
        for (std::size_t i = 0; i < at; ++i) if (text[i] >= 'a' && text[i] <= 'z') text[i] -= 32;
        const auto name = std::string_view(text).substr(0, at);
        const auto value = std::strtoull(text.c_str() + at + 1, nullptr, 10);
        if (name == "LOOPSTART") start = value, any = true;
        else if (name == "LOOPLENGTH") length = value;
        else if (name == "LOOPEND") end = value;
    }
    if (any) format.loop = start, format.loopEnd = length ? start + length : end ? end : UINT64_MAX;
}
}
