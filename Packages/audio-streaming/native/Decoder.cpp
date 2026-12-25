// What all decoders share, and the three that dr_libs has.
#include "Decoder.hpp"
#include <dr_flac.h>
#include <dr_mp3.h>
#include <dr_wav.h>
#include <algorithm>

namespace audio {
namespace {
constexpr std::size_t kPiece = 4096;

class Wave final : public Decoder {
public:
    explicit Wave(std::string_view b) {
        if (!drwav_init_memory_with_metadata(&in_, b.data(), b.size(), 0, nullptr)) wrong("cannot decode the WAV file", HANIYA_EXT_CORRUPT);
        format = {in_.sampleRate, in_.channels};
        for (unsigned i = 0; i < in_.metadataCount; ++i) {
            const auto& m = in_.pMetadata[i];
            if (m.type != drwav_metadata_type_smpl || !m.data.smpl.sampleLoopCount) continue;
            const auto& loop = m.data.smpl.pLoops[0];
            if (loop.type == drwav_smpl_loop_type_forward) format.loop = loop.firstSampleOffset, format.loopEnd = std::uint64_t(loop.lastSampleOffset) + 1;
        }
    }
    ~Wave() override { drwav_uninit(&in_); }
    void seek(std::uint64_t frame) override { drwav_seek_to_pcm_frame(&in_, frame); }

private:
    std::size_t raw(float* out, std::size_t frames) override { return std::size_t(drwav_read_pcm_frames_f32(&in_, frames, out)); }
    drwav in_{};
};

class Mp3 final : public Decoder {
public:
    Mp3(std::string_view b, std::span<const Entry> entries) {
        if (!drmp3_init_memory(&in_, b.data(), b.size(), nullptr)) wrong("cannot decode the MP3 file", HANIYA_EXT_CORRUPT);
        format = {in_.sampleRate, in_.channels};
        for (const auto& e : entries) points_.push_back({e.byte, e.frame, e.mp3Frames, e.pcmFrames});
        if (!points_.empty()) drmp3_bind_seek_table(&in_, drmp3_uint32(points_.size()), points_.data());
    }
    ~Mp3() override { drmp3_uninit(&in_); }
    void seek(std::uint64_t frame) override { drmp3_seek_to_pcm_frame(&in_, frame); }

private:
    std::size_t raw(float* out, std::size_t frames) override { return std::size_t(drmp3_read_pcm_frames_f32(&in_, frames, out)); }
    drmp3 in_{};
    std::vector<drmp3_seek_point> points_;
};

class Flac final : public Decoder {
public:
    explicit Flac(std::string_view b) : in_(drflac_open_memory(b.data(), b.size(), nullptr), drflac_close) {
        if (!in_) wrong("cannot decode the FLAC file", HANIYA_EXT_CORRUPT);
        format = {in_->sampleRate, in_->channels};
    }
    void seek(std::uint64_t frame) override { drflac_seek_to_pcm_frame(in_.get(), frame); }

private:
    std::size_t raw(float* out, std::size_t frames) override { return std::size_t(drflac_read_pcm_frames_f32(in_.get(), frames, out)); }
    std::unique_ptr<drflac, decltype(&drflac_close)> in_;
};
}

std::size_t Decoder::read(float* out, std::size_t frames) {
    if (format.channels == 2) return raw(out, frames);
    std::size_t done = 0;
    wide_.resize(kPiece * format.channels);
    // Left, right, centre, low, then pairs behind and beside. The low one is for a speaker of its own.
    const std::size_t n = format.channels;
    while (done < frames) {
        const auto got = raw(wide_.data(), std::min(kPiece, frames - done));
        if (!got) break;
        for (std::size_t i = 0; i < got; ++i) {
            const float* in = &wide_[i * n];
            float left = in[0], right = n == 1 ? in[0] : in[1];
            constexpr float part = 0.70710678f;
            const bool centre = n == 3 || n >= 5, low = n >= 6;
            if (centre) left += in[2] * part, right += in[2] * part;
            std::size_t c = (centre ? 3 : 2) + low;
            if (n > 8) c = n;  // Nobody says what they are.
            if ((n - std::min(n, c)) % 2) left += in[c] * 0.5f, right += in[c] * 0.5f, ++c;  // One behind.
            for (; c + 1 < n; c += 2) left += in[c] * part, right += in[c + 1] * part;
            out[(done + i) * 2] = left, out[(done + i) * 2 + 1] = right;
        }
        done += got;
    }
    return done;
}

Codec codecOf(std::string_view b) {
    if (b.starts_with("RIFF") || b.starts_with("RF64") || b.starts_with("riff")) return Codec::Wave;
    if (b.starts_with("fLaC")) return Codec::Flac;
    if (b.starts_with("OggS")) {
        const auto head = b.substr(0, 512);
        if (head.find("OpusHead") != head.npos) return Codec::Opus;
        if (head.find("\x01vorbis") != head.npos) return Codec::Vorbis;
        wrong("the Ogg file does not begin with Vorbis or Opus; asset.sound reads FLAC in Ogg", HANIYA_EXT_UNSUPPORTED);
    }
    if (b.starts_with("ID3") || (b.size() > 2 && std::uint8_t(b[0]) == 0xFF && (std::uint8_t(b[1]) & 0xE0) == 0xE0)) return Codec::Mp3;
    wrong("expected a file with WAV, Ogg Vorbis, Opus, MP3 or FLAC", HANIYA_EXT_UNSUPPORTED);
}

std::unique_ptr<Decoder> open(Codec codec, std::string_view bytes, std::span<const Entry> entries) {
    switch (codec) {
    case Codec::Wave: return std::make_unique<Wave>(bytes);
    case Codec::Mp3: return std::make_unique<Mp3>(bytes, entries);
    case Codec::Flac: return std::make_unique<Flac>(bytes);
    case Codec::Vorbis: return openVorbis(bytes);
    case Codec::Opus: return openOpus(bytes);
    }
    wrong("a track is damaged", HANIYA_EXT_CORRUPT);
}

std::vector<Entry> entriesOf(std::string_view mp3) {
    drmp3 in{};
    if (!drmp3_init_memory(&in, mp3.data(), mp3.size(), nullptr)) wrong("cannot decode the MP3 file", HANIYA_EXT_CORRUPT);
    const auto frames = drmp3_get_pcm_frame_count(&in);
    drmp3_uint32 count = drmp3_uint32(std::max<drmp3_uint64>(frames / in.sampleRate, 1));  // One for every second.
    std::vector<drmp3_seek_point> points(count);
    const bool found = drmp3_calculate_seek_points(&in, &count, points.data());
    drmp3_uninit(&in);
    std::vector<Entry> out;
    if (found)
        for (std::uint32_t i = 0; i < count; ++i) out.push_back({points[i].seekPosInBytes, points[i].pcmFrameIndex, points[i].mp3FramesToDiscard, points[i].pcmFramesToDiscard});
    return out;
}
}
