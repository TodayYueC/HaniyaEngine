#include "Dae.hpp"
#include <algorithm>
#include <charconv>
#include <cmath>

namespace haniya::formats::dae {
namespace {
std::string utf8(std::string_view bytes) {
    const bool big = bytes[0] == '\xFE';
    std::string out;
    std::uint32_t high = 0;
    for (std::size_t i = 2; i + 1 < bytes.size(); i += 2) {
        std::uint32_t c = std::uint32_t(std::uint8_t(bytes[i + (big ? 0 : 1)])) << 8 | std::uint8_t(bytes[i + (big ? 1 : 0)]);
        if (c >= 0xD800 && c < 0xDC00) { high = c; continue; }
        if (c >= 0xDC00 && c < 0xE000) c = 0x10000 + ((high & 0x3FF) << 10) + (c & 0x3FF);
        if (c < 0x80) out += char(c);
        else if (c < 0x800) out += {char(0xC0 | c >> 6), char(0x80 | (c & 63))};
        else if (c < 0x10000) out += {char(0xE0 | c >> 12), char(0x80 | (c >> 6 & 63)), char(0x80 | (c & 63))};
        else out += {char(0xF0 | c >> 18), char(0x80 | (c >> 12 & 63)), char(0x80 | (c >> 6 & 63)), char(0x80 | (c & 63))};
    }
    return out;
}
}

File::File(std::string_view bytes) : bytes_(bytes) {
    if (bytes.starts_with("\xFF\xFE") || bytes.starts_with("\xFE\xFF")) bytes_ = bytes = own_ = utf8(bytes);
    const auto parsed = document_.load_buffer(bytes.data(), bytes.size(), pugi::parse_default, pugi::encoding_utf8);
    if (!parsed) {
        const auto upTo = bytes.substr(0, std::size_t(std::max<std::ptrdiff_t>(parsed.offset, 0)));
        fail(parsed.status == pugi::status_out_of_memory ? ErrorCode::Exhausted : ErrorCode::Corrupt, "line " + std::to_string(1 + std::count(upTo.begin(), upTo.end(), '\n')), parsed.description());
    }
    std::vector<Node> todo{root()};
    while (!todo.empty()) {
        const auto node = todo.back();
        todo.pop_back();
        if (const auto id = node.attribute("id")) ids_.emplace(id.value(), node);
        for (const auto child : node.children())
            if (child.type() == pugi::node_element) todo.push_back(child);
    }
}

std::string File::at(Node node) const {
    const auto offset = node.offset_debug();
    if (offset < 0) return node.name();
    const auto upTo = bytes_.substr(0, std::size_t(offset));
    return "line " + std::to_string(1 + std::count(upTo.begin(), upTo.end(), '\n'));
}

Node File::find(std::string_view url, Node from) const {
    if (!url.starts_with('#')) {
        if (const auto hash = url.find('#'); hash != url.npos && hash) fail(ErrorCode::Unsupported, at(from), "names a part of another file: " + std::string(url) + "; export everything into one");
    } else url.remove_prefix(1);
    const auto it = ids_.find(url);
    if (it == ids_.end()) fail(ErrorCode::Corrupt, at(from), "'" + std::string(url) + "' does not exist");
    return it->second;
}

Node File::seek(std::string_view url) const {
    if (url.starts_with('#')) url.remove_prefix(1);
    const auto it = ids_.find(url);
    return it == ids_.end() ? Node{} : it->second;
}

Node File::need(Node parent, const char* child) const {
    const auto found = parent.child(child);
    if (!found) fail(ErrorCode::Corrupt, at(parent), std::string(parent.name()) + " without " + child);
    return found;
}

namespace {
template<class T> std::vector<T> parse(const File& file, Node node) {
    std::vector<T> out;
    for (const auto piece : node.children()) {  // Comments may split the text.
        const std::string_view text = piece.value();
        if (piece.type() != pugi::node_pcdata && piece.type() != pugi::node_cdata) continue;
        for (std::size_t at = 0;;) {
            at = text.find_first_not_of(" \t\r\n", at);
            if (at == text.npos) break;
            auto word = text.substr(at, text.find_first_of(" \t\r\n", at) - at);
            at += word.size();
            if (word[0] == '+') word.remove_prefix(1);
            std::string point;
            if constexpr (std::is_floating_point_v<T>) if (word.find(',') != word.npos) {  // Older exporters write a comma in some languages.
                point = word;
                std::replace(point.begin(), point.end(), ',', '.');
                word = point;
            }
            T value{};
            const auto [end, wrong] = std::from_chars(word.data(), word.data() + word.size(), value);
            if (wrong == std::errc::result_out_of_range && std::is_floating_point_v<T>) value = T{};  // Too small to matter, as 1e-50 is.
            else if (wrong != std::errc{} || end != word.data() + word.size() || !std::isfinite(double(value)))
                fail(ErrorCode::Corrupt, file.at(node), "expected numbers in " + std::string(node.name()) + ", got '" + std::string(word.substr(0, 20)) + "'");
            out.push_back(value);
        }
    }
    return out;
}
}
std::vector<float> File::numbers(Node node) const { return parse<float>(*this, node); }
std::vector<std::string> File::names(Node node) const {
    std::vector<std::string> out;
    const std::string_view text = node.text().get();
    for (std::size_t at = 0; at < text.size();) {
        const auto first = text.find_first_not_of(" \t\r\n", at);
        if (first == text.npos) break;
        at = std::min(text.find_first_of(" \t\r\n", first), text.size());
        out.emplace_back(text.substr(first, at - first));
    }
    return out;
}

std::vector<std::uint32_t> File::indices(Node node) const { return parse<std::uint32_t>(*this, node); }
std::vector<float> File::numbers(Node node, std::size_t count) const {
    auto out = numbers(node);
    if (out.size() != count) fail(ErrorCode::Corrupt, at(node), std::string(node.name()) + " needs " + std::to_string(count) + " numbers");
    return out;
}

std::string nameOf(Node node) {
    const std::string name = node.attribute("name").value();
    return name.empty() ? node.attribute("id").value() : name;
}

std::string imageFile(Node image) {
    const auto from = image.child("init_from");
    const std::string_view uri = from.child("ref") ? from.child("ref").text().get() : from.text().get();
    std::string out;
    for (std::size_t i = 0; i < uri.size(); ++i) {
        unsigned value = 0;
        if (uri[i] == '%' && i + 2 < uri.size() && std::from_chars(&uri[i + 1], &uri[i + 1] + 2, value, 16).ptr == &uri[i + 1] + 2) out += char(value), i += 2;
        else out += uri[i];
    }
    out.erase(0, out.find_first_not_of(" \t\r\n"));
    while (!out.empty() && std::string_view(" \t\r\n").find(out.back()) != std::string_view::npos) out.pop_back();
    return out;
}
}
