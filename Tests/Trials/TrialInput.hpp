#pragma once

#include <cstdint>
#include <filesystem>
#include <span>
#include <stdexcept>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace trial {
// The prepared input is a fixed, read-only benchmark asset. Map it once; worker
// reads still copy the requested ranges into independently owned texture versions.
class TrialInput {
public:
    explicit TrialInput(const std::filesystem::path& path) : size_(std::filesystem::file_size(path)) {
        if (!size_) throw std::runtime_error("empty trial input");
#ifdef _WIN32
        HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE) throw std::runtime_error("cannot open trial input");
        HANDLE mapping = CreateFileMappingW(file, nullptr, PAGE_READONLY, 0, 0, nullptr);
        CloseHandle(file);
        if (!mapping) throw std::runtime_error("cannot map trial input");
        data_ = static_cast<const std::uint8_t*>(MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, size_));
        CloseHandle(mapping);
        if (!data_) throw std::runtime_error("cannot map trial input view");
#else
        const int file = open(path.c_str(), O_RDONLY);
        if (file < 0) throw std::runtime_error("cannot open trial input");
        auto* data = mmap(nullptr, size_, PROT_READ, MAP_PRIVATE, file, 0);
        close(file);
        if (data == MAP_FAILED) throw std::runtime_error("cannot map trial input");
        data_ = static_cast<const std::uint8_t*>(data);
#endif
    }
    TrialInput(const TrialInput&) = delete;
    TrialInput& operator=(const TrialInput&) = delete;
    ~TrialInput() {
#ifdef _WIN32
        UnmapViewOfFile(data_);
#else
        munmap(const_cast<std::uint8_t*>(data_), size_);
#endif
    }
    std::span<const std::uint8_t> read(std::size_t offset, std::size_t size) const {
        if (offset > size_ || size > size_ - offset) throw std::runtime_error("truncated trial input");
        return {data_ + offset, size};
    }
private:
    std::size_t size_;
    const std::uint8_t* data_{};
};
}
