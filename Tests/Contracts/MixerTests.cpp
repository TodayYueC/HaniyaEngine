// The mixer without a device: levels, resampling, loops, fades, buses, stealing and the limiter.
#include <haniya/systems/Mixer.hpp>
#include <cmath>
#include <cstdio>
#include <numbers>
#include <stdexcept>
#include <string>

using namespace haniya::systems;

namespace {
#define CHECK(...) do { if (!(__VA_ARGS__)) throw std::runtime_error(std::string(#__VA_ARGS__) + " @ line " + std::to_string(__LINE__)); } while (false)

SoundClip constant(float value, std::size_t frames, std::uint32_t rate = 48000) { return {rate, 1, {}, std::vector<float>(frames, value)}; }
AudioCue cue(std::string name, std::uint64_t id, float gain = 1) {
    AudioCue c{{0}, std::move(name), {}, gain, 0};
    c.ids = {id};
    return c;
}
std::vector<float> mix(Mixer& mixer, std::size_t frames) {
    std::vector<float> out(frames * 2);
    mixer.mix(out);
    return out;
}
bool near(float a, float b, float tolerance = 1e-3f) { return std::abs(a - b) <= tolerance; }
const float centre = std::sqrt(.5f);  // Equal-power pan at 0.

// Frequency from upward zero crossings of the left channel.
double pitch(const std::vector<float>& samples) {
    int crossings = 0;
    std::size_t first = 0, last = 0;
    for (std::size_t i = 1; i < samples.size() / 2; ++i)
        if (samples[2 * i - 2] < 0 && samples[2 * i] >= 0) {
            if (!crossings++) first = i;
            last = i;
        }
    return (crossings - 1) * 48000.0 / double(last - first);
}

void levels() {
    Mixer mixer(4);
    mixer.add("one", constant(.5f, 100));
    mixer.play(cue("one", 1));
    auto out = mix(mixer, 200);
    CHECK(near(out[0], .5f * centre) && near(out[1], .5f * centre) && near(out[2 * 99], .5f * centre) && out[2 * 100] == 0);
    CHECK(mixer.stats().active == 0 && mixer.stats().started == 1);
    auto left = cue("one", 2);
    left.pan = -1;
    mixer.play(left);
    out = mix(mixer, 10);
    CHECK(near(out[0], .5f) && near(out[1], 0));
}

void resampling() {
    SoundClip tone{44100, 1, {}, {}};
    for (int i = 0; i < 44100; ++i) tone.pcm.push_back(.5f * std::sin(2 * std::numbers::pi_v<float> * 441 * float(i) / 44100));
    Mixer mixer(1);
    mixer.add("tone", std::move(tone));
    mixer.play(cue("tone", 1));
    CHECK(std::abs(pitch(mix(mixer, 24000)) - 441) < 1);
    SoundControl octave{SoundControl::Kind::Set, 1};
    octave.rate = 2.0f;
    mixer.control(octave);
    CHECK(std::abs(pitch(mix(mixer, 9000)) - 882) < 2);
}

void controls() {
    Mixer mixer(4);
    mixer.add("bed", constant(.4f, 480));
    auto loop = cue("bed", 7);
    loop.loop = true;
    loop.fadeIn = .1f;
    mixer.play(loop);
    auto out = mix(mixer, 9600);  // 20 times the clip.
    CHECK(near(out[2 * 2400], .2f * centre, .002f) && near(out[2 * 9599], .4f * centre));
    mixer.control({SoundControl::Kind::Pause, 7});
    (void)mix(mixer, 480);
    CHECK(mix(mixer, 100)[50] == 0 && mixer.stats().active == 1);
    mixer.control({SoundControl::Kind::Resume, 7});
    (void)mix(mixer, 480);
    CHECK(near(mix(mixer, 100)[50], .4f * centre));
    SoundControl fade{SoundControl::Kind::Set, 7};
    fade.gain = 0.f;
    fade.fade = .1f;
    mixer.control(fade);
    CHECK(near(mix(mixer, 4800)[2 * 2400], .2f * centre, .002f) && mix(mixer, 10)[0] == 0);
    CHECK(mixer.stats().active == 1);  // Silent is not stopped.
    SoundControl stop{SoundControl::Kind::Stop, 7};
    stop.fade = .01f;
    mixer.control(stop);
    (void)mix(mixer, 960);
    CHECK(mixer.stats().active == 0);
    mixer.control(stop);  // A sound that ended ignores later changes.
}

void buses() {
    Mixer mixer(4);
    mixer.add("bed", constant(.4f, 480));
    auto music = cue("bed", 1), effect = cue("bed", 2);
    music.loop = effect.loop = true;
    music.bus = "music";
    SoundControl half{SoundControl::Kind::Bus};
    half.bus = "music";
    half.gain = .5f;
    mixer.control(half);  // Before anything plays on it.
    mixer.play(music);
    mixer.play(effect);
    CHECK(near(mix(mixer, 10)[0], (.2f + .4f) * centre));
    SoundControl hold{SoundControl::Kind::Bus};
    hold.bus = "music";
    hold.paused = true;
    mixer.control(hold);
    (void)mix(mixer, 480);
    CHECK(near(mix(mixer, 10)[0], .4f * centre));
    SoundControl master{SoundControl::Kind::Bus};
    master.bus = "master";
    master.gain = 0.f;
    mixer.control(master);
    CHECK(mix(mixer, 10)[0] == 0);
}

void stealing() {
    Mixer mixer(2);
    mixer.add("bed", constant(.1f, 48000));
    auto important = cue("bed", 1, .5f), quiet = cue("bed", 2, .2f), loud = cue("bed", 3, .9f), minor = cue("bed", 4, 1);
    important.priority = 5;
    minor.priority = -1;
    mixer.play(important);
    mixer.play(quiet);
    mixer.play(loud);  // Takes the quiet one's voice.
    CHECK(mixer.stats().stolen == 1 && mixer.stats().active == 2);
    CHECK(near(mix(mixer, 10)[0], (.05f + .09f) * centre));
    mixer.play(minor);  // Matters less than both.
    CHECK(mixer.stats().refused == 1);

    Mixer crowd(200);  // The old fixed count was 32.
    crowd.add("bed", constant(.001f, 48000));
    for (int i = 0; i < 200; ++i) crowd.play(cue("bed", std::uint64_t(i + 1)));
    CHECK(crowd.stats().active == 200 && near(mix(crowd, 10)[0], .2f * centre));
}

void limiting() {
    Mixer mixer(8);
    mixer.add("bed", constant(1, 48000));
    mixer.play(cue("bed", 1, 4));
    const auto out = mix(mixer, 4800);
    for (const float v : out) CHECK(std::abs(v) <= 1);
    CHECK(near(out[0], 1) && mixer.stats().limiterGain < .4f);
    mixer.control({SoundControl::Kind::Stop, 1});
    (void)mix(mixer, 48000 / 2);
    CHECK(mixer.stats().limiterGain == 1);
}
}  // namespace

int main() {
    try {
        levels();
        resampling();
        controls();
        buses();
        stealing();
        limiting();
        std::puts("mixer tests passed");
        return 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "FAILED: %s\n", e.what());
        return 1;
    }
}
