#pragma once
// What can be played: tracks that gen.track packed, sounds of the engine, and samples that a script put.
#include "Decoder.hpp"
#include <atomic>
#include <condition_variable>
#include <map>
#include <mutex>
#include <string>
#include <thread>

namespace audio {
struct Loop {
    std::uint64_t first = 0, last = 0;  // It goes on at first instead of playing last; without a loop both are 0.
};

// The head of the data of gen.track; the MP3 entries and the file follow.
struct Head {
    char magic[8] = {'h', 'n', 't', 'r', 'a', 'c', 'k', '1'};
    Codec codec{};
    std::uint32_t rate = 0;
    std::uint64_t frames = 0;
    Loop loop;
    float gain = 1, loudness = 0, peak = 0;  // LUFS and the highest sample, before the gain.
    std::uint32_t entries = 0;
};
static_assert(sizeof(Head) == 56);

// Nothing here changes while it plays.
struct Track {
    std::string key;
    std::uint64_t version = 0;
    std::uint32_t rate = 48000;
    std::uint64_t frames = 0;  // 0 for one that is written while it plays.
    Loop loop;
    float gain = 1;
    // One of three.
    std::string_view file;     // Compressed, with
    Codec codec{};
    std::span<const Entry> entries;
    const float* samples = nullptr;  // or in the clear, in the channels of its maker,
    std::uint32_t channels = 2;
    struct Live;
    std::shared_ptr<Live> live;      // or written while it plays.

    HaniyaHeld held{};         // Of the engine; keeps file or samples.
    std::vector<float> own;    // Of a script.
    Track() = default;
    Track(const Track&) = delete;
    Track& operator=(const Track&) = delete;
    ~Track() { if (held.release) held.release(held.content); }
    double seconds() const { return double(frames) / rate; }
};
struct Track::Live {
    std::mutex lock;
    std::vector<float> waiting;  // Left and right in turn.
    std::uint64_t all = 0;       // Frames that came so far.
    bool ended = false;
};

const Head& headOf(std::string_view data, const std::string& key);  // Throws when it is no track.
void fill(Track& t, std::string_view data);                          // From the data of gen.track.

// One playing of a track. Samples in the clear are read where they are; everything else is decoded ahead of what is heard, on
// another thread, by a single writer for a single reader.
class Stream {
public:
    Stream(std::shared_ptr<const Track> track, bool loops, std::uint64_t from);
    // Decodes until so many frames wait. From any thread.
    void fill(std::size_t wanted);
    void loops(bool on) { loops_.store(on, std::memory_order_relaxed); }
    const Track& track() const { return *track_; }

    // For the reader. The frame that is so many behind the next one; false when it is not there yet, or there is none.
    bool peek(std::size_t ahead, float& left, float& right) const;
    void take(std::size_t frames);
    bool over() const;                        // Nothing comes behind what waits.
    bool begun() const;                       // Enough is there to start.
    std::uint64_t place() const { return place_; }  // In the track, of the next frame.

    static constexpr std::size_t kRoom = 1 << 15;  // Frames, over half a second.
    static constexpr std::size_t kStart = 1 << 12;

private:
    std::size_t waiting() const { return std::size_t(written_.load(std::memory_order_acquire) - read_.load(std::memory_order_acquire)); }
    std::uint64_t end(bool loops) const { return loops && track_->loop.last ? track_->loop.last : track_->frames; }
    std::size_t source(float* out, std::size_t frames);

    std::shared_ptr<const Track> track_;
    std::unique_ptr<Decoder> decoder_;
    std::vector<float> ring_;
    std::atomic<std::uint64_t> written_ = 0, read_ = 0;
    std::atomic<bool> loops_, over_ = false;
    std::uint64_t at_;     // Of the track, for what is decoded next.
    std::uint64_t place_;
    // Where the writer went back to the start of the loop. The reader follows.
    struct Turn { std::uint64_t count, to; };
    static constexpr std::size_t kTurns = 256;
    Turn turns_[kTurns];
    std::atomic<std::uint32_t> turned_ = 0, followed_ = 0;
    std::mutex filling_;
};

// Fills the streams that play.
class Filler {
public:
    Filler();
    ~Filler();
    void add(std::shared_ptr<Stream> stream);
    void hurry() { came_.notify_one(); }

private:
    void work();
    std::mutex lock_;
    std::condition_variable came_;
    std::vector<std::weak_ptr<Stream>> streams_;
    bool ends_ = false;
    std::thread thread_;
};
}
