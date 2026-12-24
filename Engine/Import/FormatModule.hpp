#pragma once
// Between the engine and formats/<name>, the libraries that read less common formats. Both sides are built
// together, but each has its own heap: whatever is handed over is copied by the side that receives it.
#include <haniya/content/Codec.hpp>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace haniya::importers::module {
constexpr std::uint32_t version = 3 + 1000 * content::codecVersion;  // Raise the first number with every change below.
struct Text {
    const char* data;
    std::size_t size;
    std::string_view view() const { return {data, size}; }
};
inline Text text(std::string_view s) { return {s.data(), s.size()}; }
struct Problem {
    std::int32_t code;  // base::ErrorCode
    Text where, what;
};
struct Call {
    Text format, path, bytes;  // Which reader of the module, and the file.
    Text origin, layer;         // From here on importers::Settings.
    float scale, size, lightScale;
    std::uint32_t usage, face, frames, strict, lights, cameras, skipMissing;
    std::uint64_t limit;
    void* host;
    // What comes back lasts as long as the call. False: `problem` says why.
    bool (*file)(void* host, Text path, Text* bytes, Problem* problem);
    bool (*image)(void* host, Text path, Text bytes, std::uint32_t usage, Text* value, Problem* problem);  // Read by any importer; an encoded value.
    void (*loss)(void* host, Text where, Text what);
    void (*fail)(void* host, const Problem* problem);
    void (*value)(void* host, Text encoded);
    void (*reference)(void* host, Text field, Text uri, std::int32_t kind);
};
// Exported by a module.
using Version = std::uint32_t (*)();  // haniya_format_version; what `version` was when it was built.
using Run = void (*)(const Call*);  // haniya_format_decode and haniya_format_scan.
}
