#pragma once
#include "Samples.hpp"
#include <string_view>

namespace haniya::importers {
SoundAsset readVorbis(const std::vector<std::string_view>& pages, const Settings&);  // The pages of one stream, checked and in order.

SoundAsset readOpus(const std::vector<std::string_view>& pages, const Settings&);

// What the comments LOOPSTART and LOOPEND or LOOPLENGTH of a file say, in frames.
void loopOf(SoundAsset& sound, const std::vector<std::string_view>& comments);

// Appends a sound to another. Where they differ, both get the higher sample rate and the larger number of channels.
void append(SoundAsset& whole, SoundAsset part, const Settings&);
}
