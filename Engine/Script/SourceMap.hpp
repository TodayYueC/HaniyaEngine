#pragma once
// Leads from a place in a transpiled module back to the TypeScript it came from.
#include <haniya/base/Result.hpp>
#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace haniya::script {
class SourceMap {
public:
    // A source map of version 3 for `module`; its sources are relative to the module.
    static base::Result<SourceMap> parse(std::string_view json, const std::string& module);
    // "src/main.ts:12:5" for a 1-based place in the module; empty when the map has nothing there.
    std::string find(std::uint32_t line, std::uint32_t column) const;

    // Where the TypeScript of everything between two places of the module is, as text to compare.
    std::string within(std::uint32_t line, std::uint32_t column, std::uint32_t endLine, std::uint32_t endColumn) const;

private:
    struct Segment { std::uint32_t column{}, source{}, line{}, sourceColumn{}; };
    std::vector<std::string> sources_;
    std::vector<std::vector<Segment>> lines_;
};

using SourceMaps = std::map<std::string, SourceMap, std::less<>>;
// Replaces every "module.js:line:column" in `text` that a map covers.
std::string toSource(const SourceMaps& maps, std::string text);
}  // namespace haniya::script
