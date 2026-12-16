// G04-P4: CPU preparation only. No window, device, World or filesystem.
#include <haniya/render/TextureQueue.hpp>
#include <haniya/render/Device.hpp>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <iostream>
#include <mutex>
#include <new>
#include <stdexcept>
#include <thread>

using namespace haniya::render;
using namespace std::chrono_literals;
using Submit = TextureQueue::Submit;
using Failure = TextureQueue::Failure;

#define CHECK(...) do { if (!(__VA_ARGS__)) throw std::runtime_error(std::string(#__VA_ARGS__) + " @ line " + std::to_string(__LINE__)); } while(false)

namespace {
constexpr std::size_t one[] = {5};
constexpr std::size_t two[] = {7, 3};

template<class Predicate> void until(Predicate done) {
    const auto deadline = std::chrono::steady_clock::now() + 5s;
    while (!done()) {
        CHECK(std::chrono::steady_clock::now() < deadline);
        std::this_thread::yield();
    }
}

TextureData pixel(std::size_t value) {
    TextureData data;
    data.width = data.height = 1;
    data.pixels = {static_cast<std::uint8_t>(value), 0, 0, 255};
    return data;
}

void history() {
    const auto owner = std::this_thread::get_id();
    TextureQueue q({2, 12, 2}, [owner](auto version, auto index, auto remaining, auto) {
        CHECK(std::this_thread::get_id() != owner);
        CHECK(remaining == (index == 7 ? 8 : 4));
        return pixel(version + index);
    });
    CHECK(q.submit(1, {}, 4) == Submit::Invalid);
    CHECK(q.submit(1, one, 0) == Submit::Invalid);
    CHECK(q.submit(1, one, 13) == Submit::Exhausted);
    const std::size_t oversized[] = {1, 2, 3};
    CHECK(q.submit(1, oversized, 12) == Submit::Exhausted);
    std::size_t indices[] = {7, 3};
    CHECK(q.submit(1, indices, 8) == Submit::Accepted);
    indices[0] = 0;
    CHECK(q.submit(1, one, 4) == Submit::Stale);
    until([&] { return q.stats().ready == 1; });
    CHECK(q.submit(2, two, 8) == Submit::Busy); // Completed pixels still count.
    CHECK(q.submit(2, one, 4) == Submit::Accepted);
    until([&] { return q.stats().ready == 2; });
    CHECK(q.stats().reservedBytes == 12);
    auto old = q.tryTake();
    CHECK(old && old->version == 1 && old->failure == Failure::None);
    CHECK(old->indices == std::vector<std::size_t>{7, 3});
    CHECK(old->textures.size() == 2 && old->textures[1].pixels[0] == 4);
    CHECK(q.submit(3, one, 4) == Submit::Accepted);
    CHECK(q.submit(4, one, 4) == Submit::Busy); // Count, not bytes.
    until([&] { return q.stats().ready == 2; });
    for (unsigned version : {2u, 3u}) {
        auto next = q.tryTake();
        CHECK(next && next->version == version && next->textures.size() == 1);
        CHECK(next->textures[0].pixels[0] == version + 5);
    }
    CHECK(!q.tryTake() && !q.stats().outstanding && !q.stats().reservedBytes);
    CHECK(q.stats().peakBatches == 2 && q.stats().peakBytes == 12);
    CHECK(q.submit(2, one, 4) == Submit::Stale);
    CHECK(old->textures[0].pixels[0] == 8);
}

void errors() {
    TextureQueue q({1, 8}, [](auto version, auto index, auto, auto) {
        if (index == 3) {
            if (version == 1) throw std::runtime_error("short read");
            if (version == 2) return TextureData{};
            if (version == 3) throw std::bad_alloc();
            if (version == 4) throw 42;
        }
        return pixel(index);
    });
    std::uint64_t version = 0;
    for (auto expected : {Failure::Read, Failure::InvalidTexture, Failure::Exhausted,
                          Failure::Read, Failure::Exhausted, Failure::None}) {
        ++version;
        CHECK(q.submit(version, two, version == 5 ? 7 : 8) == Submit::Accepted);
        until([&] { return q.stats().ready == 1; });
        auto result = q.tryTake();
        CHECK(result && result->version == version && result->failure == expected);
        CHECK(result->textures.size() == (expected == Failure::None ? 2u : 0u));
        CHECK(q.stats().reservedBytes == 0);
    }
}

void cancel() {
    std::atomic<bool> entered{}, resume{}, stopped{};
    std::atomic<unsigned> reads{};
    TextureQueue q({4, 20}, [&](auto version, auto index, auto, std::stop_token token) {
        ++reads;
        if (version == 2) {
            entered = true;
            until([&] { return resume.load(); }); // Simulate a late, noninterruptible read.
            stopped = token.stop_requested();
        }
        return pixel(index);
    });
    CHECK(q.submit(1, one, 4) == Submit::Accepted);
    CHECK(q.submit(2, two, 8) == Submit::Accepted);
    CHECK(q.submit(3, one, 4) == Submit::Accepted);
    CHECK(q.submit(4, one, 4) == Submit::Accepted);
    until([&] { return entered.load(); });
    CHECK(q.stats().ready == 1);
    q.cancelThrough(3);
    CHECK(!q.tryTake() && q.stats().reservedBytes == 12);
    CHECK(q.submit(3, one, 4) == Submit::Stale);
    CHECK(q.submit(5, one, 9) == Submit::Busy);
    resume = true;
    until([&] { return q.stats().ready == 1; });
    auto result = q.tryTake();
    CHECK(stopped && reads == 3 && result && result->version == 4);
    CHECK(!q.stats().outstanding && !q.stats().reservedBytes);
    q.cancelThrough(8);
    CHECK(q.submit(8, one, 4) == Submit::Stale);
}

void workerFilter() {
    TextureQueue q({2,64,2,true}, [](auto, auto index, auto, auto) {
        TextureData data;
        data.width = data.height = 2;
        data.pixels.resize(16,static_cast<std::uint8_t>(index));
        return data;
    }, [](TextureData& data) -> Status {
        data.mipPixels.resize(mipBytes(data.width,data.height),data.pixels.front());
        return {};
    });
    CHECK(q.submit(1,one,16) == Submit::Accepted);
    CHECK(q.waitTake()->failure == Failure::Exhausted);
    CHECK(q.submit(2,one,20) == Submit::Accepted);
    auto batch = q.waitTake();
    CHECK(batch && batch->failure == Failure::None && batch->textures[0].bytes() == 20);
    CHECK(batch->textures[0].mipPixels.size() == 4);
    batch->textures[0].mipPixels.pop_back();
    CHECK(validate(batch->textures[0])->path == "texture.mips");
    CHECK(q.submit(3,two,40) == Submit::Accepted);
    auto pair = q.waitTake();
    CHECK(pair && pair->failure == Failure::None);
    CHECK(pair->textures.at(0).mipPixels.front() == 7 && pair->textures.at(1).mipPixels.front() == 3);
    CHECK(!q.waitTake());
    auto old = std::make_shared<TextureData>(std::move(pair->textures.front()));
    std::weak_ptr<const TextureData> previous = old;
    q.retire({old});
    old.reset();
    q.close();
    CHECK(previous.expired() && q.stats().reservedBytes == 0);
}

void publication() {
    struct Fake : Device {
        bool fail{};
        std::uint64_t next{};
        std::map<std::uint64_t, std::uint8_t> visible;
        Result<std::uint64_t> upload(const MeshData&) override { throw std::runtime_error("unexpected mesh"); }
        Result<std::uint64_t> upload(const TextureData& data) override {
            if (fail) return Error{ErrorCode::Exhausted, "upload", "budget"};
            visible[++next] = data.pixels.at(0);
            return next;
        }
        void destroy(std::uint64_t id) override { visible.erase(id); }
    } device;
    Resources resources;
    DeviceCache cache(device);
    std::uint64_t published = 0;
    auto make = [](std::uint64_t version) {
        TextureQueue::Batch batch;
        batch.version = version;
        batch.indices = {0, 1};
        batch.textures = {pixel(version), pixel(version + 10)};
        return batch;
    };
    TextureReplacement first(resources, make(1));
    CHECK(first.stage(cache, 3)->code == ErrorCode::Exhausted);
    CHECK(!first.stage(cache, 4) && !first.staged());
    CHECK(!first.stage(cache, 4) && first.staged());
    const auto old = first.handles().front();
    MaterialData mat;
    mat.baseTexture = old;
    auto material = std::get<MaterialHandle>(first.material(mat));
    CHECK(first.publish(published, false)->code == ErrorCode::Locked && !published);
    CHECK(!resources.texture(old) && !resources.material(material));
    cache.complete(1, resources);
    CHECK(!first.publish(published, true) && published == 1);
    CHECK(resources.material(material)->baseTexture == old && device.visible.at(cache.object(old)) == 1);
    {
        TextureReplacement broken(resources, make(2));
        CHECK(!broken.stage(cache, 4));
        device.fail = true;
        CHECK(broken.stage(cache, 4)->code == ErrorCode::Exhausted);
        CHECK(broken.publish(published, true) && published == 1);
        device.fail = false;
    }
    {
        TextureReplacement cancelled(resources, make(3));
        CHECK(!cancelled.stage(cache, 8));
        CHECK(!resources.texture(cancelled.handles().front()));
    }
    cache.complete(2, resources);
    CHECK(device.visible.size() == 2 && resources.stats().pending == 0);
    TextureReplacement late(resources, make(4)), newest(resources, make(5));
    CHECK(!late.stage(cache, 8) && !newest.stage(cache, 8));
    CHECK(!newest.publish(published, true));
    CHECK(late.publish(published, true)->code == ErrorCode::Conflict && published == 5);
    CHECK(!resources.texture(late.handles().front()));
    CHECK(device.visible.at(cache.object(newest.handles().front())) == 5);
    CHECK(resources.texture(old)->pixels.front() == 1);
}

void shutdown() {
    for (bool explicitClose : {true, false}) {
        std::atomic<bool> entered{};
        bool stopped = false;
        unsigned reads = 0;
        {
            TextureQueue q({3, 12}, [&](auto version, auto index, auto, std::stop_token token) {
                ++reads;
                if (version == 2) {
                    std::mutex mutex;
                    std::condition_variable_any cv;
                    std::unique_lock lock(mutex);
                    entered = true;
                    cv.wait_for(lock, token, 5s, [] { return false; });
                    stopped = token.stop_requested();
                }
                return pixel(index);
            });
            for (unsigned i = 1; i <= 3; ++i)
                CHECK(q.submit(i, one, 4) == Submit::Accepted);
            until([&] { return entered.load(); });
            if (explicitClose) {
                q.close();
                q.close();
                CHECK(!q.tryTake() && !q.stats().outstanding && !q.stats().reservedBytes);
                CHECK(q.submit(4, one, 4) == Submit::Closed);
            }
        }
        CHECK(stopped && reads == 2);
    }
}
}

int main() {
    try {
        history();
        errors();
        cancel();
        workerFilter();
        publication();
        shutdown();
    } catch (const std::exception& error) {
        std::cerr << error.what() << "\n";
        return 1;
    }
}
