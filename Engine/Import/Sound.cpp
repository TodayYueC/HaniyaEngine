// WAV, MP3 and FLAC to interleaved float samples. Files that end early are errors, not short sounds.
#include "Samples.hpp"
#define DR_WAV_NO_STDIO
#include <dr_flac.h>
#include <dr_mp3.h>
#include <dr_wav.h>
#include <memory>

namespace haniya::importers {
namespace {
unsigned u8(std::string_view b, std::size_t i) { return static_cast<unsigned char>(b[i]); }

// Walks MPEG frame headers. True when the last frame does not fit in the file.
bool cutShort(std::string_view b) {
    static constexpr int rates[5][16] = {  // kbit/s: version 1 layers 1-3, version 2 layer 1, layers 2-3.
        {0, 32, 64, 96, 128, 160, 192, 224, 256, 288, 320, 352, 384, 416, 448, 0},
        {0, 32, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 384, 0},
        {0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 0},
        {0, 32, 48, 56, 64, 80, 96, 112, 128, 144, 160, 176, 192, 224, 256, 0},
        {0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160, 0}};
    static constexpr int frequencies[3] = {44100, 48000, 32000};
    std::size_t pos = 0;
    if (b.starts_with("ID3") && b.size() >= 10)
        pos = 10 + (std::size_t(u8(b, 6)) << 21 | u8(b, 7) << 14 | u8(b, 8) << 7 | u8(b, 9)) + (u8(b, 5) & 0x10 ? 10 : 0);
    while (pos + 4 <= b.size()) {
        if (u8(b, pos) != 0xFF || (u8(b, pos + 1) & 0xE0) != 0xE0) return false;  // Trailing tags or padding.
        const unsigned version = u8(b, pos + 1) >> 3 & 3, layer = 4 - (u8(b, pos + 1) >> 1 & 3);
        const unsigned rate = u8(b, pos + 2) >> 4, frequency = u8(b, pos + 2) >> 2 & 3, padding = u8(b, pos + 2) >> 1 & 1;
        if (version == 1 || layer == 4 || !rate || rate == 15 || frequency == 3) return false;  // Free format has no stated size.
        const bool first = version == 3;
        const int kbit = rates[first ? layer - 1 : layer == 1 ? 3 : 4][rate];
        const int hz = frequencies[frequency] / (first ? 1 : version == 2 ? 2 : 4);
        const std::size_t size = layer == 1 ? (12000u * kbit / hz + padding) * 4 : (layer == 3 && !first ? 72000u : 144000u) * kbit / hz + padding;
        if (size > b.size() - pos) return true;
        pos += size;
    }
    return false;
}
}

SoundAsset readWave(std::string_view bytes, const Settings& settings) {
    require(bytes.size() >= 12, "header", "the file ends inside the RIFF header");
    const auto riff = drwav_bytes_to_u32(reinterpret_cast<const drwav_uint8*>(bytes.data() + 4));
    // 0 and all ones are written by programs that stream and never return to the header.
    require(!riff || riff == UINT32_MAX || riff <= bytes.size() - 8, "header", "the file is shorter than its RIFF header says");
    drwav input{};
    require(drwav_init_memory_with_metadata(&input, bytes.data(), bytes.size(), 0, nullptr), "header", "cannot decode WAV");
    const std::unique_ptr<drwav, decltype(&drwav_uninit)> guard(&input, drwav_uninit);
    const auto format = input.translatedFormatTag;
    const bool pcm = format == DR_WAVE_FORMAT_PCM, real = format == DR_WAVE_FORMAT_IEEE_FLOAT;
    require(input.dataChunkDataPos <= bytes.size() &&
            (!riff || riff == UINT32_MAX || input.dataChunkDataSize <= bytes.size() - input.dataChunkDataPos), "data", "truncated samples");
    require(!(pcm || real) || (input.fmt.blockAlign && input.fmt.blockAlign * 8u == unsigned(input.bitsPerSample) * input.channels &&
                               (!riff || input.dataChunkDataSize % input.fmt.blockAlign == 0)), "fmt", "inconsistent sample alignment");
    SoundAsset sound;
    sound.channels = input.channels;
    sound.sampleRate = input.sampleRate;
    sound.sourceFormat = pcm ? "pcm" + std::to_string(input.bitsPerSample) : real ? "float" + std::to_string(input.bitsPerSample)
        : format == DR_WAVE_FORMAT_ALAW ? "alaw" : format == DR_WAVE_FORMAT_MULAW ? "mulaw"
        : format == DR_WAVE_FORMAT_ADPCM ? "msAdpcm" : "imaAdpcm";
    const bool streamed = !riff || riff == UINT32_MAX;
    pull(sound, settings, streamed ? 0 : input.totalPCMFrameCount, [&](float* out, std::size_t n) { return drwav_read_pcm_frames_f32(&input, n, out); });
    for (unsigned i = 0; i < input.metadataCount && !sound.loop; ++i) {
        const auto& m = input.pMetadata[i];
        if (m.type != drwav_metadata_type_smpl || !m.data.smpl.sampleLoopCount) continue;
        const auto& loop = m.data.smpl.pLoops[0];
        if (loop.type == drwav_smpl_loop_type_forward) repeat(sound, loop.firstSampleOffset, std::uint64_t(loop.lastSampleOffset) + 1);
    }
    return sound;
}

SoundAsset readMp3(std::string_view bytes, const Settings& settings) {
    drmp3 input{};
    require(drmp3_init_memory(&input, bytes.data(), bytes.size(), nullptr), "header", "no MPEG audio frame found");
    const std::unique_ptr<drmp3, decltype(&drmp3_uninit)> guard(&input, drmp3_uninit);
    require(!cutShort(bytes), "data", "the file ends inside a frame");
    SoundAsset sound;
    sound.channels = input.channels;
    sound.sampleRate = input.sampleRate;
    sound.sourceFormat = "mp3";
    std::uint64_t expected = 0;  // Files with an encoder tag state their length.
    if (input.totalPCMFrameCount != DRMP3_UINT64_MAX) {
        const std::uint64_t unheard = std::uint64_t(input.delayInPCMFrames) + input.paddingInPCMFrames;
        expected = input.totalPCMFrameCount > unheard ? input.totalPCMFrameCount - unheard : 0;
    }
    pull(sound, settings, expected, [&](float* out, std::size_t n) { return drmp3_read_pcm_frames_f32(&input, n, out); });
    return sound;
}

SoundAsset readFlac(std::string_view bytes, const Settings& settings) {
    const std::unique_ptr<drflac, decltype(&drflac_close)> input(drflac_open_memory(bytes.data(), bytes.size(), nullptr), drflac_close);
    require(bool(input), "header", "cannot decode FLAC");
    SoundAsset sound;
    sound.channels = input->channels;
    sound.sampleRate = input->sampleRate;
    sound.sourceFormat = "flac" + std::to_string(input->bitsPerSample);
    pull(sound, settings, input->totalPCMFrameCount, [&](float* out, std::size_t n) { return drflac_read_pcm_frames_f32(input.get(), n, out); });
    return sound;
}
}
