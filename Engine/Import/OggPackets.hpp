#pragma once
#include "Ogg.hpp"
#include <ogg/ogg.h>
#include <array>
#include <climits>
#include <string>

namespace haniya::importers {
// The packets of a stream in their order. One that lies on several pages is put together.
class Packets {
public:
    explicit Packets(const std::vector<std::string_view>& pages) : pages_(pages) {}
    bool next(ogg_packet& out) {
        joined_.clear();
        bool begun = false;
        for (; page_ < pages_.size(); ++page_, segment_ = 0) {
            const auto page = pages_[page_];
            const auto byte = [&](std::size_t i) { return static_cast<unsigned char>(page[i]); };
            const std::size_t segments = byte(26);
            if (!segment_) {
                at_ = 27 + segments;
                require(bool(byte(5) & 1) == begun, "pages", "a packet lacks the page where it begins or goes on");
                last_ = segments;  // Behind the last packet that ends here: the time of the page is that of its end.
                while (last_ && byte(26 + last_) == 255) --last_;
            }
            const std::size_t from = at_;
            bool ends = false;
            while (segment_ < segments && !ends) at_ += byte(27 + segment_), ends = byte(27 + segment_++) != 255;
            const auto piece = page.substr(from, at_ - from);
            if (!ends) {
                joined_ += piece, begun = begun || !piece.empty();
                continue;
            }
            if (begun) joined_ += piece;
            const std::string_view whole = begun ? std::string_view(joined_) : piece;
            require(whole.size() <= LONG_MAX, "data", "a packet is larger than the decoder can address", ErrorCode::OutOfRange);
            out = {};
            out.packet = reinterpret_cast<unsigned char*>(const_cast<char*>(whole.data()));  // It is only read.
            out.bytes = long(whole.size());
            out.b_o_s = number_ == 0;
            out.packetno = number_++;
            out.granulepos = -1;
            if (segment_ == last_) {
                std::uint64_t time = 0;
                for (std::size_t i = 8; i-- > 0;) time = time << 8 | byte(6 + i);
                out.granulepos = std::int64_t(time);
                out.e_o_s = page_ + 1 == pages_.size() && byte(5) & 4;
            }
            return true;
        }
        require(!begun, "data", "the sound ends inside a packet");
        return false;
    }

private:
    const std::vector<std::string_view>& pages_;
    std::string joined_;
    std::size_t page_ = 0, segment_ = 0, at_ = 0, last_ = 0;
    std::int64_t number_ = 0;
};

// Where the channels of Vorbis and Opus are for one in the order of WAVE.
std::array<unsigned char, 256> waveOrder(std::size_t channels);
}
