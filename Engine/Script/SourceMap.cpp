#include "SourceMap.hpp"
#include <haniya/base/Paths.hpp>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <charconv>
#include <filesystem>
#include <optional>

namespace haniya::script {
namespace {
// The next Base64 VLQ number, or nothing if there is none.
std::optional<std::int64_t> number(std::string_view text, std::size_t& at) {
    constexpr std::string_view digits = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::uint64_t value = 0;
    for (unsigned shift = 0; at < text.size() && shift < 40; shift += 5) {
        const auto digit = digits.find(text[at]);
        if (digit == digits.npos) return {};
        ++at;
        value |= std::uint64_t(digit & 31) << shift;
        if (!(digit & 32)) return value & 1 ? -std::int64_t(value >> 1) : std::int64_t(value >> 1);
    }
    return {};
}
}  // namespace

base::Result<SourceMap> SourceMap::parse(std::string_view json, const std::string& module) {
    const auto bad = [&](const std::string& what) { return base::Error{base::ErrorCode::InvalidValue, module + ".map", what}; };
    const auto map = nlohmann::json::parse(json, nullptr, false);
    if (!map.is_object() || map.value("version", 0) != 3 || !map.contains("sources") || !map["sources"].is_array() || !map.contains("mappings") ||
        !map["mappings"].is_string())
        return bad("expected a source map of version 3");
    SourceMap out;
    const auto folder = base::pathOf(module).parent_path();
    for (const auto& source : map["sources"]) {
        if (!source.is_string()) return bad("sources must be names");
        out.sources_.push_back(base::pathText((folder / base::pathOf(source.get<std::string>())).lexically_normal()));
    }
    const auto mappings = map["mappings"].get<std::string>();
    out.lines_.emplace_back();
    std::int64_t column = 0, source = 0, line = 0, sourceColumn = 0;
    for (std::size_t at = 0; at < mappings.size();) {
        if (mappings[at] == ';') {
            out.lines_.emplace_back();
            column = 0;
            ++at;
            continue;
        }
        if (mappings[at] == ',') {
            ++at;
            continue;
        }
        const auto end = std::min(mappings.find_first_of(",;", at), mappings.size());
        const auto segment = std::string_view(mappings).substr(at, end - at);
        std::int64_t fields[5]{};
        std::size_t count = 0, read = 0;
        while (read < segment.size() && count < 5) {
            const auto value = number(segment, read);
            if (!value) return bad("damaged mappings");
            fields[count++] = *value;
        }
        if (read != segment.size() || count == 0 || count == 2 || count == 3) return bad("damaged mappings");
        column += fields[0];
        if (count > 1) {
            source += fields[1];
            line += fields[2];
            sourceColumn += fields[3];
            constexpr std::int64_t most = 0xffffffff;
            if (column < 0 || column > most || line < 0 || line >= most || sourceColumn < 0 || sourceColumn >= most || source < 0 ||
                source >= std::int64_t(out.sources_.size()))
                return bad("damaged mappings");
            out.lines_.back().push_back({std::uint32_t(column), std::uint32_t(source), std::uint32_t(line), std::uint32_t(sourceColumn)});
        }
        at = end;
    }
    return out;
}

std::string SourceMap::find(std::uint32_t line, std::uint32_t column) const {
    if (line == 0 || line > lines_.size()) return {};
    const auto& segments = lines_[line - 1];
    auto after = std::upper_bound(segments.begin(), segments.end(), column ? column - 1 : 0,
                                  [](std::uint32_t c, const Segment& s) { return c < s.column; });
    if (after == segments.begin()) {
        if (segments.empty()) return {};
        ++after;  // Left of everything mapped, such as indentation.
    }
    const auto& s = *std::prev(after);
    return sources_[s.source] + ":" + std::to_string(s.line + 1) + (column ? ":" + std::to_string(s.sourceColumn + 1) : "");
}

std::string toSource(const SourceMaps& maps, std::string text) {
    for (const auto& [module, map] : maps) {
        const auto name = module + ":";
        for (std::size_t at = 0; (at = text.find(name, at)) != text.npos;) {
            const char* const end = text.data() + text.size();
            std::uint32_t line = 0, column = 0;
            auto read = std::from_chars(text.data() + at + name.size(), end, line);
            const char* stop = read.ptr;
            if (read.ec == std::errc{} && stop + 1 < end && *stop == ':')
                if (const auto more = std::from_chars(stop + 1, end, column); more.ec == std::errc{}) stop = more.ptr;
            const auto place = read.ec == std::errc{} ? map.find(line, column) : std::string{};
            if (place.empty()) {
                at += name.size();
                continue;
            }
            text.replace(at, std::size_t(stop - text.data()) - at, place);
            at += place.size();
        }
    }
    return text;
}
std::string SourceMap::within(std::uint32_t line, std::uint32_t column, std::uint32_t endLine, std::uint32_t endColumn) const {
    std::string out;
    for (auto at = line; at <= endLine && at <= lines_.size(); ++at)
        for (const auto& s : lines_[at - 1]) {
            if ((at == line && s.column + 1 < column) || (at == endLine && s.column + 1 >= endColumn)) continue;
            out += std::to_string(s.source) + ":" + std::to_string(s.line) + ":" + std::to_string(s.sourceColumn) + ";";
        }
    return out;
}
std::vector<std::string> sourcePlaces(std::string_view map, const std::string& module, const std::vector<std::array<std::uint32_t, 4>>& ranges) {
    const auto parsed = SourceMap::parse(map, module);
    const auto* found = std::get_if<SourceMap>(&parsed);
    std::vector<std::string> out;
    for (const auto& [line, column, endLine, endColumn] : ranges)
        out.push_back(found ? found->within(line, column, endLine, endColumn) : std::to_string(line) + ":" + std::to_string(column));
    return out;
}
std::string sourcePlace(std::string_view map, const std::string& module, std::uint32_t line, std::uint32_t column) {
    const auto parsed = SourceMap::parse(map, module);
    const auto* found = std::get_if<SourceMap>(&parsed);
    return found ? found->find(line, column) : std::string{};
}
}  // namespace haniya::script
