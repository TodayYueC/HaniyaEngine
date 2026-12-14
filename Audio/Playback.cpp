#include "Playback.hpp"
#include <algorithm>
#include <cstdio>

namespace haniya {
Playback::Playback(const Scene& scene, const std::filesystem::path& file)
    : bank_(scene,file), mixer_(bank_) {
    if (bank_.empty()) return;
    if (!IsAudioDeviceReady()) {
        InitAudioDevice();
        ownsDevice_ = IsAudioDeviceReady();
    }
    if (IsAudioDeviceReady()) {
        SetAudioStreamBufferSizeDefault(2*framesPerTick);
        stream_ = LoadAudioStream(sampleRate,16,2);
        SetAudioStreamBufferSizeDefault(0);
        if (IsAudioStreamValid(stream_)) {
            PlayAudioStream(stream_);
            return;
        }
    }
    std::fprintf(stderr,"Audio output unavailable; continuing without sound\n");
}

Playback::~Playback() {
    if (IsAudioStreamValid(stream_)) UnloadAudioStream(stream_);
    if (ownsDevice_) CloseAudioDevice();
}

void Playback::reset() {
    mixer_.reset();
    if (IsAudioStreamValid(stream_)) {
        StopAudioStream(stream_);
        PlayAudioStream(stream_);
    }
}

void Playback::update(const Simulation& simulation) {
    if (!IsAudioStreamValid(stream_)) return;
    const auto events = simulation.objectives().events();
    AudioBlock block;
    // Following a long hitch, advance the mix instead of accumulating audible lag.
    while (mixer_.tick() + 6 < simulation.ticks()) mixer_.render(events,block);
    while (mixer_.tick() + 2 <= simulation.ticks() && IsAudioStreamProcessed(stream_)) {
        std::array<std::int16_t,4*framesPerTick> pcm;
        for (int i = 0; i < 2; ++i) {
            mixer_.render(events,block);
            std::copy(block.begin(),block.end(),pcm.begin()+i*block.size());
        }
        UpdateAudioStream(stream_,pcm.data(),2*framesPerTick);
    }
}
}
