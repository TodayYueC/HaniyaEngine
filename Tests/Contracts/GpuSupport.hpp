#pragma once
// Helpers shared by the GPU contract tests.
#include <haniya/gpu/Gpu.hpp>

#include <array>
#include <cstdlib>
#include <iostream>
#include <source_location>
#include <stdexcept>
#include <string>
#include <vector>

#define CHECK(...) do { if (!(__VA_ARGS__)) throw std::runtime_error(std::string(#__VA_ARGS__) + " @ line " + std::to_string(__LINE__)); } while(false)

namespace gputest {
using namespace haniya::gpu;
using haniya::base::ErrorCode;
using haniya::base::codeName;

inline std::string describe(const Error& e) { return std::string(codeName(e.code)) + " " + e.path + ": " + e.message; }

template<class T> T value(Result<T> result) {
    if (auto* error = std::get_if<Error>(&result))
        throw std::runtime_error(describe(*error));
    return std::get<T>(std::move(result));
}
template<class T> Error failure(Result<T> result, std::source_location site = std::source_location::current()) {
    if (!std::holds_alternative<Error>(result))
        throw std::runtime_error("expected an error, got success at " + std::string(site.file_name()) +
                                 ":" + std::to_string(site.line()));
    return std::get<Error>(std::move(result));
}
inline ErrorCode codeOf(std::optional<Error> error) {
    CHECK(error.has_value());
    return error->code;
}
template<class T> ErrorCode codeOf(Result<T> result, std::source_location site = std::source_location::current()) {
    return failure(std::move(result), site).code;
}
inline void ok(std::optional<Error> error) {
    if (error)
        throw std::runtime_error(describe(*error));
}
inline Ticket ok(Result<Ticket> submitted) { return value(std::move(submitted)); }
template<class T> std::span<const std::byte> bytes(const std::vector<T>& v) { return std::as_bytes(std::span(v)); }
template<class T> std::span<const std::byte> bytes(const T& v) { return std::as_bytes(std::span(&v, 1)); }

// The loader named by HANIYA_VULKAN_LOADER (see HANIYA_VULKAN_LOADER in cmake/Vulkan.cmake).
inline std::string testLoader() {
#if defined(_MSC_VER)
    char* value = nullptr;
    std::size_t size = 0;
    std::string out;
    if (_dupenv_s(&value, &size, "HANIYA_VULKAN_LOADER") == 0 && value) {
        out = value;
        std::free(value);
    }
    return out;
#else
    const char* value = std::getenv("HANIYA_VULKAN_LOADER");
    return value ? value : "";
#endif
}

inline InstanceOptions testInstance(bool validation = true, bool presentation = false) {
    InstanceOptions options;
    options.validation = validation;
    options.presentation = presentation;
    options.loader = testLoader();
    return options;
}

inline std::array<std::uint8_t, 4> pixel(const std::vector<std::uint8_t>& image, std::uint32_t width, std::uint32_t x, std::uint32_t y) {
    auto* p = &image[(std::size_t{y} * width + x) * 4];
    return {p[0], p[1], p[2], p[3]};
}

inline bool near(std::array<std::uint8_t, 4> got, std::array<std::uint8_t, 4> want, int tolerance = 2) {
    for (int i = 0; i < 4; ++i)
        if (got[i] + tolerance < want[i] || got[i] > want[i] + tolerance)
            return false;
    return true;
}

// Prints every message and requires zero validation errors and warnings.
inline void requireClean(const Instance& instance) {
    auto diagnostics = instance.diagnostics();
    for (auto& m : diagnostics.messages)
        std::cout << m << "\n";
    CHECK(diagnostics.errors == 0 && diagnostics.warnings == 0);
    std::cout << "validation " << (instance.validating() ? "on" : "unavailable") << ": " << diagnostics.errors << " errors, "
              << diagnostics.warnings << " warnings, " << diagnostics.notes << " loader notes\n";
}
}
