#pragma once
#include "Track.hpp"
#include <array>

namespace audio {
// Seconds that repeat, from -1 for what the file says and -2 for none; the loudness in LUFS that it shall have, -70 for its own.
std::string pack(std::string_view file, double loopFrom, double loopTo, double loudness);
std::int32_t registerPacking(const haniya::ext::Host& host, HaniyaExtError* err);
}
