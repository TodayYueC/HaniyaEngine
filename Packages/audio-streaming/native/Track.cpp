#include "Track.hpp"
#include <algorithm>
#include <chrono>
#include <cstring>

namespace audio {
const Head& headOf(std::string_view data, const std::string& key) {
    const auto& head = *reinterpret_cast<const Head*>(data.data());
    if (data.size() < sizeof(Head) || std::memcmp(head.magic, Head{}.magic, 8) != 0 || data.size() < sizeof(Head) + head.entries * sizeof(Entry))
        wrong(key + " is no track; audio.track makes them");
    return head;
}
void fill(Track& t, std::string_view data) {
    const auto& h = headOf(data, t.key);
    t.rate = h.rate, t.frames = h.frames, t.loop = h.loop, t.gain = h.gain, t.codec = h.codec;
    t.entries = {reinterpret_cast<const Entry*>(data.data() + sizeof(Head)), h.entries};
    t.file = data.substr(sizeof(Head) + h.entries * sizeof(Entry));
}

Stream::Stream(std::shared_ptr<const Track> track, bool loops, std::uint64_t from) : track_(std::move(track)), loops_(loops), at_(from), place_(from) {
    if (!track_->samples) ring_.resize(kRoom * 2);
}

std::size_t Stream::source(float* out, std::size_t frames) {
    const auto& t = *track_;
    if (t.live) {
        std::lock_guard guard(t.live->lock);
        auto& w = t.live->waiting;
        const auto n = std::min(frames, w.size() / 2);
        std::copy_n(w.begin(), n * 2, out);
        w.erase(w.begin(), w.begin() + std::ptrdiff_t(n * 2));
        if (!n && t.live->ended) over_.store(true, std::memory_order_release);
        return n;
    }
    if (!decoder_) {
        decoder_ = open(t.codec, t.file, t.entries);
        if (at_) decoder_->seek(at_);
    }
    if (const auto got = decoder_->read(out, frames)) return got;
    std::fill_n(out, frames * 2, 0.f);  // gen.track counted the frames, so this is only for a file that says different things about itself.
    return frames;
}

void Stream::fill(std::size_t wanted) {
    if (track_->samples) return;
    std::lock_guard guard(filling_);
    wanted = std::min(wanted, kRoom);
    // It shall not loop any more, but what waits goes round already: take that back, unless it is about to be heard.
    if (const auto followed = followed_.load(std::memory_order_acquire); followed != turned_.load(std::memory_order_relaxed) && !loops_.load(std::memory_order_relaxed)) {
        const auto turn = turns_[followed % kTurns].count;
        if (turn > read_.load(std::memory_order_acquire) + kStart * 2) {
            turned_.store(followed, std::memory_order_release), written_.store(turn, std::memory_order_release);
            at_ = end(true);
            if (decoder_) decoder_->seek(at_);
        }
    }
    while (!over_.load(std::memory_order_relaxed) && waiting() < wanted) {
        const auto written = written_.load(std::memory_order_relaxed);
        const auto place = written % kRoom;
        std::uint64_t most = std::min<std::uint64_t>({wanted - waiting(), kRoom - place, 4096});
        if (!track_->live) {
            const bool loops = loops_.load(std::memory_order_relaxed);
            const auto last = end(loops);
            if (at_ >= last) {
                if (!loops || last <= track_->loop.first) {
                    over_.store(true, std::memory_order_release);
                    return;
                }
                const auto turned = turned_.load(std::memory_order_relaxed);
                if (turned - followed_.load(std::memory_order_acquire) == kTurns) return;
                at_ = track_->loop.first;
                if (decoder_) decoder_->seek(at_);
                turns_[turned % kTurns] = {written, at_};
                turned_.store(turned + 1, std::memory_order_release);
                continue;
            }
            most = std::min(most, last - at_);
        }
        const auto got = source(&ring_[place * 2], std::size_t(most));
        if (!got) return;
        at_ += got;
        written_.store(written + got, std::memory_order_release);
    }
}

bool Stream::peek(std::size_t ahead, float& left, float& right) const {
    const auto& t = *track_;
    if (t.samples) {
        const bool loops = loops_.load(std::memory_order_relaxed);
        const auto last = end(loops);
        auto at = place_ + ahead;
        if (at >= last) {
            if (!loops || last <= t.loop.first) return false;
            at = t.loop.first + (at - last) % (last - t.loop.first);
        }
        const float* in = t.samples + at * t.channels;
        left = in[0], right = in[t.channels > 1];
        return true;
    }
    const auto at = read_.load(std::memory_order_relaxed) + ahead;
    if (at >= written_.load(std::memory_order_acquire)) return false;
    const auto i = (at % kRoom) * 2;
    left = ring_[i], right = ring_[i + 1];
    return true;
}

void Stream::take(std::size_t frames) {
    place_ += frames;
    if (track_->samples) {
        const bool loops = loops_.load(std::memory_order_relaxed);
        const auto last = end(loops), first = track_->loop.first;
        if (place_ >= last && loops && last > first) place_ = first + (place_ - last) % (last - first);
        return;
    }
    const auto read = read_.load(std::memory_order_relaxed) + frames;
    auto followed = followed_.load(std::memory_order_relaxed);
    for (; followed != turned_.load(std::memory_order_acquire) && turns_[followed % kTurns].count <= read; ++followed) place_ = turns_[followed % kTurns].to + (read - turns_[followed % kTurns].count);
    followed_.store(followed, std::memory_order_release);
    read_.store(read, std::memory_order_release);
}

bool Stream::over() const {
    if (!track_->samples) return over_.load(std::memory_order_acquire) && !waiting();
    const bool loops = loops_.load(std::memory_order_relaxed);
    return place_ >= track_->frames || (loops && end(true) <= track_->loop.first);
}
bool Stream::begun() const { return track_->samples || over_.load(std::memory_order_acquire) || waiting() >= kStart || track_->live; }

Filler::Filler() : thread_([this] { work(); }) {}
Filler::~Filler() {
    {
        std::lock_guard guard(lock_);
        ends_ = true;
    }
    came_.notify_one();
    thread_.join();
}
void Filler::add(std::shared_ptr<Stream> stream) {
    {
        std::lock_guard guard(lock_);
        streams_.push_back(stream);
    }
    came_.notify_one();
}
void Filler::work() {
    std::vector<std::shared_ptr<Stream>> now;
    std::unique_lock guard(lock_);
    while (!ends_) {
        now.clear();
        std::erase_if(streams_, [&](const auto& weak) {
            auto stream = weak.lock();
            if (!stream) return true;
            now.push_back(std::move(stream));
            return false;
        });
        guard.unlock();
        // The start of each first, so that those that begin together can.
        for (const auto amount : {Stream::kStart, Stream::kRoom})
            for (const auto& stream : now) stream->fill(amount);
        const bool any = !now.empty();
        now.clear();
        guard.lock();
        if (any) came_.wait_for(guard, std::chrono::milliseconds(20));
        else if (streams_.empty() && !ends_) came_.wait(guard);
    }
}
}
