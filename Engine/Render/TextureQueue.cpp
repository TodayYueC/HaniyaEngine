#include <haniya/render/TextureQueue.hpp>
#include <haniya/render/Device.hpp>
#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <future>
#include <limits>
#include <list>
#include <mutex>
#include <new>
#include <stdexcept>
#include <thread>
#include <utility>

namespace haniya::render {
struct TextureQueue::Impl {
    struct Job {
        Batch batch;
        std::size_t reservation;
        std::stop_source stop;
    };
    Limits limits;
    Reader reader;
    Prepare prepare;
    std::mutex mutex;
    std::condition_variable wake;
    // Allocate nodes only on submission. Even reporting a worker allocation
    // failure must not require another allocation.
    std::list<Job> pending, active, ready;
    std::vector<std::shared_ptr<const TextureData>> retired;
    std::size_t retirementBytes{};
    Stats stats;
    std::uint64_t last{}, discarded{};
    bool closed{};
    std::thread worker;

    Impl(Limits l, Reader r, Prepare p) : limits(l), reader(std::move(r)), prepare(std::move(p)) {
        if (!reader || !limits.batches || !limits.pixelBytes || !limits.indicesPerBatch)
            throw std::invalid_argument("invalid texture queue configuration");
        worker = std::thread([this] { run(); });
    }

    Failure decode(Job& job) noexcept {
        auto& batch = job.batch;
        auto remaining = job.reservation;
        try {
            batch.textures.resize(batch.indices.size());
            const auto split = limits.parallelFilter && prepare ? batch.indices.size()/2 : 0;
            std::future<Failure> filtered;
            const auto filter = [&](TextureData& texture) {
                const auto maxBytes = texture.pixels.capacity() + mipBytes(texture.width,texture.height);
                if (prepare(texture) || validate(texture)) return Failure::InvalidTexture;
                return texture.pixels.capacity() + texture.mipPixels.capacity() > maxBytes
                    ? Failure::Exhausted : Failure::None;
            };
            for (std::size_t n = 0; n < batch.indices.size(); ++n) {
                const auto index = batch.indices[n];
                if (job.stop.stop_requested()) break; // Discarded under lock in run().
                if (!remaining) return Failure::Exhausted;
                const auto start = std::chrono::steady_clock::now();
                auto& texture = batch.textures[n];
                texture = reader(batch.version, index, remaining, job.stop.get_token());
                batch.readerMs += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
                if (texture.pixels.capacity() > remaining) return Failure::Exhausted;
                if (validate(texture)) return Failure::InvalidTexture;
                remaining -= texture.pixels.capacity();
                const auto derived = prepare ? mipBytes(texture.width,texture.height) : texture.mipPixels.capacity();
                if (derived > remaining) return Failure::Exhausted;
                remaining -= derived;
                // Four independent lanes keep fingerprinting off the critical CPU path.
                std::uint64_t lanes[4]{index, texture.width, texture.height, texture.srgb};
                std::size_t i = 0;
                constexpr std::uint64_t prime = 1099511628211ull;
                for (; i + 32 <= texture.pixels.size(); i += 32) {
                    std::uint64_t words[4];
                    std::memcpy(words, texture.pixels.data() + i, 32);
                    for (int k = 0; k < 4; ++k) lanes[k] = (lanes[k] ^ words[k]) * prime;
                }
                for (auto lane : lanes) batch.digest = (batch.digest ^ lane) * prime;
                for (; i < texture.pixels.size(); ++i) batch.digest = (batch.digest ^ texture.pixels[i]) * prime;
                if (n + 1 == split) {
                    filtered = std::async(std::launch::async, [&, filter] {
                        for (std::size_t j = 0; j < split && !job.stop.stop_requested(); ++j)
                            if (auto error = filter(batch.textures[j]); error != Failure::None) return error;
                        return Failure::None;
                    });
                } else if (n >= split && prepare) {
                    if (auto error = filter(texture); error != Failure::None) return error;
                }
            }
            return filtered.valid() ? filtered.get() : Failure::None;
        } catch (const std::bad_alloc&) {
            return Failure::Exhausted;
        } catch (...) {
            return Failure::Read;
        }
    }

