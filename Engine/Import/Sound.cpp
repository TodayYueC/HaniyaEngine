// WAV, MP3, FLAC and Ogg (Vorbis or FLAC) to interleaved float samples. Files that end early are
// errors, not short sounds.
#include "Readers.hpp"
#define DR_WAV_NO_STDIO
#include <dr_flac.h>
#include <dr_mp3.h>
#include <dr_wav.h>
#define STB_VORBIS_HEADER_ONLY
#include <stb_vorbis.c>
#include <array>
#include <memory>

namespace haniya::importers {
namespace {
unsigned u8(std::string_view b, std::size_t i) { return static_cast<unsigned char>(b[i]); }

// Pulls blocks until the decoder runs dry, checking the budget as the sound grows.
template<class Read>
void pull(SoundAsset& sound, const Settings& settings, std::uint64_t expected, Read&& read) {
    require(sound.channels > 0 && sound.sampleRate > 0, "header", "no channels or sample rate");
    afford(settings, "header", double(expected) * sound.channels * 4);
    sound.samples.reserve(std::size_t(expected * sound.channels));
    constexpr std::size_t block = 65536;
    std::vector<float> buffer(block * sound.channels);
    while (const std::uint64_t got = read(buffer.data(), block)) {
        sound.samples.insert(sound.samples.end(), buffer.begin(), buffer.begin() + std::ptrdiff_t(got * sound.channels));
        sound.frames += got;
        afford(settings, "data", double(sound.samples.size()) * 4);
    }
    require(sound.frames > 0, "data", "the file holds no samples");
    require(sound.frames >= expected, "data", "the file ends before the sound does");
    sound.seconds = double(sound.frames) / sound.sampleRate;
}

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
    for (unsigned i = 0; i < input.metadataCount && !sound.loop; ++i) {
        const auto& m = input.pMetadata[i];
        if (m.type != drwav_metadata_type_smpl || !m.data.smpl.sampleLoopCount) continue;
        const auto& loop = m.data.smpl.pLoops[0];
        if (loop.type == drwav_smpl_loop_type_forward) sound.loop = {loop.firstSampleOffset, loop.lastSampleOffset};
    }
    const bool streamed = !riff || riff == UINT32_MAX;
    pull(sound, settings, streamed ? 0 : input.totalPCMFrameCount, [&](float* out, std::size_t n) { return drwav_read_pcm_frames_f32(&input, n, out); });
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

// The checksum of an Ogg page, counting its own four bytes as zero.
std::uint32_t pageChecksum(std::string_view page) {
    static constexpr auto table = [] {
        std::array<std::uint32_t, 256> out{};
        for (std::uint32_t i = 0; i < 256; ++i) {
            out[i] = i << 24;
            for (int bit = 0; bit < 8; ++bit) out[i] = out[i] << 1 ^ (out[i] >> 31 ? 0x04C11DB7u : 0u);
        }
        return out;
    }();
    std::uint32_t sum = 0;
    for (std::size_t i = 0; i < page.size(); ++i) sum = sum << 8 ^ table[sum >> 24 ^ (i >= 22 && i < 26 ? 0u : u8(page, i))];
    return sum;
}

SoundAsset readOgg(std::string_view bytes, const Settings& settings, std::vector<Loss>& losses) {
    bool ended = false;
    std::string_view first;  // The packet that names the codec.
    std::size_t pos = 0;
    while (pos < bytes.size()) {
        if (bytes.substr(pos, 4) != "OggS") {
            require(pos > 0, "header", "no Ogg page found");
            if (!ended) fail(ErrorCode::Corrupt, "pages", "expected another page at byte " + std::to_string(pos));
            bytes = bytes.substr(0, pos);  // Something else was appended.
            break;
        }
        require(bytes.size() - pos >= 27, "pages", "the file ends inside a page header");
        const std::size_t segments = u8(bytes, pos + 26), body = pos + 27 + segments;
        require(body <= bytes.size(), "pages", "the file ends inside a page header");
        std::size_t size = 0;
        for (std::size_t i = 0; i < segments; ++i) size += u8(bytes, pos + 27 + i);
        require(size <= bytes.size() - body, "pages", "the file ends inside a page");
        const std::uint32_t sum = u8(bytes, pos + 22) | u8(bytes, pos + 23) << 8 | u8(bytes, pos + 24) << 16 | u8(bytes, pos + 25) << 24;
        if (pageChecksum(bytes.substr(pos, body + size - pos)) != sum)
            fail(ErrorCode::Corrupt, "pages", "the page at byte " + std::to_string(pos) + " is damaged (wrong checksum)");
        if (!pos) first = bytes.substr(body, size);
        ended = (u8(bytes, pos + 5) & 4) != 0;
        pos = body + size;
    }
    if (first.starts_with("\x7F" "FLAC")) return readFlac(bytes, settings);
    if (first.starts_with("OpusHead"))
        fail(ErrorCode::Unsupported, "header", "Ogg Opus is not read yet (planned for M3-G); convert it to Ogg Vorbis");
    require(first.starts_with("\x01vorbis"), "header", "expected Ogg Vorbis or Ogg FLAC", ErrorCode::Unsupported);
    if (bytes.size() > INT32_MAX) fail(ErrorCode::OutOfRange, "header", "Ogg Vorbis files are read up to 2 GiB; split it, or convert it to FLAC or WAV");
    // The format also allows blocks of 64 and 128 samples, which no known encoder writes.
    const unsigned smaller = first.size() > 28 ? std::min(u8(first, 28) & 15, u8(first, 28) >> 4) : 0;
    if (smaller == 6 || smaller == 7)
        fail(ErrorCode::Unsupported, "header", "Ogg Vorbis with blocks of fewer than 256 samples is not read (planned for M3-G)");
    int error = 0;
    const std::unique_ptr<stb_vorbis, decltype(&stb_vorbis_close)> input(
        stb_vorbis_open_memory(reinterpret_cast<const unsigned char*>(bytes.data()), int(bytes.size()), &error, nullptr), stb_vorbis_close);
    if (!input) fail(ErrorCode::Corrupt, "header", "cannot decode Ogg Vorbis (code " + std::to_string(error) + ")");
    const auto info = stb_vorbis_get_info(input.get());
    SoundAsset sound;
    sound.channels = std::uint32_t(info.channels);
    sound.sampleRate = info.sample_rate;
    sound.sourceFormat = "vorbis";
    pull(sound, settings, 0, [&](float* out, std::size_t n) {
        return std::uint64_t(stb_vorbis_get_samples_float_interleaved(input.get(), info.channels, out, int(n) * info.channels));
    });
    // The pages are whole, so the decoder only stops early at a packet that it cannot read.
    if (const int stopped = stb_vorbis_get_error(input.get()); stopped != VORBIS__no_error)
        fail(ErrorCode::Corrupt, "data", "cannot decode Ogg Vorbis after sample " + std::to_string(sound.frames) + " (code " + std::to_string(stopped) + ")");
    if (!ended) losses.push_back({"pages", "the stream has no end marker, so the end may be missing"});
    return sound;
}
}
