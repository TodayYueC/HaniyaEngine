#pragma once
#include <haniya/import/Import.hpp>
#include <haniya/systems/Mixer.hpp>

namespace haniya {
// What the mixer plays for a decoded sound. Samples are shared unless channels have to be folded.
inline systems::SoundClip clipOf(const std::shared_ptr<const content::SoundAsset>& sound) {
    systems::SoundClip clip;
    clip.rate = sound->sampleRate;
    clip.channels = std::min(sound->channels, 2u);
    if (sound->channels > 2) clip.pcm = importers::stereo(*sound);
    else clip.shared = {sound, &sound->samples};
    return clip;
}
}
