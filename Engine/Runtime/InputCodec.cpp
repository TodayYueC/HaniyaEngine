// The text form of one step's input in a recording.
#include "InputCodec.hpp"
#include <charconv>
#include <cstdio>
#include <cstring>
#include <vector>

namespace haniya::runtime {
using base::Error;
using base::ErrorCode;
using base::Result;
namespace {
std::string hexFloat(float f) {
    std::uint32_t bits = 0;
    std::memcpy(&bits, &f, sizeof(bits));
    char buf[16];
    std::snprintf(buf, sizeof(buf), "%08x", bits);
    return buf;
}

bool parseHexFloat(std::string_view s, float& out) {
    std::uint32_t bits = 0;
    const auto [p, ec] = std::from_chars(s.data(), s.data() + s.size(), bits, 16);
    if (ec != std::errc{} || p != s.data() + s.size()) return false;
    std::memcpy(&out, &bits, sizeof(bits));
    return true;
}

std::string hexBytes(std::string_view s) {
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out;
    out.reserve(s.size() * 2);
    for (unsigned char c : s) {
        out.push_back(kHex[c >> 4]);
        out.push_back(kHex[c & 0xF]);
    }
    return out;
}

bool parseHexBytes(std::string_view s, std::string& out) {
    if (s.size() % 2 != 0) return false;
    out.clear();
    out.reserve(s.size() / 2);
    for (std::size_t i = 0; i < s.size(); i += 2) {
        unsigned v = 0;
        const auto [p, ec] = std::from_chars(s.data() + i, s.data() + i + 2, v, 16);
        if (ec != std::errc{} || p != s.data() + i + 2) return false;
        out.push_back(static_cast<char>(v));
    }
    return true;
}

template<std::size_t N>
void appendBits(std::string& out, const char* key, const std::array<std::uint8_t, N>& arr) {
    bool any = false;
    for (std::size_t i = 0; i < N; ++i) {
        if (!arr[i]) continue;
        if (!any) { out += ';'; out += key; out += '='; any = true; }
        else out += ',';
        out += std::to_string(i);
    }
}

template<std::size_t N>
bool parseBits(std::string_view val, std::array<std::uint8_t, N>& arr) {
    arr.fill(0);
    if (val.empty()) return true;
    std::size_t pos = 0;
    while (pos <= val.size()) {
        const auto comma = val.find(',', pos);
        const auto tok = val.substr(pos, comma == std::string_view::npos ? val.size() - pos : comma - pos);
        std::size_t idx = 0;
        const auto [p, ec] = std::from_chars(tok.data(), tok.data() + tok.size(), idx);
        if (ec != std::errc{} || p != tok.data() + tok.size() || idx >= N) return false;
        arr[idx] = 1;
        if (comma == std::string_view::npos) break;
        pos = comma + 1;
    }
    return true;
}

// slot, name, axes and the three button masks.
std::string encodePad(std::size_t slot, const script::GamepadState& pad) {
    std::string out = std::to_string(slot) + "," + hexBytes(pad.name);
    for (const float axis : pad.axes) out += "," + hexFloat(axis);
    for (const auto mask : {pad.down, pad.pressed, pad.released}) out += "," + std::to_string(mask);
    return out;
}

std::vector<std::string_view> split(std::string_view s) {
    std::vector<std::string_view> out;
    for (std::size_t pos = 0;;) {
        const auto comma = s.find(',', pos);
        out.push_back(s.substr(pos, comma == std::string_view::npos ? s.npos : comma - pos));
        if (comma == std::string_view::npos) return out;
        pos = comma + 1;
    }
}
template<class T> bool parseInt(std::string_view v, T& dst) {
    const auto [p, ec] = std::from_chars(v.data(), v.data() + v.size(), dst);
    return ec == std::errc{} && p == v.data() + v.size();
}

bool parsePad(std::string_view s, script::InputState& in) {
    const auto part = split(s);
    std::uint32_t slot = 0;
    script::GamepadState pad;
    pad.connected = true;
    // A slot is an index into a small list; the bound only guards against a damaged recording.
    if (part.size() != 2 + pad.axes.size() + 3 || !parseInt(part[0], slot) || slot > 4096 || !parseHexBytes(part[1], pad.name)) return false;
    for (std::size_t i = 0; i < pad.axes.size(); ++i)
        if (!parseHexFloat(part[2 + i], pad.axes[i])) return false;
    const auto masks = part.begin() + 2 + std::ptrdiff_t(pad.axes.size());
    if (!parseInt(masks[0], pad.down) || !parseInt(masks[1], pad.pressed) || !parseInt(masks[2], pad.released)) return false;
    if (in.gamepads.size() <= slot) in.gamepads.resize(slot + 1);
    in.gamepads[slot] = std::move(pad);
    return true;
}

bool parseTouch(std::string_view s, script::InputState& in) {
    const auto part = split(s);
    script::TouchState t;
    unsigned phase = 0;
    if (part.size() != 7 || !parseInt(part[0], t.id) || !parseHexFloat(part[1], t.x) || !parseHexFloat(part[2], t.y) ||
        !parseHexFloat(part[3], t.dx) || !parseHexFloat(part[4], t.dy) || !parseHexFloat(part[5], t.pressure) ||
        !parseInt(part[6], phase) || phase > unsigned(script::TouchState::Phase::Ended)) return false;
    t.phase = script::TouchState::Phase(phase);
    in.touches.push_back(t);
    return true;
}
}  // namespace

std::string encodeInputState(const script::InputState& in) {
    std::string out;
    out.reserve(160);
    out += "w=" + std::to_string(in.width) + ";h=" + std::to_string(in.height);
    out += ";lw=" + std::to_string(in.logicalWidth) + ";lh=" + std::to_string(in.logicalHeight);
    out += ";dpi=" + hexFloat(in.dpiScale) + ";f=" + (in.focused ? "1" : "0");
    out += ";mx=" + hexFloat(in.mouseX) + ";my=" + hexFloat(in.mouseY);
    out += ";mdx=" + hexFloat(in.mouseDx) + ";mdy=" + hexFloat(in.mouseDy);
    out += ";wx=" + hexFloat(in.wheelX) + ";wy=" + hexFloat(in.wheelY);
    appendBits(out, "kd", in.keysDown);
    appendBits(out, "kp", in.keysPressed);
    appendBits(out, "kr", in.keysReleased);
    appendBits(out, "md", in.mouseDown);
    appendBits(out, "mp", in.mousePressed);
    appendBits(out, "mr", in.mouseReleased);
    if (!in.text.empty()) out += ";txt=" + hexBytes(in.text);
    if (in.textInput) out += ";ti=1";
    if (in.composition)
        out += ";ime=" + std::to_string(in.composition->cursor) + "," + std::to_string(in.composition->length) + "," + hexBytes(in.composition->text);
    if (in.clipboard) out += ";clip=" + hexBytes(*in.clipboard);
    if (in.bindingsError) out += ";be=" + hexBytes(*in.bindingsError);
    // Left out while unused, so recordings made before these existed stay byte for byte valid.
    if (in.mouseLocked) out += ";ml=1";
    if (in.fullscreen) out += ";fs=1";
    if (in.closing) out += ";end=1";
    for (std::size_t i = 0; i < in.gamepads.size(); ++i)
        if (in.gamepads[i].connected) out += ";pad=" + encodePad(i, in.gamepads[i]);
    for (const auto& t : in.touches) {
        out += ";touch=" + std::to_string(t.id);
        for (const float v : {t.x, t.y, t.dx, t.dy, t.pressure}) out += "," + hexFloat(v);
        out += "," + std::to_string(unsigned(t.phase));
    }
    return out;
}

Result<script::InputState> decodeInputState(std::string_view s) {
    script::InputState in{};
    std::size_t pos = 0;
    auto parseU32 = [](std::string_view v, std::uint32_t& dst) {
        const auto [p, ec] = std::from_chars(v.data(), v.data() + v.size(), dst);
        return ec == std::errc{} && p == v.data() + v.size();
    };
    while (pos <= s.size()) {
        const auto semi = s.find(';', pos);
        const auto item = s.substr(pos, semi == std::string_view::npos ? s.size() - pos : semi - pos);
        if (!item.empty()) {
            const auto eq = item.find('=');
            if (eq == std::string_view::npos)
                return Error{ErrorCode::Corrupt, "replay.input", "malformed input token"};
            const auto k = item.substr(0, eq), v = item.substr(eq + 1);
            bool ok = true;
            if (k == "w") ok = parseU32(v, in.width);
            else if (k == "h") ok = parseU32(v, in.height);
            else if (k == "lw") ok = parseU32(v, in.logicalWidth);
            else if (k == "lh") ok = parseU32(v, in.logicalHeight);
            else if (k == "dpi") ok = parseHexFloat(v, in.dpiScale);
            else if (k == "f") { ok = (v == "0" || v == "1"); in.focused = (v == "1"); }
            else if (k == "mx") ok = parseHexFloat(v, in.mouseX);
            else if (k == "my") ok = parseHexFloat(v, in.mouseY);
            else if (k == "mdx") ok = parseHexFloat(v, in.mouseDx);
            else if (k == "mdy") ok = parseHexFloat(v, in.mouseDy);
            else if (k == "wx") ok = parseHexFloat(v, in.wheelX);
            else if (k == "wy") ok = parseHexFloat(v, in.wheelY);
            else if (k == "kd") ok = parseBits(v, in.keysDown);
            else if (k == "kp") ok = parseBits(v, in.keysPressed);
            else if (k == "kr") ok = parseBits(v, in.keysReleased);
            else if (k == "md") ok = parseBits(v, in.mouseDown);
            else if (k == "mp") ok = parseBits(v, in.mousePressed);
            else if (k == "mr") ok = parseBits(v, in.mouseReleased);
            else if (k == "txt") ok = parseHexBytes(v, in.text);
            else if (k == "ml") in.mouseLocked = ok = v == "1";
            else if (k == "fs") in.fullscreen = ok = v == "1";
            else if (k == "end") in.closing = ok = v == "1";
            else if (k == "ti") in.textInput = ok = v == "1";
            else if (k == "ime") {
                const auto part = split(v);
                auto& c = in.composition.emplace();
                ok = part.size() == 3 && parseInt(part[0], c.cursor) && parseInt(part[1], c.length) && parseHexBytes(part[2], c.text);
            }
            else if (k == "clip") ok = parseHexBytes(v, in.clipboard.emplace());
            else if (k == "be") ok = parseHexBytes(v, in.bindingsError.emplace());
            else if (k == "pad") ok = parsePad(v, in);
            else if (k == "touch") ok = parseTouch(v, in);
            else ok = false;
            if (!ok) return Error{ErrorCode::Corrupt, "replay.input." + std::string(k), "invalid encoded input state"};
        }
        if (semi == std::string_view::npos) break;
        pos = semi + 1;
    }
    return in;
}

std::string encodeClock(const std::deque<double>& said) {
    std::string out;
    for (const double time : said) {
        char text[32];
        const auto end = std::to_chars(text, text + sizeof text, time).ptr;
        if (!out.empty()) out += ',';
        out.append(text, end);
    }
    return out;
}
bool decodeClock(std::string_view text, std::deque<double>& said) {
    for (const char *at = text.data(), *const end = at + text.size();; ++at) {
        double time = 0;
        const auto [next, error] = std::from_chars(at, end, time);
        if (error != std::errc{}) return false;
        said.push_back(time);
        if (next == end) return true;
        if (*next != ',') return false;
        at = next;
    }
}

std::string encodeSystemInfo(const script::SystemInfo& in) {
    std::string out = "lang=" + hexBytes(in.language) + ";at=" + std::to_string(in.display) + ";msaa=";
    for (std::size_t i = 0; i < in.sampleCounts.size(); ++i) out += (i ? "," : "") + std::to_string(in.sampleCounts[i]);
    if (in.server) out += ";server=1";
    for (const auto& a : in.arguments) out += ";arg=" + hexBytes(a);
    for (const auto& [name, problem] : in.native) out += ";native=" + hexBytes(name) + "," + hexBytes(problem);
    for (const auto& d : in.displays)
        out += ";display=" + hexBytes(d.name) + "," + std::to_string(d.x) + "," + std::to_string(d.y) + "," + std::to_string(d.width) + "," +
               std::to_string(d.height) + "," + hexFloat(d.refreshRate) + "," + hexFloat(d.scale);
    return out;
}

Result<script::SystemInfo> decodeSystemInfo(std::string_view s) {
    script::SystemInfo out;
    for (std::size_t pos = 0; pos < s.size();) {
        const auto semi = std::min(s.find(';', pos), s.size());
        const auto item = s.substr(pos, semi - pos);
        pos = semi + 1;
        const auto eq = std::min(item.find('='), item.size());
        const auto k = item.substr(0, eq), v = item.substr(std::min(eq + 1, item.size()));
        bool ok = false;
        if (k == "lang") ok = parseHexBytes(v, out.language);
        else if (k == "server") out.server = ok = v == "1";
        else if (k == "arg") ok = parseHexBytes(v, out.arguments.emplace_back());
        else if (k == "native") {
            const auto part = split(v);
            std::string name;
            ok = part.size() == 2 && parseHexBytes(part[0], name) && parseHexBytes(part[1], out.native[name]);
        }
        else if (k == "at") ok = parseInt(v, out.display);
        else if (k == "msaa") {
            out.sampleCounts.clear();
            ok = true;
            for (const auto n : split(v)) ok = parseInt(n, out.sampleCounts.emplace_back()) && ok;
        } else if (k == "display") {
            const auto part = split(v);
            auto& d = out.displays.emplace_back();
            ok = part.size() == 7 && parseHexBytes(part[0], d.name) && parseInt(part[1], d.x) && parseInt(part[2], d.y) && parseInt(part[3], d.width) &&
                 parseInt(part[4], d.height) && parseHexFloat(part[5], d.refreshRate) && parseHexFloat(part[6], d.scale);
        }
        if (!ok) return Error{ErrorCode::Corrupt, "replay.input.system." + std::string(k), "invalid encoded system information"};
    }
    return out;
}
}  // namespace haniya::runtime
