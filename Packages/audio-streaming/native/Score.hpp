#pragma once
// What the game knows of its sounds: which play, where they are and how far. It counts in steps of the game, so that it is the same
// on every computer; the Player follows.
#include "Player.hpp"
#include <haniya/ext_save.hpp>
#include <limits>

namespace audio {
using Entity = std::uint64_t;

struct V3 {
    float x = 0, y = 0, z = 0;
    V3 operator+(V3 o) const { return {x + o.x, y + o.y, z + o.z}; }
    V3 operator-(V3 o) const { return {x - o.x, y - o.y, z - o.z}; }
    V3 operator*(float s) const { return {x * s, y * s, z * s}; }
};
inline float dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline float length(V3 a) { return std::sqrt(dot(a, a)); }
struct Quat {
    float x = 0, y = 0, z = 0, w = 1;
    V3 turn(V3 v) const {
        const V3 u{x, y, z}, t{2 * (u.y * v.z - u.z * v.y), 2 * (u.z * v.x - u.x * v.z), 2 * (u.x * v.y - u.y * v.x)};
        return v + t * w + V3{u.y * t.z - u.z * t.y, u.z * t.x - u.x * t.z, u.x * t.y - u.y * t.x};
    }
    V3 back(V3 v) const { return Quat{-x, -y, -z, w}.turn(v); }
};

// Moves to its target in some seconds of the game.
struct Fade {
    float now = 1, to = 1, left = 0;
    void set(float next, float seconds) { to = next, left = seconds; if (seconds <= 0) now = next; }
    void pass(float dt) {
        if (left <= dt) now = to, left = 0;
        else now += (to - now) * dt / left, left -= dt;
    }
};

enum class Place : std::uint8_t { Flat, At, On };
enum class Curve : std::uint8_t { Natural, Linear, None };

// How it is heard; numbers in the order in which src/index.ts sends them.
struct Manner {
    float near = 1, far = 60, spread = 0, inner = 2 * kPi, outer = 2 * kPi, outside = 0, doppler = 1, air = 1, reverb = 1;
    Curve curve = Curve::Natural;
    std::int32_t priority = 0;
};

struct Sound {
    std::uint64_t id = 0;
    std::string key, bus;
    Entity entity = 0;            // Where it is, with Place::On.
    Entity speaker = 0;           // Whose Speaker it is.
    Place place = Place::Flat;
    V3 at, velocity;
    Quat turned;
    bool known = false;           // at is of an earlier step.
    Manner how;
    Fade gain, rate, pan{0, 0, 0}, muffled{0, 0, 0};
    bool loops = false, paused = false;
    bool asks = false;            // Nobody said whether it loops; its track does.
    double seconds = 0;           // In its track; below 0 until it begins.
    std::uint64_t after = 0;      // Begins when that one comes to `mark` or, when that is not above 0, to its end.
    double mark = 0;
    float fadeIn = 0;
    // Not saved:
    std::shared_ptr<const Track> track;
    bool real = false;            // The player has it.
    float loud = 0;               // At the ears.
    float away = 0;
    float doppler = 1;
    Aim aim;
};

struct Ears {
    bool there = false, flat = false;  // Flat for an orthographic camera: how deep something is does not matter.
    float height = 10;                 // What that camera shows.
    V3 at, velocity;
    Quat turned;
};

struct SpeakerColumn { enum : std::size_t { Sound, Playing, Loop, Gain, Rate, Bus, Near, Far, Curve, Spread, Inner, Outer, Outside, Doppler, Air, Reverb, Muffled, Priority }; };
struct RoomColumn { enum : std::size_t { Size, Decay, Damping, Scale, Before, Level, Edge }; };

struct Options {
    std::uint32_t voices = 64;  // As many are heard at the same time, the loudest first.
    bool headphones = false;
    float fast = 343;           // Of sound, metres in a second.
};

class Score {
public:
    explicit Score(const HaniyaHostApi* api);
    haniya::ext::Host host;
    Filler filler;
    Player player{filler};
    Options options;
    std::map<std::uint64_t, Sound> sounds;
    std::map<std::string, bool, std::less<>> paused;  // Buses.
    std::map<std::string, std::shared_ptr<const Track>, std::less<>> put;  // By scripts.
    Ears ears;
    std::uint64_t next = 1;

    void ready(const HaniyaSystemCtx* ctx);  // Begins a step.
    void step(const HaniyaSystemCtx* ctx);   // Ends it.
    std::uint64_t play(Sound s);
    Sound* find(std::uint64_t id) { const auto at = sounds.find(id); return at == sounds.end() ? nullptr : &at->second; }
    void stop(std::uint64_t id, float fade);
    void seek(Sound& s, double seconds);
    void bus(const std::string& name, std::vector<EffectSettings> effects);

    std::string save(std::vector<Entity>& entities);
    void restore(std::string_view bytes, std::vector<Entity> entities);

    struct Answers { std::vector<double> numbers; std::vector<std::uint64_t> ids; std::vector<Entity> entities; std::string text; } answers;

private:
    std::shared_ptr<const Track> track(const HaniyaSystemCtx* ctx, const std::string& key);
    void speakers(const HaniyaSystemCtx* ctx);
    void listen(const HaniyaSystemCtx* ctx, float dt);
    void places(const HaniyaSystemCtx* ctx, float dt);
    void pass(const HaniyaSystemCtx* ctx, float dt);  // Time.
    void back();                                       // What was saved.
    void arrive(Sound& s) const;                       // Space.cpp: what of it comes to the ears.
    void rooms(const HaniyaSystemCtx* ctx);
    void choose();
    bool stands(const Sound& s) const;                 // Its bus is paused.

    haniya::ext::Table speakers_, rooms_, ears_;
    std::map<std::string, std::weak_ptr<const Track>, std::less<>> tracks_;
    std::map<std::string, std::vector<EffectSettings>> effects_;
    std::map<Entity, std::uint64_t> own_;              // Speaker -> sound.
    std::vector<Entity> ended_;                        // Speakers whose sound has ended in the last step.
    struct InRoom { Entity entity = 0; ReverbSettings settings; float level = 0; };
    std::array<InRoom, kRooms> inside_;
    Message message_;
    std::uint64_t group_ = 0;
    struct Saved { std::string bytes; std::vector<Entity> entities; };
    std::unique_ptr<Saved> restoring_;
};
}
