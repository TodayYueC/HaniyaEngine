#pragma once
// Compressed sounds, read piece by piece from any place in them.
#include <haniya/ext_table.hpp>
#include <cstdint>
#include <memory>
#include <span>
#include <string_view>
#include <vector>

namespace audio {
using haniya::ext::wrong;

enum class Codec : std::uint32_t { Wave = 1, Mp3, Flac, Vorbis, Opus };

// Where an MP3 file can be entered. Finding out means to read all of it, so it is done while the game is built.
struct Entry {
    std::uint64_t byte, frame;
    std::uint16_t mp3Frames, pcmFrames;  // To throw away from there.
    std::uint32_t unused = 0;
};

struct Format {
    std::uint32_t rate = 0, channels = 0;
    std::uint64_t loop = 0, loopEnd = 0;  // What repeats, as the file says; nothing when both are 0.
};

// All frames are left and right in turn; more channels are folded, and one is given to both sides. Throws haniya::ext::Failure.
class Decoder {
public:
    virtual ~Decoder() = default;
    Format format;
    // Up to so many frames; 0 is the end.
    std::size_t read(float* out, std::size_t frames);
    virtual void seek(std::uint64_t frame) = 0;

protected:
    virtual std::size_t raw(float* out, std::size_t frames) = 0;  // With all channels, in the order of WAVE.

private:
    std::vector<float> wide_;
};

Codec codecOf(std::string_view bytes);  // By the content.
// The bytes have to stay for as long as the decoder.
std::unique_ptr<Decoder> open(Codec codec, std::string_view bytes, std::span<const Entry> entries = {});
std::vector<Entry> entriesOf(std::string_view mp3);

std::unique_ptr<Decoder> openVorbis(std::string_view bytes);
std::unique_ptr<Decoder> openOpus(std::string_view bytes);
}
