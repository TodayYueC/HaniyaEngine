#pragma once
// What goes on outside the game: files, links to other computers, background tasks. A script asks for it in one step;
// what comes of it arrives at the start of a later one, where it is recorded like the input of the player.
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace haniya::script {
using Bytes = std::vector<std::uint8_t>;

// Sounds that scripts make from samples. Mixers know them as "made/<id>".
struct SoundFeed {
    enum class Kind : std::uint8_t { Make, Open, Write, End, Release };
    std::uint64_t id{};
    Kind kind{};
    std::uint32_t rate = 48000, channels = 1;
    std::vector<float> samples{};  // Channels take turns.
};
inline std::string madeSound(std::uint64_t id) { return "made/" + std::to_string(id); }
inline bool isMadeSound(std::string_view name) { return name.starts_with("made/"); }

// Below the folder of the player. Paths have been checked: relative, "/" between the parts, no "..".
struct FileRequest {
    enum class Kind : std::uint8_t { Read, Write, List, Remove };
    std::uint64_t id{};
    Kind kind{};
    std::string path;
    Bytes data;  // To write.
};

// Addresses and headers have been checked for what would change their meaning; whether anybody answers is seen later.
//   Web:  Fetch and Open (a WebSocket) with url; then Send and Close.
//   Link: Open with url, a host on another computer; Open with an empty url hosts at `port`. Then Send and Close.
struct NetRequest {
    enum class Target : std::uint8_t { Web, Link };
    enum class Kind : std::uint8_t { Fetch, Open, Send, Close };
    static constexpr std::uint32_t everyone = 0;
    std::uint64_t id{};
    Target target{};
    Kind kind{};
    std::string url, method;
    std::vector<std::pair<std::string, std::string>> headers;
    Bytes body;
    bool text = false;            // The body is text.
    bool reliable = true;
    std::uint8_t channel = 0;     // Below 64. Reliable messages of one channel arrive in order.
    std::uint16_t port = 0;       // 0 lets the system choose.
    std::string own;              // The address of this computer that a host listens at; empty is all of them.
    std::uint32_t peers = 32;     // The most that a host takes.
    std::uint32_t peer = everyone;  // Of a host, for Send and Close.
    std::uint32_t code = 1000;    // Of Close, for WebSockets.
    double seconds = 0;           // Without a sign of the other side until it counts as gone.
};

// What only the graphics card knows, asked for in one step and answered after the next picture was drawn.
struct GpuRequest {
    enum class Kind : std::uint8_t { Pick, Target, Texture, Buffer };
    std::uint64_t id{};
    Kind kind{};
    double x = 0, y = 0;          // Pick: pixels of the window.
    std::string target;           // Target: see renderer::ReadRequest.
    std::uint64_t resource{};     // Texture and Buffer: slot in the low half, generation in the high one.
    std::uint32_t mip = 0, layer = 0, left = 0, top = 0, width = 0, height = 0;  // Without a size all of it.
    std::uint64_t offset = 0, bytes = 0;  // Without bytes up to the end.
};

struct Arrival {
    enum class Kind : std::uint8_t { Done, Failed, News };  // News can come more than once.
    std::uint64_t id{};  // Of the request.
    Kind kind{};
    std::string code{};  // Why it failed, or what the news is, in one word.
    std::string text{};  // The message of a failure, or what came as text.
    std::shared_ptr<const Bytes> data{};
    // Of a background task, which a replay runs as well: when it was done, and a checksum of its result in `text`.
    bool task = false;
};
}  // namespace haniya::script
