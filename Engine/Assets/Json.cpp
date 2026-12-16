#include "Json.hpp"
#include <charconv>
#include <cmath>
#include <system_error>

namespace haniya::assets::json {
namespace {
using base::Error;
using base::ErrorCode;

struct Failure {
    std::size_t at;
    const char* reason;
};

class Parser {
public:
    Parser(std::string_view text, std::size_t limit) : s_(text), limit_(limit) {}

    Value document() {
        auto value = parseValue(0);
        space();
        if (i_ != s_.size()) fail("trailing data");
        return value;
    }

private:
    [[noreturn]] void fail(const char* reason) const { throw Failure{i_, reason}; }

    void space() {
        while (i_ < s_.size() && (s_[i_] == ' ' || s_[i_] == '\t' || s_[i_] == '\n' || s_[i_] == '\r')) ++i_;
    }

    bool literal(std::string_view word) {
        if (s_.substr(i_, word.size()) != word) return false;
        i_ += word.size();
        return true;
    }

    Value parseValue(std::size_t depth) {
        if (depth > limit_) fail("nesting too deep");
        space();
        if (i_ >= s_.size()) fail("unexpected end");
        const char c = s_[i_];
        if (c == '{') return {parseObject(depth)};
        if (c == '[') return {parseArray(depth)};
        if (c == '"') return {parseString()};
        if (literal("true")) return {true};
        if (literal("false")) return {false};
        if (literal("null")) return {Null{}};
        if (c == '-' || (c >= '0' && c <= '9')) return {parseNumber()};
        fail("unexpected character");
    }

    std::shared_ptr<Object> parseObject(std::size_t depth) {
        auto object = std::make_shared<Object>();
        ++i_;
        space();
        if (i_ < s_.size() && s_[i_] == '}') {
            ++i_;
            return object;
        }
        for (;;) {
            space();
            if (i_ >= s_.size() || s_[i_] != '"') fail("expected member name");
            const auto at = i_;
            auto key = parseString();
            space();
            if (i_ >= s_.size() || s_[i_] != ':') fail("expected ':'");
            ++i_;
            auto value = parseValue(depth + 1);
            if (!object->emplace(std::move(key), std::move(value)).second) {
                i_ = at;
                fail("duplicate member name");
            }
            space();
            if (i_ < s_.size() && s_[i_] == ',') { ++i_; continue; }
            if (i_ < s_.size() && s_[i_] == '}') { ++i_; return object; }
            fail("expected ',' or '}'");
        }
    }

    std::shared_ptr<Array> parseArray(std::size_t depth) {
        auto array = std::make_shared<Array>();
        ++i_;
        space();
        if (i_ < s_.size() && s_[i_] == ']') {
            ++i_;
            return array;
        }
        for (;;) {
            array->push_back(parseValue(depth + 1));
            space();
            if (i_ < s_.size() && s_[i_] == ',') { ++i_; continue; }
            if (i_ < s_.size() && s_[i_] == ']') { ++i_; return array; }
            fail("expected ',' or ']'");
        }
    }

