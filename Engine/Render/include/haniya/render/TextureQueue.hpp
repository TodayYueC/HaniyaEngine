#pragma once
#include <haniya/render/Resources.hpp>
#include <cstddef>
#include <functional>
#include <optional>
#include <stop_token>

namespace haniya::render {
// One owner thread, one serial CPU reader. No resource handles are published here.
class TextureQueue {
public:
    struct Limits {
        std::size_t batches = 4, pixelBytes = 256u << 20, indicesPerBatch = 1024;
        // Overlap filtering the first half with reading the second. Prepare must
        // then be safe on distinct textures; the source reader stays serial.
        bool parallelFilter = false;
    };
    // Check remainingBytes BEFORE allocating pixels. Decoder scratch is caller-owned.
    // Throw on read failure. Do not call queue methods from the reader or stop callbacks.
    using Reader = std::function<TextureData(std::uint64_t version, std::size_t index,
                                             std::size_t remainingBytes, std::stop_token)>;
    using Prepare = std::function<Status(TextureData&)>;
    enum class Submit { Accepted, Busy, Stale, Invalid, Exhausted, Closed };
    enum class Failure { None, Read, InvalidTexture, Exhausted };
    struct Batch {
        std::uint64_t version{};
        std::vector<std::size_t> indices;
        std::vector<TextureData> textures; // Same order as indices; empty on any failure.
        Failure failure{};
        std::uint64_t digest{}; // Fast content fingerprint in request order, not an integrity check.
        double readerMs{}; // Time in the supplied reader, excluding validation and fingerprinting.
        double prepareMs{}; // Worker elapsed time, including reads, excluding queue wait.
    };
    struct Stats {
        std::size_t outstanding{}, ready{}, reservedBytes{}, peakBatches{}, peakBytes{};
        double retirementMs{};
    };

    TextureQueue(Limits limits, Reader reader, Prepare prepare = {});
    ~TextureQueue();
    TextureQueue(const TextureQueue&) = delete;
    TextureQueue& operator=(const TextureQueue&) = delete;

    // Positive, strictly increasing versions. Rejections consume no version. Busy is
    // transient; a request exceeding an empty queue's limits can never fit as-is.
    [[nodiscard]] Submit submit(std::uint64_t version, std::span<const std::size_t> indices,
                                std::size_t pixelBytes);
    // FIFO, no coalescing. Pending, decoding and completed batches all hold their
    // reservation until taken or discarded. Taken results belong to the caller,
    // who must also check version at the eventual point of publication.
    [[nodiscard]] std::optional<Batch> tryTake();
    // Explicit end-of-stream drain. Never use in the ordinary frame loop.
    [[nodiscard]] std::optional<Batch> waitTake();
    Stats stats() const;
    // Drop CPU references on the reader thread after the old snapshot has retired.
    // The same pixel budget applies. Under pressure release synchronously instead.
    void retire(std::vector<std::shared_ptr<const TextureData>> textures);
    // Permanently discard versions <= version. A running reader retains its
    // reservation until it returns, even if it ignores the stop request.
    void cancelThrough(std::uint64_t version);
    // Discard outstanding work and join. Drain with tryTake first to keep results.
    void close();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

class DeviceCache;

// Owner-thread counterpart. The resource transaction is private to this batch;
// dropping the batch before commit rolls it back. Stage at most budget bytes
// per call, then use the host's upload fence before publishing at a step boundary.
class TextureReplacement {
public:
    TextureReplacement(Resources& resources, TextureQueue::Batch batch);
    [[nodiscard]] Status stage(DeviceCache& cache, std::size_t budget);
    bool staged() const { return !failed_ && !handles_.empty() && handles_.size() == batch_.indices.size(); }
    std::uint64_t version() const { return batch_.version; }
    std::span<const std::size_t> indices() const { return batch_.indices; }
    std::span<const TextureHandle> handles() const { return handles_; }
    Result<MaterialHandle> material(MaterialData data);
    [[nodiscard]] Status publish(std::uint64_t& lastPublished, bool deviceReady);

private:
    Resources& resources_;
    Resources::Transaction transaction_;
    TextureQueue::Batch batch_;
    std::vector<TextureHandle> handles_;
    bool failed_{};
};
} // namespace haniya::render
