#pragma once
#include <cstddef>
#include <functional>

namespace haniya::script {
// A thread whose stack has the size asked for, of which std::thread knows nothing. Joined when it goes.
class Thread {
public:
    Thread(std::size_t stack, std::function<void()> body);
    ~Thread();
    Thread(const Thread&) = delete;
    Thread& operator=(const Thread&) = delete;
    bool started() const noexcept { return handle_ != nullptr; }

private:
    std::function<void()> body_;
    void* handle_{};
};
}  // namespace haniya::script
