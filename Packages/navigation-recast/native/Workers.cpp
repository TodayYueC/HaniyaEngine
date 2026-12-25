#include "Workers.hpp"
#include <algorithm>
#include <atomic>

namespace nav {
void Workers::resize(std::size_t threads) {
    {
        const std::lock_guard hold(lock_);
        ends_ = true;
    }
    came_.notify_all();
    for (auto& t : threads_) t.join();
    threads_.clear(), ends_ = false;
    for (std::size_t i = 0; i < threads; ++i) threads_.emplace_back([this] { work(); });
}

void Workers::push(std::function<void()> run) {
    if (threads_.empty()) return run();
    {
        const std::lock_guard hold(lock_);
        waiting_.push_back(std::move(run));
    }
    came_.notify_one();
}

void Workers::work() {
    for (;;) {
        std::function<void()> next;
        {
            std::unique_lock hold(lock_);
            came_.wait(hold, [&] { return ends_ || !waiting_.empty(); });
            if (waiting_.empty()) return;
            next = std::move(waiting_.front());
            waiting_.pop_front();
        }
        next();
    }
}

void Workers::all(std::size_t count, std::size_t atOnce, const std::function<void(std::size_t, std::size_t)>& run) {
    atOnce = std::max<std::size_t>(atOnce, 1);
    const auto helpers = std::min(threads_.size(), count ? (count - 1) / atOnce : 0);
    struct Shared {
        std::atomic<std::size_t> next{0};
        std::mutex lock;
        std::condition_variable done;
        std::size_t running = 0;
        bool closed = false;
        std::size_t failedAt = ~std::size_t{0};
        std::exception_ptr failure;
    };
    const auto shared = std::make_shared<Shared>();
    const auto part = [&run, count, atOnce](Shared& s, std::size_t thread) {
        for (std::size_t from; (from = s.next.fetch_add(atOnce)) < count;)
            for (auto i = from; i < std::min(count, from + atOnce); ++i) try {
                run(i, thread);
            } catch (...) {
                const std::lock_guard hold(s.lock);
                if (i < s.failedAt) s.failedAt = i, s.failure = std::current_exception();
            }
    };
    for (std::size_t h = 0; h < helpers; ++h) {
        const std::lock_guard hold(lock_);
        // In front: a step waits for these, and nobody for the others.
        waiting_.push_front([shared, part, h] {
            {
                const std::lock_guard own(shared->lock);
                if (shared->closed) return;  // Everything was done before it came.
                ++shared->running;
            }
            part(*shared, h + 1);
            {
                const std::lock_guard own(shared->lock);
                --shared->running;
            }
            shared->done.notify_one();
        });
        came_.notify_one();
    }
    part(*shared, 0);
    std::unique_lock hold(shared->lock);
    shared->closed = true;
    shared->done.wait(hold, [&] { return shared->running == 0; });
    if (shared->failure) std::rethrow_exception(shared->failure);
}
}
