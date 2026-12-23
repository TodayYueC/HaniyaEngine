// The text form of what arrived from outside the game, in a recording: items separated by ";", their parts by ",".
#include "InputCodec.hpp"
#include <algorithm>
#include <array>
#include <charconv>

namespace haniya::runtime {
using base::Error;
using base::ErrorCode;
using script::Arrival;
namespace {
// Base64 without padding, of characters that recordings store as they are.
constexpr std::string_view digits = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";

void append(std::string& out, const std::uint8_t* data, std::size_t size) {
    for (std::size_t i = 0; i < size; i += 3) {
        const std::size_t n = std::min<std::size_t>(3, size - i);
        std::uint32_t bits = 0;
        for (std::size_t k = 0; k < 3; ++k) bits = bits << 8 | (k < n ? data[i + k] : 0u);
        for (std::size_t k = 0; k <= n; ++k) out += digits[bits >> (18 - 6 * k) & 63];
    }
}
void append(std::string& out, std::string_view text) { append(out, reinterpret_cast<const std::uint8_t*>(text.data()), text.size()); }

template<class Out> bool parse(std::string_view text, Out& out) {
    static const auto values = [] {
        std::array<std::int8_t, 256> v;
        v.fill(-1);
        for (std::size_t i = 0; i < digits.size(); ++i) v[std::uint8_t(digits[i])] = std::int8_t(i);
        return v;
    }();
    if (text.size() % 4 == 1) return false;
    out.reserve(text.size() * 3 / 4);
    std::uint32_t bits = 0;
    int held = 0;
    for (const char c : text) {
        const int v = values[std::uint8_t(c)];
        if (v < 0) return false;
        bits = bits << 6 | std::uint32_t(v);
        if ((held += 6) >= 8) out.push_back(typename Out::value_type(bits >> (held -= 8) & 255));
    }
    return true;
}
}  // namespace

std::string encodeArrivals(std::span<const Arrival> arrivals) {
    std::string out;
    for (const auto& a : arrivals) {
        if (!out.empty()) out += ';';
        out += std::to_string(a.id) + "," + std::to_string(int(a.kind) + (a.task ? 4 : 0)) + ",";
        append(out, a.code);
        out += ',';
        append(out, a.text);
        if (!a.data) continue;
        out += ',';
        append(out, a.data->data(), a.data->size());
    }
    return out;
}

base::Result<std::vector<Arrival>> decodeArrivals(std::string_view text) {
    std::vector<Arrival> out;
    for (std::size_t at = 0; at < text.size();) {
        const auto end = std::min(text.find(';', at), text.size());
        auto item = text.substr(at, end - at);
        at = end + 1;
        const auto next = [&] {
            const auto comma = std::min(item.find(','), item.size());
            const auto part = item.substr(0, comma);
            item.remove_prefix(std::min(comma + 1, item.size()));
            return part;
        };
        const bool hasData = std::count(item.begin(), item.end(), ',') == 4;
        Arrival a;
        int kind = 0;
        const auto id = next(), number = next(), code = next(), message = next();
        bool ok = std::from_chars(id.data(), id.data() + id.size(), a.id).ec == std::errc{} &&
                  std::from_chars(number.data(), number.data() + number.size(), kind).ec == std::errc{} && kind >= 0 && kind < 8 && (kind & 3) < 3 &&
                  parse(code, a.code) && parse(message, a.text);
        a.kind = Arrival::Kind(kind & 3);
        a.task = kind & 4;
        if (ok && hasData) {
            auto data = std::make_shared<script::Bytes>();
            ok = parse(item, *data);
            a.data = std::move(data);
        }
        if (!ok) return Error{ErrorCode::Corrupt, "replay.input.arrived", "invalid encoded arrival"};
        out.push_back(std::move(a));
    }
    return out;
}
}  // namespace haniya::runtime
