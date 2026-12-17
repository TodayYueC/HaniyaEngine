#pragma once
// Short-SFX SDL3 playback for v2 player. Silently mutes without crashing if no audio device exists.
#include <array>
#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <string_view>
#include <vector>

struct SDL_AudioStream;

namespace haniya {

class V2SdlAudio {
public:
    V2SdlAudio(const std::filesystem::path& projectRoot, const std::map<std::string, std::string>& sounds);
    ~V2SdlAudio();
    V2SdlAudio(const V2SdlAudio&) = delete;
    V2SdlAudio& operator=(const V2SdlAudio&) = delete;

    bool available() const noexcept { return stream_ != nullptr; }
    void trigger(std::string_view cue, float gain = 1.0f, float pan = 0.0f);
    void tick();

private:
    struct Voice {
        const std::vector<std::int16_t>* clip{};
        std::size_t cursor{};
        float left{}, right{};
    };

    void close();
    void unavailable();

    std::map<std::string, std::vector<std::int16_t>, std::less<>> clips_;
    std::array<Voice, 32> voices_{};
    std::size_t nextVoice_{};
    SDL_AudioStream* stream_{};
    bool initialized_{false};
};

}  // namespace haniya
