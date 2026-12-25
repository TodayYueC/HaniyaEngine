#pragma once
// What is heard: plays what the game asks for, on the thread of the sound output. The game only leaves messages here.
#include "Effects.hpp"
#include "Track.hpp"
#include <iterator>
#include <map>
#include <optional>

namespace audio {
// How a sound arrives at the ears.
struct Aim {
    float left = 0.70710678f, right = 0.70710678f;  // Gains, that of the sound included.
    float together = 0;                   // How much both sides become one, as for something with a place.
    float cut = 24000;                    // Low-pass, in Hz.
    float rate = 1;
    float send = 0;                       // To the rooms, before the bus.
    float later[2]{};                     // Seconds that a side hears it later than the other,
    float shade[2]{1, 1};                 // and what is left of the high ones there; both only for headphones.
    bool operator==(const Aim&) const = default;
};

struct Start {
    std::uint64_t id = 0;                 // One that plays already is replaced.
    std::shared_ptr<Stream> stream;
    std::string bus;
    Aim aim;
    float fade = 0;                       // Seconds until it is all there.
    double wait = 0;                      // Seconds until it begins, or
    std::uint64_t after = 0;              // when that one
    std::uint64_t at = 0;                 // comes to this frame of its track, or to its end when 0.
    std::uint64_t group = 0;              // Those of the same step begin together.
};
struct Stop { std::uint64_t id; float fade; };
struct Tune {
    std::uint64_t id;
    Aim aim;
    double seconds;                       // In its track, where the game thinks that it is.
    bool paused, loops;
};
struct RoomSound { ReverbSettings settings; float level = 0; };
constexpr std::size_t kRooms = 2;

struct Message {
    std::vector<Start> starts;
    std::vector<Stop> stops;
    std::vector<Tune> tunes;              // Of all that play; the last message counts.
    std::map<std::string, std::vector<EffectSettings>> buses;  // Those that changed.
    std::optional<std::array<RoomSound, kRooms>> rooms;
    float step = 1.f / 60;                // Seconds until the next one.
    bool silence = false;                 // Before all of that everything stops.
};

class Player {
public:
    explicit Player(Filler& filler) : filler_(filler) {}
    void send(Message&& m);
    void mix(const HaniyaMixBlock& block);
    std::size_t playing() const { return playing_.load(); }
    std::uint64_t starved() const { return starved_.load(); }  // Times that something was not decoded in time.

private:
    struct Voice {
        Start of;
        bool waits = true, paused = false, stops = false, starving = false;
        double part = 0;                  // Between the last frame and the next.
        float before[2]{};                // The frame before the last,
        float last[2]{};                  // and the last.
        float low[2]{}, lower[2]{};       // Of the low-pass.
        float shade[2]{}, ear[2]{};
        std::vector<float> delay;         // For later[].
        std::uint32_t delayAt = 0;
        Glide envelope{1}, left, right, together, cut, rate, send, later[2], shades[2];
        double drift = 1;
        std::int64_t from = 0;            // Frame of this block where it begins.
        bool leads = false;               // Others wait for it.
    };
    struct Chain {
        std::vector<EffectSettings> settings;
        std::vector<std::unique_ptr<Effect>> effects;
        std::vector<std::unique_ptr<Effect>> old;  // Until the new ones have taken over.
        std::vector<EffectSettings> oldSettings;
        Glide mix{1};
    };
    struct Bus { float* samples; HaniyaBusState state; };
    void take();
    void begin(Start&& s);
    void tune(Voice& v, const Aim& aim, float frames);
    void release();                       // Those that waited for each other and are ready.
    void voices(const HaniyaMixBlock& block);
    bool render(Voice& v, const HaniyaMixBlock& block, Bus bus);  // False when it is over.
    void follow(const Voice& v, std::uint64_t before, std::uint64_t after, std::int64_t frame, bool ended);
    void change(const std::string& bus, std::vector<EffectSettings>&& to);
    void effects(const HaniyaMixBlock& block, Chain& chain, float* samples);
    void rooms(const HaniyaMixBlock& block);
    float cutOf(float hz) const { return 1 - std::exp(-2 * kPi * hz / rate_); }

    Filler& filler_;
    std::mutex lock_;
    Message waiting_, now_;
    float rate_ = 48000;
    std::uint32_t frames_ = 0;
    std::vector<std::unique_ptr<Voice>> voices_;  // Older ones first.
    std::map<std::string, Chain> chains_;
    std::vector<float> send_, copy_;
    struct Hall { std::unique_ptr<Reverb> reverb; Glide level; ReverbSettings settings; };
    std::array<Hall, kRooms> halls_;
    float quiet_ = 0;                     // Seconds since the rooms got something.
    std::atomic<std::size_t> playing_ = 0;
    std::atomic<std::uint64_t> starved_ = 0;
};
}
