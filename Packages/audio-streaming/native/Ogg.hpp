#pragma once
// The pages of an Ogg file with one sound, and its packets from any of them on.
#include "Decoder.hpp"
#include <string>

namespace audio {
struct Packet {
    const unsigned char* data;
    std::size_t size;
    std::int64_t time;  // Behind its end, for the last one that ends on a page; -1 for others.
    std::uint32_t page;
    bool last;          // Of the file.
};

// What LOOPSTART and LOOPLENGTH or LOOPEND say in the packet of comments, behind the name of the codec.
void loopOf(Format& format, std::string_view comments);

class Ogg {
public:
    explicit Ogg(std::string_view bytes);
    bool next(Packet& out);
    void enter(std::uint32_t page);  // The next packet is the first that begins there or later.
    // The last page whose sounds have ended by then, or -1.
    std::int64_t before(std::int64_t time) const;
    std::int64_t ends() const { return pages_.back().time; }
    std::uint32_t pages() const { return std::uint32_t(pages_.size()); }

private:
    struct Page {
        std::uint64_t at;
        std::int64_t time;  // -1 when no packet ends on it.
    };
    std::string_view bytes_;
    std::vector<Page> pages_;
    std::uint32_t page_ = 0, segment_ = 0;
    std::size_t body_ = 0;   // Where the next packet or part of it is.
    std::string joined_;
};
}
