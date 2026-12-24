#pragma once
// The static content of a released game in one file, of which any piece can be read by itself:
//   header     32 bytes: "HNYC", codecVersion, 3 for this kind of file, 0; where the index starts and how long it is, 8 bytes each
//   chunks     one per product with everything but its large blocks (texels, vertices, indices, samples), which are chunks of
//              their own; each starts at a multiple of 64
//   index      what every product is, and place, size and SHA-256 of every chunk
// All numbers are little-endian and of fixed width. Equal chunks are there once.
#include <haniya/content/Graph.hpp>
#include <array>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>

namespace haniya::content {
struct Chunk {
    std::uint64_t at{}, bytes{};
    std::array<std::uint8_t, 32> sha256{};
};

class ArchiveWriter {
public:
    explicit ArchiveWriter(const std::filesystem::path& file);
    // Without a value the product is made when the game needs it.
    void add(Node node, std::uint64_t fingerprint, const Value* value);
    // The SHA-256 of header and index, which Archive::open asks for; nothing when the disk did not take it all.
    [[nodiscard]] std::optional<std::string> finish();
    std::uint64_t bytes() const noexcept { return at_; }

private:
    class Parts;
    std::uint32_t chunk(std::span<const std::uint8_t> bytes);
    std::ofstream out_;
    std::uint64_t at_{};
    std::vector<Packed> products_;
    std::vector<Chunk> chunks_;
    std::map<std::array<std::uint8_t, 32>, std::uint32_t> known_;
};

class Archive {
public:
    // Reads the index only. `name` is the file in errors.
    static Result<std::shared_ptr<const Archive>> open(const std::filesystem::path& file, std::string name, const std::string& sha256);
    const std::vector<Packed>& products() const noexcept { return products_; }
    // One of products() that was made. Any number of threads can do this at once.
    Result<std::shared_ptr<const Value>> load(const Packed&) const;

private:
    class Parts;
    [[nodiscard]] bool read(std::uint64_t at, std::span<std::uint8_t> to) const;
    std::string name_;
    mutable std::mutex lock_;  // Of the file only: checking and decoding what was read takes longer than reading it.
    mutable std::ifstream file_;
    std::vector<Packed> products_;
    std::vector<Chunk> chunks_;
};
}
