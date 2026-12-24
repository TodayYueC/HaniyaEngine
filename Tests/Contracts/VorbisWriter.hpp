#pragma once
// The smallest Vorbis sounds there are, written by hand: spectra as they come out of the decoder, and the wave that
// the format says they stand for. Encoders write no blocks of 64 and 128 samples, so no file has them.
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <numbers>
#include <string>
#include <vector>

namespace vorbiswriter {
class Bits {  // From the lowest bit of every byte.
public:
    Bits& operator()(std::uint32_t value, int count) {
        for (int i = 0; i < count; ++i, ++used_) {
            if (used_ % 8 == 0) out_ += '\0';
            out_.back() = char(out_.back() | (value >> i & 1) << used_ % 8);
        }
        return *this;
    }
    Bits& text(const char* t) {
        for (; *t; ++t) (*this)(std::uint8_t(*t), 8);
        return *this;
    }
    const std::string& bytes() const { return out_; }

private:
    std::string out_;
    std::size_t used_ = 0;
};

struct Block {
    bool large;
    std::vector<int> spectrum;  // -8 to 7 from the lowest frequency; the rest is silent.
};

// Blocks of 2^small and 2^large samples, one channel.
inline std::vector<std::string> packets(int small, int large, int rate, const std::vector<Block>& blocks) {
    std::vector<std::string> out;
    out.push_back(Bits()(1, 8).text("vorbis")(0, 32)(1, 8)(rate, 32)(0, 32)(0, 32)(0, 32)(small, 4)(large, 4)(1, 8).bytes());
    out.push_back(Bits()(3, 8).text("vorbis")(0, 32)(0, 32)(1, 8).bytes());
    Bits setup;
    setup(5, 8).text("vorbis")(2 - 1, 8);
    setup(0x564342, 24)(1, 16)(2, 24)(0, 1)(0, 1)(0, 5)(0, 5)(0, 4);  // Whether a part of the spectrum has values.
    setup(0x564342, 24)(1, 16)(16, 24)(0, 1)(0, 1);                   // The values: -8 and up in steps of 1.
    for (int i = 0; i < 16; ++i) setup(4 - 1, 5);
    setup(1, 4)(1u << 31 | 788u << 21 | 8, 32)(788u << 21 | 1, 32)(4 - 1, 4)(0, 1);
    for (int i = 0; i < 16; ++i) setup(std::uint32_t(i), 4);
    setup(0, 6)(0, 16);                                               // Time.
    setup(0, 6)(1, 16)(0, 5)(0, 2)(13, 4);                            // A floor from one point to the other.
    setup(0, 6)(1, 16)(0, 24)(1u << (large - 1), 24)(8 - 1, 24)(2 - 1, 6)(0, 8)(0, 3)(0, 1)(1, 3)(0, 1)(1, 8);
    setup(0, 6)(0, 16)(0, 1)(0, 1)(0, 2)(0, 8)(0, 8)(0, 8);           // Mapping.
    setup(2 - 1, 6)(0, 1)(0, 16)(0, 16)(0, 8)(1, 1)(0, 16)(0, 16)(0, 8);
    out.push_back(setup(1, 1).bytes());
    for (std::size_t b = 0; b < blocks.size(); ++b) {
        const auto& block = blocks[b];
        Bits bits;
        bits(0, 1)(block.large, 1);
        if (block.large) bits(b == 0 || blocks[b - 1].large, 1)(b + 1 == blocks.size() || blocks[b + 1].large, 1);
        bits(1, 1)(255, 8)(255, 8);  // The floor is 1 everywhere.
        const std::size_t half = std::size_t(1) << ((block.large ? large : small) - 1);
        for (std::size_t part = 0; part < half / 8; ++part) {
            const bool has = part * 8 < block.spectrum.size();
            bits(has, 1);
            for (std::size_t i = part * 8; has && i < part * 8 + 8; ++i) {
                const int entry = (i < block.spectrum.size() ? block.spectrum[i] : 0) + 8;
                for (int bit = 3; bit >= 0; --bit) bits(std::uint32_t(entry >> bit & 1), 1);
            }
        }
        out.push_back(bits.bytes());
    }
    return out;
}

// What the format says that these blocks sound like, from the middle of the first to the middle of the last.
inline std::vector<double> wave(int small, int large, const std::vector<Block>& blocks) {
    constexpr double pi = std::numbers::pi;
    const auto size = [&](std::size_t b) { return std::ptrdiff_t(1) << (blocks[b].large ? large : small); };
    std::vector<double> out;
    std::ptrdiff_t middle = 0;
    for (std::size_t b = 0; b < blocks.size(); ++b) {
        const auto n = size(b), before = b ? std::min(n, size(b - 1)) : n, after = b + 1 < blocks.size() ? std::min(n, size(b + 1)) : n;
        if (b) middle += size(b - 1) / 4 + n / 4;
        const auto slope = [&](std::ptrdiff_t at, std::ptrdiff_t width) {  // Rises over half a block around a quarter of this one.
            const double x = (double(at - n / 4 + width / 4) + .5) / double(width / 2);
            return x <= 0 ? 0 : x >= 1 ? 1 : std::sin(pi / 2 * std::pow(std::sin(pi / 2 * x), 2));
        };
        if (std::ptrdiff_t(out.size()) < middle + n / 2) out.resize(std::size_t(middle + n / 2));
        for (std::ptrdiff_t i = 0; i < n; ++i) {
            const auto at = middle - n / 2 + i;
            if (at < 0) continue;
            double sum = 0;
            for (std::size_t k = 0; k < blocks[b].spectrum.size(); ++k)
                sum += blocks[b].spectrum[k] * std::cos(2 * pi / double(n) * (double(i) + .5 + double(n) / 4) * (double(k) + .5));
            out[std::size_t(at)] += sum * (i < n / 2 ? slope(i, before) : slope(n - 1 - i, after));
        }
    }
    out.resize(std::size_t(middle));
    return out;
}

// One packet on every page, without checksums. `samples` counts what each audio packet completes.
inline std::string ogg(const std::vector<std::string>& packets, const std::vector<std::uint64_t>& ends, std::uint32_t serial) {
    std::string out;
    for (std::size_t p = 0; p < packets.size(); ++p) {
        const auto& packet = packets[p];
        const std::uint64_t time = p < 3 ? 0 : ends[p - 3];
        out += std::string("OggS\0", 5) + char(p == 0 ? 2 : p + 1 == packets.size() ? 4 : 0);
        for (int i = 0; i < 8; ++i) out += char(time >> 8 * i);
        for (int i = 0; i < 4; ++i) out += char(serial >> 8 * i);
        for (int i = 0; i < 4; ++i) out += char(p >> 8 * i);
        out += std::string(4, '\0') + char(packet.size() / 255 + 1) + std::string(packet.size() / 255, '\xFF') + char(packet.size() % 255) + packet;
    }
    return out;
}
}  // namespace vorbiswriter
