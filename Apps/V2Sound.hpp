#pragma once
#include <haniya/ext_abi.h>
#include <haniya/import/Import.hpp>
#include <haniya/runtime/Session.hpp>
#include <haniya/systems/Mixer.hpp>

namespace haniya {
// What the mixer plays for a decoded sound. Samples are shared unless channels have to be folded.
inline systems::SoundClip clipOf(const std::shared_ptr<const content::SoundAsset>& sound) {
    systems::SoundClip clip;
    clip.rate = sound->sampleRate;
    clip.channels = std::min(sound->channels, 2u);
    clip.loop = sound->loop;
    if (sound->channels > 2) clip.pcm = importers::stereo(*sound);
    else clip.shared = {sound, &sound->samples};
    return clip;
}

// Everything a session says about sound goes to the mixer, which has to outlive it.
inline void connect(runtime::HostCallbacks& callbacks, systems::Mixer& mixer) {
    callbacks.addSound = [&mixer](const std::string& name, const auto& sound) { sound ? mixer.add(name, clipOf(sound)) : mixer.remove(name); };
    callbacks.onAudioCue = [&mixer](const systems::AudioCue& cue) { mixer.play(cue); };
    callbacks.onSoundControl = [&mixer](const systems::SoundControl& control) { mixer.control(control); };
    callbacks.addMixer = [&mixer](const extensions::Mixing& of) {
        return mixer.attach([of](const systems::MixBlock& block) {
            HaniyaMixBlock out{sizeof(HaniyaMixBlock), std::uint32_t(block.stage), block.rate, block.frames, block.patient, nullptr, const_cast<systems::MixBlock*>(&block)};
            out.bus = [](void* ctx, const char* name, HaniyaBusState* state) {
                const auto bus = static_cast<const systems::MixBlock*>(ctx)->bus(name ? name : "");
                if (state) *state = {bus.gain, bus.halted};
                return bus.samples;
            };
            of.mix(of.user, &out);
        });
    };
    callbacks.feedSound = [&mixer](script::SoundFeed feed) {
        using Kind = script::SoundFeed::Kind;
        const auto name = script::madeSound(feed.id);
        switch (feed.kind) {
        case Kind::Make: {
            systems::SoundClip clip;
            clip.rate = feed.rate;
            clip.channels = feed.channels;
            clip.pcm = std::move(feed.samples);
            mixer.add(name, std::move(clip));
            break;
        }
        case Kind::Open: mixer.open(name, feed.rate, feed.channels); break;
        case Kind::Write: mixer.feed(name, feed.samples); break;
        case Kind::End: mixer.end(name); break;
        case Kind::Release: mixer.remove(name); break;
        }
    };
    callbacks.soundLevels = [&mixer] {
        std::vector<std::pair<std::uint64_t, std::size_t>> out;
        for (const auto& [name, frames] : mixer.levels()) out.emplace_back(std::stoull(name.substr(name.find('/') + 1)), frames);
        return out;
    };
}
}
