// What the steps of `haniya v2` sound like: measured always, written to a file on request.
#include "V2Host.hpp"
#include "V2InputJson.hpp"
#include "V2Sound.hpp"
#include <haniya/base/Paths.hpp>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>

namespace haniya {
namespace {
constexpr std::uint32_t rate = 48000;

void writeWav(const std::filesystem::path& file, const std::vector<float>& samples) {
    std::string out;
    const auto put = [&](auto value) { out.append(reinterpret_cast<const char*>(&value), sizeof value); };
    const auto bytes = std::uint32_t(samples.size() * 2);
    out += "RIFF";
    put(bytes + 36);
    out += "WAVEfmt ";
    put(std::uint32_t(16));
    put(std::uint16_t(1));  // Whole numbers
    put(std::uint16_t(2));  // for left and right,
    put(rate);
    put(rate * 4);
    put(std::uint16_t(4));
    put(std::uint16_t(16));  // of 16 bits.
    out += "data";
    put(bytes);
    for (const float s : samples) put(std::int16_t(std::lround(s * 32767.0f)));
    std::ofstream stream(file, std::ios::binary);
    if (!stream.write(out.data(), std::streamsize(out.size())).flush()) throw std::runtime_error("cannot write " + base::pathText(file));
}
}  // namespace

void V2Host::hear() {
    auto& h = heard;
    h.owed += double(rate) / session->manifest().tickHz;
    const auto frames = std::size_t(h.owed);
    h.owed -= double(frames);
    h.block.resize(frames * 2);
    h.mixer->mix(h.block, true);
    h.frames += frames;
    for (const float s : h.block) {
        h.peak = std::max(h.peak, std::abs(s));
        h.squares += double(s) * s;
    }
    if (h.keep) h.kept.insert(h.kept.end(), h.block.begin(), h.block.end());
}

V2Host::Json V2Host::audio(const Json& op) {
    auto& h = heard;
    auto out = v2input::soundsJson(session->drainAudio(), session->drainSoundControls());
    const auto stats = h.mixer->stats();
    const auto n = std::max<std::uint64_t>(h.frames, 1);
    out["heard"] = {{"seconds", double(h.frames) / rate}, {"peak", h.peak}, {"rms", std::sqrt(h.squares / double(n * 2))},
                    {"playing", stats.active}, {"ranOut", stats.starved - h.starved}};
    if (op.contains("path")) {
        if (!h.keep) throw std::invalid_argument("audio.path: nothing was kept; put {\"op\": \"audio\", \"keep\": true} before the steps to hear");
        writeWav(base::pathOf(op.at("path").get<std::string>()), h.kept);
        out["heard"]["file"] = op.at("path");
    }
    if (op.contains("keep")) h.keep = op.at("keep").get<bool>();
    h.kept.clear();
    h.frames = 0;
    h.peak = 0;
    h.squares = 0;
    h.starved = stats.starved;
    return out;
}
}  // namespace haniya
