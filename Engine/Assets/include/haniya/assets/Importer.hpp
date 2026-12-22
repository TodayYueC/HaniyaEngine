#pragma once
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>
#include <haniya/base/Result.hpp>

namespace haniya::assets {
using base::Error;
using base::Result;

// What a source file is to the build, decided by its importer, never by the referrer.
enum class Kind { Scene, Model, Image, Sound, Script, Shader, Buffer, MaterialLibrary, Font };
std::string_view kindName(Kind) noexcept;

// One reference written inside a source file. `field` locates it in that file
// ("entities/player/model", "buffers/1/uri", "line 3"). `uri` is the text as written,
// already decoded, relative to the referring file. `bytes`, when set, is the least size the
// referrer requires of the target (a glTF buffer's byteLength).
struct Reference {
    std::string field;
    std::string uri;
    Kind kind;
    std::optional<std::uint64_t> bytes{};
};

// A named part of one source file that other data may address: a mesh, material, node,
// image slot, animation or scene entity. `key` is "<kind>/<name>", or "<kind>/#<index>" for
// unnamed parts, and is unique within the file (later duplicates get "#<index>" appended).
struct Subresource {
    std::string key;
    std::string kind;
    std::string name;
    std::uint32_t index{};
};

struct Scan {
    std::vector<Reference> references;
    std::vector<Subresource> subresources;
};

// Windowless importer contract. C01 needs the first two steps of A09 (probe and list inputs);
// parsing into normalized data arrives with C02 on the same interface. Implementations never
// touch the file system, a window or a device: the caller hands them bytes read through
// SourceRoot. Errors carry the field inside the file in `path` (empty for the whole file).
class Importer {
public:
    virtual ~Importer() = default;
    virtual std::string_view name() const noexcept = 0;
    virtual std::uint32_t version() const noexcept = 0;
    virtual Kind kind() const noexcept = 0;
    // Lowercase extensions including the dot.
    virtual std::vector<std::string_view> extensions() const = 0;
    // Leading bytes this importer needs for scan; 0 means the whole file.
    virtual std::uint64_t head() const noexcept { return 0; }
    // Whether the content looks like this format, whatever the file is called.
    virtual bool matches(std::string_view) const { return false; }
    [[nodiscard]] virtual Result<Scan> scan(std::string_view bytes) const = 0;
};

class Importers {
public:
    // Rejects an importer whose name or any extension is already registered.
    [[nodiscard]] Result<bool> add(std::unique_ptr<Importer>);
    // Extension match is ASCII case-insensitive. Null when no importer accepts the path.
    const Importer* find(std::string_view path) const;
    // The importer for a file whose content is known. Content decides: a JPEG named .png gives the
    // JPEG importer, so that a reader can say what the file really is. The extension settles formats
    // that look alike and content nothing recognizes.
    const Importer* identify(std::string_view path, std::string_view bytes) const;
    const std::vector<std::unique_ptr<Importer>>& all() const noexcept { return importers_; }

    // v1 scene, glTF, GLB, OBJ, MTL, images, sounds, fonts, Lua, GLSL and glTF buffers.
    static Importers standard();
    // Hands the importers over, in order, to a set that adds to them.
    std::vector<std::unique_ptr<Importer>> take() && { return std::move(importers_); }

private:
    std::vector<std::unique_ptr<Importer>> importers_;
};

// Lowercased extension with its dot, or empty.
std::string extension(std::string_view path);
}
