#pragma once
// Plays a systems::Mixer on the default output. A machine without an audio output plays nothing
// and carries on: with `pass` the sounds take their time all the same, until there is one.
// SDL moves to another output by itself when the one in use goes away.
#include <haniya/systems/Mixer.hpp>
#include <memory>
#include <vector>

struct SDL_AudioStream;

namespace haniya {

class V2SdlAudio {
public:
    static std::unique_ptr<V2SdlAudio> create(std::uint32_t voices = 256);

    ~V2SdlAudio();
    V2SdlAudio(const V2SdlAudio&) = delete;
    V2SdlAudio& operator=(const V2SdlAudio&) = delete;

    bool available() const noexcept { return stream_ != nullptr; }
    systems::Mixer& mixer() noexcept { return mixer_; }
    const systems::Mixer& mixer() const noexcept { return mixer_; }
    void pass(double seconds);  // Since the last call.

private:
    explicit V2SdlAudio(std::uint32_t voices) : mixer_(voices) {}
    // On SDL's audio thread, whenever the device needs more samples.
    static void feed(void* self, SDL_AudioStream* stream, int needed, int total);
    bool open();
    void close();

    systems::Mixer mixer_;
    std::vector<float> block_;
    double owed_{};  // Frames that no output took.
    double waited_{};  // Seconds since an output was looked for.
    SDL_AudioStream* stream_{};
    bool initialized_{false};
};

}  // namespace haniya
