#pragma once
// Line-based text formats: OBJ and MTL.
#include "Readers.hpp"
#include <charconv>

namespace haniya::importers {
struct Line {
    std::size_t number;
    std::vector<std::string_view> words;  // Without comments; a trailing backslash joins lines.
    std::string where() const { return "line " + std::to_string(number); }
    std::string_view rest() const {  // Everything after the first word, for names with spaces.
        if (words.size() < 2) return {};
        return {words[1].data(), std::size_t(words.back().data() + words.back().size() - words[1].data())};
    }
};

template<class Each>
void eachLine(std::string_view text, Each&& each) {
    if (text.starts_with("\xEF\xBB\xBF")) text.remove_prefix(3);
    Line line{0, {}};
    std::size_t number = 0;
    bool joined = false;
    while (!text.empty()) {
        ++number;
        const auto end = std::min(text.find('\n'), text.size());
        auto row = text.substr(0, end);
        text.remove_prefix(std::min(end + 1, text.size()));
        row = row.substr(0, row.find('#'));
        while (!row.empty() && (row.back() == '\r' || row.back() == ' ' || row.back() == '\t')) row.remove_suffix(1);
        const bool more = row.ends_with('\\');
        if (more) row.remove_suffix(1);
        if (!joined) line = {number, {}};
        for (std::size_t i = 0; i < row.size();) {
            while (i < row.size() && (row[i] == ' ' || row[i] == '\t')) ++i;
            const auto start = i;
            while (i < row.size() && row[i] != ' ' && row[i] != '\t') ++i;
            if (i > start) line.words.push_back(row.substr(start, i - start));
        }
        joined = more;
        if (!joined && !line.words.empty()) each(line);
    }
    if (joined && !line.words.empty()) each(line);
}

template<class T>
T numberAt(const Line& line, std::size_t index) {
    if (index >= line.words.size()) fail(ErrorCode::Corrupt, line.where(), std::string(line.words[0]) + " needs more numbers");
    auto word = line.words[index];
    if (word.starts_with('+')) word.remove_prefix(1);
    T value{};
    const auto result = std::from_chars(word.data(), word.data() + word.size(), value);
    if (result.ec != std::errc{} || result.ptr != word.data() + word.size() || !std::isfinite(double(value)))
        fail(ErrorCode::Corrupt, line.where(), "expected a number, got '" + std::string(line.words[index]) + "'");
    return value;
}

inline float linearChannel(float v) { return v <= .04045f ? v / 12.92f : std::pow((v + .055f) / 1.055f, 2.4f); }

// The materials of one library, with their images already in `model`.
void readMtl(const Source&, std::string_view path, std::string_view text, const Settings&, std::vector<Loss>&, ModelAsset& model,
             std::map<std::string, std::uint32_t>& names);
}
