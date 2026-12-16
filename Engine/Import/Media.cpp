#include "Readers.hpp"
#define DR_WAV_NO_STDIO
#include <dr_wav.h>
#include <stb_image.h>
#include <cstring>
#include <memory>

namespace haniya::importers {
Result<ImageAsset> png(std::string_view bytes, Usage usage, std::vector<Loss>& losses) {
    constexpr std::size_t pixelLimit = 1u << 24;
    if (bytes.size() < 33 || bytes.size() > INT32_MAX || std::memcmp(bytes.data(), "\x89PNG\r\n\032\n", 8) ||
        bytes.substr(12, 4) != "IHDR")
        return Error{ErrorCode::Corrupt, "header", "expected PNG with IHDR"};
    const auto* raw = reinterpret_cast<const stbi_uc*>(bytes.data());
    const auto size = int(bytes.size());
    int w, h, channels;
    if (!stbi_info_from_memory(raw, size, &w, &h, &channels) || w < 1 || h < 1)
        return Error{ErrorCode::Corrupt, "IHDR", "invalid PNG dimensions"};
    if (std::size_t(w) > pixelLimit / h)
        return Error{ErrorCode::OutOfRange, "IHDR", "PNG exceeds 16M pixels"};
    ImageAsset image;
    switch (raw[25]) {
        case 0: image.sourceFormat = "gray"; image.sourceChannels = 1; break;
        case 2: image.sourceFormat = "rgb"; image.sourceChannels = 3; break;
        case 3: image.sourceFormat = "palette"; image.sourceChannels = 1; break;
        case 4: image.sourceFormat = "grayAlpha"; image.sourceChannels = 2; break;
        case 6: image.sourceFormat = "rgba"; image.sourceChannels = 4; break;
        default: return Error{ErrorCode::Corrupt, "IHDR", "invalid PNG color type"};
    }
    image.bitDepth = raw[24];
    image.sourceFormat += std::to_string(image.bitDepth);
    if (image.bitDepth == 16) losses.push_back({"IHDR", "16-bit channels converted to 8-bit"});
    std::unique_ptr<stbi_uc, decltype(&stbi_image_free)> pixels(
        stbi_load_from_memory(raw, size, &w, &h, &channels, 4), stbi_image_free);
    if (!pixels) return Error{ErrorCode::Corrupt, "pixels", "cannot decode PNG"};
    image.usage = usage;
    auto& t = image.texture;
    t.width = w;
    t.height = h;
    t.srgb = usage == Usage::Color;
    t.pixels.assign(pixels.get(), pixels.get() + std::size_t(w) * h * 4);
    for (std::size_t i = 3; i < t.pixels.size(); i += 4)
        if (t.pixels[i] != 255) { image.alpha = true; break; }
    return image;
}

Result<SoundAsset> wav(std::string_view bytes) {
    if (bytes.size() < 12 || bytes.substr(0,4) != "RIFF" || bytes.substr(8,4) != "WAVE" ||
        drwav_bytes_to_u32(reinterpret_cast<const drwav_uint8*>(bytes.data() + 4)) != bytes.size() - 8)
        return Error{ErrorCode::Corrupt, "header", "invalid RIFF/WAVE size"};
    drwav input{};
    if (!drwav_init_memory_with_metadata(&input, bytes.data(), bytes.size(), 0, nullptr))
        return Error{ErrorCode::Corrupt, "header", "cannot decode WAV"};
    std::unique_ptr<drwav, decltype(&drwav_uninit)> guard(&input, drwav_uninit);
    const bool fp = input.translatedFormatTag == DR_WAVE_FORMAT_IEEE_FLOAT;
    if (!input.bitsPerSample || !input.fmt.blockAlign || input.fmt.blockAlign * 8u != unsigned(input.bitsPerSample) * input.channels ||
        input.dataChunkDataSize % input.fmt.blockAlign != 0)
        return Error{ErrorCode::Corrupt, "fmt", "inconsistent sample alignment"};
    if ((!fp && input.translatedFormatTag != DR_WAVE_FORMAT_PCM) ||
        (fp ? input.bitsPerSample != 32 : input.bitsPerSample > 32 || input.bitsPerSample % 8))
        return Error{ErrorCode::Unsupported, "fmt", "expected PCM8/16/24/32 or float32"};
    SoundAsset sound;
    sound.channels = input.channels;
    sound.sampleRate = input.sampleRate;
    sound.frames = input.totalPCMFrameCount;
    if (!sound.channels || sound.channels > 8 || !sound.sampleRate || sound.sampleRate > 384000 ||
        !sound.frames || sound.frames > (1u << 26) / sound.channels)
        return Error{ErrorCode::OutOfRange, "fmt", "invalid rate, channels or decoded length"};
    sound.seconds = double(sound.frames) / sound.sampleRate;
    sound.sourceFormat = (fp ? "float" : "pcm") + std::to_string(input.bitsPerSample);
    for (unsigned i = 0; i < input.metadataCount; ++i) {
        const auto& m = input.pMetadata[i];
        if (m.type != drwav_metadata_type_smpl || !m.data.smpl.sampleLoopCount) continue;
        const auto& loop = m.data.smpl.pLoops[0];
        if (sound.loop || m.data.smpl.sampleLoopCount != 1 || loop.type != drwav_smpl_loop_type_forward)
            return Error{ErrorCode::Unsupported, "smpl", "expected one forward loop"};
        sound.loop = {loop.firstSampleOffset, loop.lastSampleOffset};
    }
    sound.samples.resize(sound.frames * sound.channels);
    if (drwav_read_pcm_frames_f32(&input, sound.frames, sound.samples.data()) != sound.frames)
        return Error{ErrorCode::Corrupt, "data", "truncated PCM"};
    return sound;
}
}
