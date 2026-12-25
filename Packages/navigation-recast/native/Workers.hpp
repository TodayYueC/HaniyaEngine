#pragma once
// Threads of this package. What they give back depends on what they are asked, never on when they are done.
#include <condition_variable>
#include <deque>
#include <functional>
#include <future>
#include <mutex>
#include <thread>
#include <vector>

namespace nav {
class Workers {
public:
    ~Workers() { resize(0); }
    void resize(std::size_t threads);
    std::size_t size() const noexcept { return threads_.size(); }
    template<class T> std::shared_future<T> later(std::function<T()> run) {
        auto task = std::make_shared<std::packaged_task<T()>>(std::move(run));
        auto out = task->get_future().share();
        push([task] { (*task)(); });
        return out;
    }
    // run(i, thread) for every i below count, on this thread as well; `thread` is below size() + 1. Throws the failure of the lowest i.
    void all(std::size_t count, std::size_t atOnce, const std::function<void(std::size_t, std::size_t)>& run);

private:
    void push(std::function<void()> run);
    void work();
    std::vector<std::thread> threads_;
    std::deque<std::function<void()>> waiting_;
    std::mutex lock_;
    std::condition_variable came_;
    bool ends_ = false;
};
}
