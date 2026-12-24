#include <haniya/script/Thread.hpp>
#include <memory>
#include <utility>
#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else
#include <pthread.h>
#endif

namespace haniya::script {
Thread::Thread(std::size_t stack, std::function<void()> body) : body_(std::move(body)) {
#if defined(_WIN32)
    handle_ = CreateThread(nullptr, stack, [](void* self) -> DWORD {
        static_cast<Thread*>(self)->body_();
        return 0;
    }, this, STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr);
#else
    pthread_attr_t attributes;
    pthread_attr_init(&attributes);
    pthread_attr_setstacksize(&attributes, stack);
    auto thread = std::make_unique<pthread_t>();
    if (pthread_create(thread.get(), &attributes, [](void* self) -> void* {
            static_cast<Thread*>(self)->body_();
            return nullptr;
        }, this) == 0)
        handle_ = thread.release();
    pthread_attr_destroy(&attributes);
#endif
}

Thread::~Thread() {
    if (!handle_) return;
#if defined(_WIN32)
    WaitForSingleObject(handle_, INFINITE);
    CloseHandle(handle_);
#else
    const std::unique_ptr<pthread_t> thread(static_cast<pthread_t*>(handle_));
    pthread_join(*thread, nullptr);
#endif
}
}  // namespace haniya::script
