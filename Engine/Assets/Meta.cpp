#include <haniya/assets/Meta.hpp>
#include <random>
#include <set>

namespace haniya::assets {
using base::ErrorCode;
namespace {
constexpr std::string_view header = "haniya-meta 1";

std::string escape(std::string_view text) {
    if (text.empty()) return "%";
    constexpr char hex[] = "0123456789ABCDEF";
    std::string out;
    for (const char ch : text) {
        const auto c = static_cast<unsigned char>(ch);
        if (c <= 0x20 || c == '%' || c == 0x7F) {
            out += '%';
            out += hex[c >> 4];
            out += hex[c & 15];
        } else {
            out += ch;
        }
    }
    return out;
}

std::optional<std::string> unescape(std::string_view text) {
    if (text == "%") return std::string{};
    std::string out;
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] != '%') {
            out += text[i];
            continue;
        }
        auto digit = [](char c) -> int {
            if (c >= '0' && c <= '9') return c - '0';
            if (c >= 'A' && c <= 'F') return c - 'A' + 10;
            return -1;
        };
        if (i + 2 >= text.size()) return {};
        const int high = digit(text[i + 1]), low = digit(text[i + 2]);
        if (high < 0 || low < 0) return {};
        out += char(high * 16 + low);
        i += 2;
    }
    return out;
}

bool validKey(std::string_view key) {
    if (key.empty()) return false;
    for (const char c : key)
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-')) return false;
    return true;
}

std::vector<std::string_view> words(std::string_view line) {
    std::vector<std::string_view> out;
    std::size_t start = 0;
    for (;;) {
        const auto end = line.find(' ', start);
        out.push_back(line.substr(start, end == line.npos ? line.npos : end - start));
        if (end == line.npos) return out;
        start = end + 1;
    }
}
}

std::string encodeMeta(const Meta& meta) {
    std::string out(header);
    out += "\nid " + meta.id.text();
    out += "\nimporter " + escape(meta.importer) + " " + std::to_string(meta.version);
    for (const auto& [key, value] : meta.settings) out += "\nset " + key + " " + escape(value);
    for (const auto& [key, id] : meta.subresources) out += "\nsub " + escape(key) + " " + id.text();
    out += '\n';
    return out;
}

Result<Meta> decodeMeta(std::string_view text, const std::string& path) {
    auto fail = [&](std::size_t line, ErrorCode code, std::string message) {
        return Error{code, path, "line " + std::to_string(line) + ": " + std::move(message)};
    };
    Meta meta{*AssetId::decode("00000000000000000000000000000001"), {}, 0, {}, {}};
    bool haveId = false, haveImporter = false;
    std::size_t number = 0, start = 0;
    while (start < text.size()) {
        const auto end = text.find('\n', start);
        if (end == text.npos) return fail(number + 1, ErrorCode::Corrupt, "missing final newline");
        const auto line = text.substr(start, end - start);
        start = end + 1;
        ++number;
        if (number == 1) {
            if (line != header) return fail(1, ErrorCode::Unsupported, "expected '" + std::string(header) + "'");
            continue;
        }
        const auto parts = words(line);
        if (parts[0] == "id" && parts.size() == 2) {
            const auto id = AssetId::decode(parts[1]);
            if (!id) return fail(number, ErrorCode::InvalidId, "expected nonzero 32-digit lowercase hex ID");
            if (haveId) return fail(number, ErrorCode::Conflict, "duplicate id");
            meta.id = *id;
            haveId = true;
        } else if (parts[0] == "importer" && parts.size() == 3) {
            const auto name = unescape(parts[1]);
            std::uint32_t version = 0;
            bool digits = !parts[2].empty() && parts[2].size() <= 9;
            for (const char c : parts[2]) {
                digits = digits && c >= '0' && c <= '9';
                version = version * 10 + std::uint32_t(c - '0');
            }
            if (!name || name->empty() || !digits) return fail(number, ErrorCode::Corrupt, "malformed importer");
            if (haveImporter) return fail(number, ErrorCode::Conflict, "duplicate importer");
            meta.importer = *name;
            meta.version = version;
            haveImporter = true;
        } else if (parts[0] == "set" && parts.size() == 3) {
            const auto value = unescape(parts[2]);
            if (!validKey(parts[1]) || !value) return fail(number, ErrorCode::Corrupt, "malformed setting");
            if (!meta.settings.emplace(std::string(parts[1]), *value).second)
                return fail(number, ErrorCode::Conflict, "duplicate setting " + std::string(parts[1]));
        } else if (parts[0] == "sub" && parts.size() == 3) {
            const auto key = unescape(parts[1]);
            const auto id = AssetId::decode(parts[2]);
            if (!key || key->empty()) return fail(number, ErrorCode::Corrupt, "malformed subresource key");
            if (!id) return fail(number, ErrorCode::InvalidId, "expected nonzero 32-digit lowercase hex ID");
            if (!meta.subresources.emplace(*key, *id).second)
                return fail(number, ErrorCode::Conflict, "duplicate subresource " + *key);
        } else {
            return fail(number, ErrorCode::Corrupt, "unknown line");
        }
    }
    if (number == 0) return fail(1, ErrorCode::Unsupported, "expected '" + std::string(header) + "'");
    if (!haveId || !haveImporter) return fail(number, ErrorCode::Corrupt, "missing id or importer");
    std::set<AssetId> seen{meta.id};
    for (const auto& [key, id] : meta.subresources)
        if (!seen.insert(id).second) return Error{ErrorCode::Conflict, path, "subresource " + key + " reuses an ID"};
    return meta;
}

IdSource randomIds() {
    return [] {
        static thread_local std::random_device device;
        constexpr char hex[] = "0123456789abcdef";
        for (;;) {
            std::string text;
            for (int i = 0; i < 8; ++i) {
                auto word = device();
                for (int k = 0; k < 4; ++k, word >>= 4) text += hex[word & 15];
            }
            if (auto id = AssetId::decode(text)) return *id;
        }
    };
}

Reconciled reconcile(const std::optional<Meta>& previous, const Importer& importer, const Scan& scan, const IdSource& ids) {
    Reconciled result{previous ? *previous : Meta{ids(), {}, 0, {}, {}}, {}, {}, !previous};
    result.meta.importer = std::string(importer.name());
    result.meta.version = importer.version();
    std::map<std::string, AssetId> next;
    for (const auto& part : scan.subresources) {
        if (previous) {
            if (const auto it = previous->subresources.find(part.key); it != previous->subresources.end()) {
                next.emplace(part.key, it->second);
                continue;
            }
        }
        next.emplace(part.key, ids());
        result.added.push_back(part.key);
    }
    if (previous)
        for (const auto& [key, id] : previous->subresources)
            if (!next.contains(key)) result.removed.push_back(key);
    result.meta.subresources = std::move(next);
    return result;
}
}
