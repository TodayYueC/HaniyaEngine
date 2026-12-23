#pragma once
// A file that processes lock for reading together or for themselves. Ending a process, however it
// ends, gives its locks back.
#include <filesystem>
#include <memory>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

namespace haniya::cook {
class FileLock {
public:
    static std::unique_ptr<FileLock> open(const std::filesystem::path& path) {
#ifdef _WIN32
        const auto file = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                                      OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE) return nullptr;
#else
        const int file = ::open(path.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0644);
        if (file < 0) return nullptr;
#endif
        return std::unique_ptr<FileLock>(new FileLock(file));
    }
    ~FileLock() {
#ifdef _WIN32
        CloseHandle(file_);
#else
        ::close(file_);
#endif
    }
    FileLock(const FileLock&) = delete;
    FileLock& operator=(const FileLock&) = delete;

    // Waits for whoever has it alone.
    bool share() { return lock(false, true); }
    // At once or not at all; without success the lock stays shared.
    bool alone() { return lock(true, false) || (share(), false); }

private:
#ifdef _WIN32
    explicit FileLock(HANDLE file) : file_(file) {}
    bool lock(bool alone, bool wait) {
        OVERLAPPED at{};
        if (held_) UnlockFileEx(file_, 0, 1, 0, &at);
        at = {};
        held_ = LockFileEx(file_, (alone ? LOCKFILE_EXCLUSIVE_LOCK : 0) | (wait ? 0 : LOCKFILE_FAIL_IMMEDIATELY), 0, 1, 0, &at) != 0;
        return held_;
    }
    HANDLE file_;
    bool held_ = false;
#else
    explicit FileLock(int file) : file_(file) {}
    bool lock(bool alone, bool wait) { return ::flock(file_, (alone ? LOCK_EX : LOCK_SH) | (wait ? 0 : LOCK_NB)) == 0; }
    int file_;
#endif
};
}