    unsigned hex4() {
        if (s_.size() - i_ < 4) fail("short unicode escape");
        unsigned value = 0;
        for (int k = 0; k < 4; ++k) {
            const char c = s_[i_++];
            value <<= 4;
            if (c >= '0' && c <= '9') value |= unsigned(c - '0');
            else if (c >= 'a' && c <= 'f') value |= unsigned(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') value |= unsigned(c - 'A' + 10);
            else fail("invalid unicode escape");
        }
        return value;
    }

    static void utf8(std::string& out, unsigned cp) {
        if (cp < 0x80) out += char(cp);
        else if (cp < 0x800) {
            out += char(0xC0 | (cp >> 6));
            out += char(0x80 | (cp & 0x3F));
        } else if (cp < 0x10000) {
            out += char(0xE0 | (cp >> 12));
            out += char(0x80 | ((cp >> 6) & 0x3F));
            out += char(0x80 | (cp & 0x3F));
        } else {
            out += char(0xF0 | (cp >> 18));
            out += char(0x80 | ((cp >> 12) & 0x3F));
            out += char(0x80 | ((cp >> 6) & 0x3F));
            out += char(0x80 | (cp & 0x3F));
        }
    }

    // Validates UTF-8 of one raw (unescaped) multi-byte sequence starting at i_.
    void rawUtf8(std::string& out) {
        const auto lead = static_cast<unsigned char>(s_[i_]);
        int extra = lead >= 0xF0 && lead <= 0xF4 ? 3 : lead >= 0xE0 ? 2 : lead >= 0xC2 && lead < 0xE0 ? 1 : -1;
        if (lead >= 0xF5 || extra < 0 || s_.size() - i_ <= std::size_t(extra)) fail("invalid UTF-8");
        unsigned cp = lead & (0x3F >> extra);
        for (int k = 1; k <= extra; ++k) {
            const auto c = static_cast<unsigned char>(s_[i_ + std::size_t(k)]);
            if ((c & 0xC0) != 0x80) fail("invalid UTF-8");
            cp = (cp << 6) | (c & 0x3F);
        }
        if ((extra == 2 && (cp < 0x800 || (cp >= 0xD800 && cp < 0xE000))) || (extra == 3 && (cp < 0x10000 || cp > 0x10FFFF)))
            fail("invalid UTF-8");
        out.append(s_.substr(i_, std::size_t(extra) + 1));
        i_ += std::size_t(extra) + 1;
    }

    std::string parseString() {
        ++i_;
        std::string out;
        for (;;) {
            if (i_ >= s_.size()) fail("unterminated string");
            const auto c = static_cast<unsigned char>(s_[i_]);
            if (c == '"') { ++i_; return out; }
            if (c < 0x20) fail("control character in string");
            if (c >= 0x80) { rawUtf8(out); continue; }
            if (c != '\\') { out += char(c); ++i_; continue; }
            if (++i_ >= s_.size()) fail("unterminated escape");
            const char e = s_[i_++];
            switch (e) {
            case '"': out += '"'; break;
            case '\\': out += '\\'; break;
            case '/': out += '/'; break;
            case 'b': out += '\b'; break;
            case 'f': out += '\f'; break;
            case 'n': out += '\n'; break;
            case 'r': out += '\r'; break;
            case 't': out += '\t'; break;
            case 'u': {
                unsigned cp = hex4();
                if (cp >= 0xDC00 && cp < 0xE000) fail("unpaired surrogate");
                if (cp >= 0xD800 && cp < 0xDC00) {
                    if (s_.substr(i_, 2) != "\\u") fail("unpaired surrogate");
                    i_ += 2;
                    const unsigned low = hex4();
                    if (low < 0xDC00 || low >= 0xE000) fail("unpaired surrogate");
                    cp = 0x10000 + ((cp - 0xD800) << 10) + (low - 0xDC00);
                }
                utf8(out, cp);
                break;
            }
            default: fail("invalid escape");
            }
        }
    }

    double parseNumber() {
        const auto start = i_;
        if (s_[i_] == '-') ++i_;
        auto digits = [&] {
            const auto from = i_;
            while (i_ < s_.size() && s_[i_] >= '0' && s_[i_] <= '9') ++i_;
            return i_ - from;
        };
        if (i_ < s_.size() && s_[i_] == '0') ++i_;
        else if (!digits()) fail("invalid number");
        if (i_ < s_.size() && s_[i_] == '.') {
            ++i_;
            if (!digits()) fail("invalid number");
        }
        if (i_ < s_.size() && (s_[i_] == 'e' || s_[i_] == 'E')) {
            ++i_;
            if (i_ < s_.size() && (s_[i_] == '+' || s_[i_] == '-')) ++i_;
            if (!digits()) fail("invalid number");
        }
        // from_chars is locale-independent, unlike strtod.
        double value = 0;
        const auto [end, error] = std::from_chars(s_.data() + start, s_.data() + i_, value);
        if (error != std::errc{} || end != s_.data() + i_ || !std::isfinite(value)) {
            i_ = start;
            fail("number out of range");
        }
        return value;
    }

    std::string_view s_;
    std::size_t limit_;
    std::size_t i_ = 0;
};
}

const Value* Value::find(std::string_view key) const {
    if (!isObject()) return nullptr;
    const auto& members = object();
    const auto it = members.find(key);
    return it == members.end() ? nullptr : &it->second;
}

base::Result<Value> parse(std::string_view text, std::size_t depthLimit) {
    try {
        return Parser(text, depthLimit).document();
    } catch (const Failure& failure) {
        return Error{ErrorCode::Corrupt, {}, "byte " + std::to_string(failure.at) + ": " + failure.reason};
    }
}
}
