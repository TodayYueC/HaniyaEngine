#pragma once
// Plays a systems::Mixer on the default output. Missing or corrupt configured sounds are errors;
// a machine without an audio output plays nothing and carries on.
#include <haniya/base/Result.hpp>
#include <haniya/systems/Mixer.hpp>
#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <vector>

struct SDL_AudioStream;

namespace haniya {

class V2SdlAudio {
public:
    static base::Result<std::unique_ptr<V2SdlAudio>> create(
        const std::filesystem::path& projectRoot,
        const std::map<std::string, std::string>& sounds,
        std::uint32_t voices = 256);

    ~V2SdlAudio();
    V2SdlAudio(const V2SdlAudio&) = delete;
    V2SdlAudio& operator=(const V2SdlAudio&) = delete;

    bool available() const noexcept { return stream_ != nullptr; }
    systems::Mixer& mixer() noexcept { return mixer_; }

private:
    explicit V2SdlAudio(std::uint32_t voices) : mixer_(voices) {}
    // On SDL's audio thread, whenever the device needs more samples.
    static void feed(void* self, SDL_AudioStream* stream, int needed, int total);
    void close();

    systems::Mixer mixer_;
    std::vector<float> block_;
    SDL_AudioStream* stream_{};
    bool initialized_{false};
};

}  // namespace haniya