    void releaseFront(std::list<Job>& jobs) {
        stats.reservedBytes -= jobs.front().reservation;
        --stats.outstanding;
        jobs.pop_front();
    }

    void run() {
        using Clock = std::chrono::steady_clock;
        std::unique_lock lock(mutex);
        for (;;) {
            wake.wait(lock, [&] { return closed || !pending.empty() || !retired.empty(); });
            if (!retired.empty()) {
                std::vector<std::shared_ptr<const TextureData>> releasing;
                releasing.swap(retired);
                const auto bytes = std::exchange(retirementBytes, 0u);
                lock.unlock();
                const auto start = Clock::now();
                releasing.clear();
                const auto elapsed = std::chrono::duration<double, std::milli>(Clock::now()-start).count();
                lock.lock();
                stats.reservedBytes -= bytes;
                stats.retirementMs += elapsed;
                continue;
            }
            if (closed) return;
            active.splice(active.end(), pending, pending.begin());
            auto& job = active.front();
            lock.unlock();
            const auto start = Clock::now();
            job.batch.failure = decode(job);
            if (job.batch.failure != Failure::None) job.batch.textures.clear();
            job.batch.prepareMs = std::chrono::duration<double, std::milli>(Clock::now() - start).count();
            lock.lock();
            if (job.batch.version <= discarded) {
                releaseFront(active);
            } else {
                ready.splice(ready.end(), active);
                stats.ready = ready.size();
            }
            wake.notify_all();
        }
    }
};

TextureQueue::TextureQueue(Limits limits, Reader reader, Prepare prepare)
    : impl_(std::make_unique<Impl>(limits, std::move(reader), std::move(prepare))) {}

TextureQueue::~TextureQueue() { close(); }

TextureQueue::Submit TextureQueue::submit(std::uint64_t version, std::span<const std::size_t> indices,
                                          std::size_t pixelBytes) {
    auto& q = *impl_;
    std::lock_guard lock(q.mutex);
    if (q.closed) return Submit::Closed;
    if (version <= q.last) return Submit::Stale;
    if (indices.empty() || !pixelBytes) return Submit::Invalid;
    if (indices.size() > q.limits.indicesPerBatch || pixelBytes > q.limits.pixelBytes)
        return Submit::Exhausted;
    auto& s = q.stats;
    if (s.outstanding == q.limits.batches || pixelBytes > q.limits.pixelBytes - s.reservedBytes)
        return Submit::Busy;
    try {
        Batch batch;
        batch.version = version;
        batch.indices.assign(indices.begin(), indices.end());
        q.pending.push_back({std::move(batch), pixelBytes, {}});
    } catch (const std::bad_alloc&) {
        return Submit::Exhausted;
    } catch (const std::length_error&) {
        return Submit::Exhausted;
    }
    q.last = version;
    ++s.outstanding;
    s.reservedBytes += pixelBytes;
    s.peakBytes = std::max(s.peakBytes, s.reservedBytes);
    s.peakBatches = std::max(s.peakBatches, s.outstanding);
    q.wake.notify_one();
    return Submit::Accepted;
}

std::optional<TextureQueue::Batch> TextureQueue::tryTake() {
    auto& q = *impl_;
    std::lock_guard lock(q.mutex);
    if (q.ready.empty()) return std::nullopt;
    auto batch = std::move(q.ready.front().batch);
    q.releaseFront(q.ready);
    q.stats.ready = q.ready.size();
    return batch;
}

std::optional<TextureQueue::Batch> TextureQueue::waitTake() {
    auto& q = *impl_;
    std::unique_lock lock(q.mutex);
    q.wake.wait(lock, [&] { return q.closed || !q.ready.empty() || !q.stats.outstanding; });
    lock.unlock();
    return tryTake();
}

TextureQueue::Stats TextureQueue::stats() const {
    std::lock_guard lock(impl_->mutex);
    return impl_->stats;
}

void TextureQueue::retire(std::vector<std::shared_ptr<const TextureData>> textures) {
    if (textures.empty()) return;
    auto& q = *impl_;
    std::lock_guard lock(q.mutex);
    if (q.closed || !q.retired.empty()) return;
    std::size_t bytes = 0;
    for (const auto& texture : textures) {
        if (!texture) continue;
        const auto n = texture->pixels.capacity() + texture->mipPixels.capacity();
        if (n > q.limits.pixelBytes - q.stats.reservedBytes - bytes) return;
        bytes += n;
    }
    q.stats.reservedBytes += bytes;
    q.stats.peakBytes = std::max(q.stats.peakBytes, q.stats.reservedBytes);
    q.retirementBytes = bytes;
    q.retired.swap(textures);
    q.wake.notify_all();
}

void TextureQueue::cancelThrough(std::uint64_t version) {
    auto& q = *impl_;
    std::unique_lock lock(q.mutex);
    q.discarded = std::max(q.discarded, version);
    q.last = std::max(q.last, version);
    for (auto jobs : {&q.pending, &q.ready})
        while (!jobs->empty() && jobs->front().batch.version <= version)
            q.releaseFront(*jobs);
    q.stats.ready = q.ready.size();
    if (!q.active.empty() && q.active.front().batch.version <= version) {
        auto stop = q.active.front().stop;
        lock.unlock(); // request_stop may invoke application callbacks synchronously.
        stop.request_stop();
    }
}

void TextureQueue::close() {
    auto& q = *impl_;
    if (!q.worker.joinable()) return;
    {
        std::lock_guard lock(q.mutex);
        q.closed = true;
    }
    cancelThrough(std::numeric_limits<std::uint64_t>::max());
    q.wake.notify_one();
    q.worker.join();
}

TextureReplacement::TextureReplacement(Resources& resources, TextureQueue::Batch batch)
    : resources_(resources), transaction_(resources.begin()), batch_(std::move(batch)) {
    failed_ = !batch_.version || batch_.failure != TextureQueue::Failure::None || batch_.indices.empty() ||
              batch_.textures.size() != batch_.indices.size();
    if (!failed_) handles_.reserve(batch_.indices.size());
}

Status TextureReplacement::stage(DeviceCache& cache, std::size_t budget) {
    if (failed_) return Error{ErrorCode::InvalidValue, "stream", "invalid texture batch"};
    const auto initial = handles_.size();
    while (handles_.size() < batch_.indices.size()) {
        auto& texture = batch_.textures[handles_.size()];
        if (texture.bytes() > budget) {
            if (handles_.size() != initial) break;
            return Error{ErrorCode::Exhausted, "stream", "one texture exceeds the per-step upload budget"};
        }
        budget -= texture.bytes();
        auto created = transaction_.texture(std::move(texture));
        if (auto* e = std::get_if<Error>(&created)) {
            failed_ = true;
            return *e;
        }
        const auto handle = std::get<TextureHandle>(created);
        if (auto error = cache.stageTexture(resources_, handle)) {
            failed_ = true;
            return error;
        }
        handles_.push_back(handle);
    }
    return {};
}

Result<MaterialHandle> TextureReplacement::material(MaterialData data) {
    if (!staged()) return Error{ErrorCode::Locked, "stream", "texture batch not staged"};
    auto result = transaction_.material(std::move(data));
    if (std::holds_alternative<Error>(result)) failed_ = true;
    return result;
}

Status TextureReplacement::publish(std::uint64_t& lastPublished, bool deviceReady) {
    if (!staged() || !deviceReady) return Error{ErrorCode::Locked, "stream", "upload incomplete"};
    if (batch_.version <= lastPublished) return Error{ErrorCode::Conflict, "stream", "superseded texture batch"};
    if (auto error = transaction_.commit()) return error;
    lastPublished = batch_.version;
    return {};
}
} // namespace haniya::render
