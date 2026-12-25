#include <haniya/base/Parallel.hpp>
#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <vector>

namespace haniya::base {
namespace {
class Helpers {
public:
    Helpers() {
        const auto cores = std::max(1u, std::thread::hardware_concurrency());
        for (unsigned i = 1; i < std::min(cores, 8u); ++i) threads_.emplace_back([this](std::stop_token stop) { wait(stop); });
    }

    bool run(std::size_t count, const std::function<void(std::size_t)>& each) {
        std::unique_lock only(caller_, std::try_to_lock);
        if (!only) return false;
        {
            std::lock_guard guard(lock_);
            each_ = &each, count_ = count, next_ = 0, ++turn_;
        }
        for (std::size_t i = 1; i < std::min(count, threads_.size() + 1); ++i) wake_.notify_one();
        work(each, count);
        std::unique_lock guard(lock_);
        each_ = nullptr;  // Who comes late finds nothing to do.
        done_.wait(guard, [&] { return working_ == 0; });
        return true;
    }

private:
    void work(const std::function<void(std::size_t)>& each, std::size_t count) {
        for (std::size_t i; (i = next_.fetch_add(1, std::memory_order_relaxed)) < count;) each(i);
    }
    void wait(std::stop_token stop) {
        std::uint64_t seen = 0;
        std::unique_lock guard(lock_);
        while (wake_.wait(guard, stop, [&] { return each_ && turn_ != seen; })) {
            seen = turn_;
            ++working_;
            const auto& each = *each_;
            const auto count = count_;
            guard.unlock();
            work(each, count);
            guard.lock();
            if (--working_ == 0) done_.notify_one();
        }
    }

    std::mutex caller_, lock_;
    std::condition_variable_any wake_;
    std::condition_variable done_;
    const std::function<void(std::size_t)>* each_ = nullptr;
    std::size_t count_ = 0, working_ = 0;
    std::atomic<std::size_t> next_{0};
    std::uint64_t turn_ = 0;
    std::vector<std::jthread> threads_;  // The last member: they end before what they use.
};
}

void parallel(std::size_t count, const std::function<void(std::size_t)>& each) {
    if (count > 1) {
        static Helpers helpers;
        if (helpers.run(count, each)) return;
    }
    for (std::size_t i = 0; i < count; ++i) each(i);
}
}
