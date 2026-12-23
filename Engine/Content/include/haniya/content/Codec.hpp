#pragma once
// Normalized content as bytes: products in the build cache and in released projects. Every field is
// kept bit by bit, so equal values give equal bytes on every machine. Little-endian.
#include <haniya/content/Graph.hpp>

namespace haniya::content {
inline constexpr std::uint32_t codecVersion = 3;  // Raise it with every change of the layout.

using ByteView = std::span<const std::uint8_t>;
std::vector<std::uint8_t> encode(const Value&);
std::vector<std::uint8_t> encode(const std::vector<Node>&);
// `path` names the bytes in errors. Damaged or foreign bytes give input.corrupt.
[[nodiscard]] Result<Value> decodeValue(ByteView, const std::string& path);
[[nodiscard]] Result<std::vector<Node>> decodeNodes(ByteView, const std::string& path);

std::vector<std::uint8_t> encode(const std::vector<Packed>&);
[[nodiscard]] Result<std::vector<Packed>> decodePacked(ByteView, const std::string& path);
}
