#pragma once
#include "Readers.hpp"
#include <cstddef>
#include <vector>

namespace haniya::importers {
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

// The part that repeats, from its first frame to behind its last. Programs that write files count the end in different ways.
inline void repeat(SoundAsset& sound, std::uint64_t first, std::uint64_t end) {
    end = std::min(end, sound.frames);
    if (first < end) sound.loop = {first, end - 1};
}
}
