#pragma once
// What goes on outside the game: files, links to other computers, background tasks. A script asks for it in one step;
// what comes of it arrives at the start of a later one, where it is recorded like the input of the player.
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace haniya::script {
using Bytes = std::vector<std::uint8_t>;

// Sounds that scripts make from samples. Mixers know them as "made/<id>".
struct SoundFeed {
    enum class Kind : std::uint8_t { Make, Open, Write, End, Release };
    std::uint64_t id{};
    Kind kind{};
    std::uint32_t rate = 48000, channels = 1;
    std::vector<float> samples;  // Channels take turns.
};
inline std::string madeSound(std::uint64_t id) { return "made/" + std::to_string(id); }

// Below the folder of the player. Paths have been checked: relative, "/" between the parts, no "..".
struct FileRequest {
    enum class Kind : std::uint8_t { Read, Write, List, Remove };
    std::uint64_t id{};
    Kind kind{};
    std::string path;
    Bytes data;  // To write.
};

struct Arrival {
    enum class Kind : std::uint8_t { Done, Failed, News };  // News can come more than once.
    std::uint64_t id{};  // Of the request.
    Kind kind{};
    std::string code;    // Why it failed, or what the news is, in one word.
    std::string text;    // The message of a failure, or what came as text.
    std::shared_ptr<const Bytes> data{};
    // Of a background task, which a replay runs as well: when it was done, and a checksum of its result in `text`.
    bool task = false;
};
}  // namespace haniya::script
