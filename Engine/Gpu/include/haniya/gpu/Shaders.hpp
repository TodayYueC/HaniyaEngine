#pragma once
// haniya_shaders: Slang to SPIR-V for development builds, editors and the cook step (D-003).
// Release players load precompiled SPIR-V and do not link this library.
#include <haniya/base/Result.hpp>

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace haniya::gpu {
enum class Stage : std::uint8_t { Vertex, Fragment, Compute };

struct EntryPoint {
    std::string name;
    Stage stage = Stage::Vertex;
};

struct Diagnostic {
    std::string file;
    std::uint32_t line = 0, column = 0;  // 1-based; 0 when the compiler gave none
    bool error = false;
    std::string code;     // the compiler's diagnostic number, e.g. "30015"
    std::string message;
};

struct CompiledEntry {
    std::string name;      // the SPIR-V entry point name to pass to the pipeline
    Stage stage = Stage::Vertex;
    std::vector<std::uint32_t> spirv;
    bool discards = false;  // a fragment entry that may leave pixels unwritten
};

struct CompiledShader {
    std::vector<CompiledEntry> entries;  // in the order requested
    std::vector<Diagnostic> warnings;
    std::map<std::string, std::string, std::less<>> files;  // what it included or imported, by the names it used
    const CompiledEntry* find(std::string_view name) const {
        for (const auto& entry : entries)
            if (entry.name == name)
                return &entry;
        return nullptr;
    }
};

// Contents of a file that a shader includes or imports, or input.missing.
using ShaderFiles = std::function<base::Result<std::string>(std::string_view path)>;

// Remembers what was compiled, for later runs. Several compilers may use one at the same time.
struct ShaderCache {
    using Digest = std::function<std::string(const std::string& file)>;  // Of what a shader finds under a name, or "absent".
    // What the recipe gave when all files it asked for were as they are now.
    std::function<std::optional<std::string>(const std::string& recipe, const Digest& digest)> find;
    std::function<void(const std::string& recipe, const std::map<std::string, std::string>& files, std::string_view bytes)> keep;  // The files with their digests.
};

class ShaderCompiler {
public:
    // Fails with gpu.unavailable when the Slang compiler library cannot be loaded.
    static base::Result<std::unique_ptr<ShaderCompiler>> create();
    ~ShaderCompiler();
    // Compiles one module from source text. `path` names the source in diagnostics. On failure the
    // error is shader.compile with path "<file>:<line>:<column>" of the first error, and
    // diagnostics() lists every message of the last call.
    base::Result<CompiledShader> compile(std::string_view source, std::string_view path, const std::vector<EntryPoint>& entries);
    // Where #include and import find files, for all later compilations. Without it they find none.
    void setFiles(ShaderFiles files);
    // Files with fixed names that are found before any of those.
    void setLibrary(std::map<std::string, std::string, std::less<>> files);
    // For all later compilations. Shaders with errors are not kept.
    void setCache(ShaderCache cache);
    const std::vector<Diagnostic>& diagnostics() const noexcept;
    std::string version() const;

private:
    struct Impl;
    base::Result<CompiledShader> translate(std::string_view source, const std::string& file, const std::vector<EntryPoint>& entries);
    explicit ShaderCompiler(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
};

// Parses compiler output lines of the form "file(line): error 123: text" or
// "file(line,col): warning 456: text". Unrecognised lines are appended to the previous message.
std::vector<Diagnostic> parseDiagnostics(std::string_view text);
}
