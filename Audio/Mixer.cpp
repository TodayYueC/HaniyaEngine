#include "Mixer.hpp"
#include "Engine/AssetPath.hpp"
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <stdexcept>

namespace haniya {
namespace {
namespace fs = std::filesystem;
static_assert(std::endian::native == std::endian::little);

std::vector<std::int16_t> decode(const fs::path& path, const std::string& name) {
    const auto size = fs::file_size(path);
    auto check = [&](bool ok) {
        if (!ok) throw std::invalid_argument(name + ": expected 48 kHz mono PCM16 WAV, up to 10 seconds");
    };
    check(size >= 44 && size <= 2*1024*1024);
    std::vector<unsigned char> bytes(static_cast<std::size_t>(size));
    check(bool(std::ifstream(path,std::ios::binary).read(reinterpret_cast<char*>(bytes.data()),bytes.size())));
    auto number = [&](std::size_t offset, unsigned count = 4) {
        unsigned result = 0;
        std::memcpy(&result,bytes.data()+offset,count);
        return result;
    };
    auto tag = [&](std::size_t offset, const char* key) {
        return std::memcmp(bytes.data()+offset,key,4) == 0;
    };
    check(tag(0,"RIFF") && number(4) == size-8 && tag(8,"WAVE"));
    bool format = false;
    std::vector<std::int16_t> pcm;
    for (std::size_t pos = 12; pos < size;) {
        check(size-pos >= 8);
        const auto length = number(pos+4);
        const auto data = pos+8;
        check(length <= size-data);
        if (tag(pos,"fmt ")) {
            check(!format && length >= 16 && number(data,2) == 1 && number(data+2,2) == 1 &&
                  number(data+4) == sampleRate && number(data+8) == sampleRate*2 &&
                  number(data+12,2) == 2 && number(data+14,2) == 16);
            format = true;
        } else if (tag(pos,"data")) {
            check(format && pcm.empty() && length && length%2 == 0 && length <= 20*sampleRate);
            pcm.resize(length/2);
            std::memcpy(pcm.data(),bytes.data()+data,length);
        }
        pos = data + length + (length & 1u);
        check(pos <= size);
    }
    check(!pcm.empty());
    return pcm;
}
}

SoundBank::SoundBank(const Scene& scene, const fs::path& sceneFile) : cues_(scene.audio) {
    for (const auto& cue : cues_) {
        if (cue.path.empty() || clips_.contains(cue.path)) continue;
        const auto root = fs::canonical(fs::absolute(sceneFile).parent_path());
        clips_.emplace(cue.path,decode(resolveAsset(root,cue.path),cue.path));
    }
}

nlohmann::json SoundBank::manifest() const {
    auto result = nlohmann::json::array();
    for (const auto& [path,data] : clips_)
        result.push_back({{"path",path},{"sampleRate",sampleRate},{"frames",data.size()}});
    return result;
}

void Mixer::reset() {
    voices_ = {};
    cursor_ = tick_ = clipped_ = dropped_ = 0;
}

void Mixer::render(std::span<const GameEvent> events, AudioBlock& output) {
    ++tick_;
    while (cursor_ < events.size() && events[cursor_].tick <= tick_) {
        const auto& cue = bank_.cues_.at(std::size_t(events[cursor_++].trigger));
        if (cue.path.empty() || cue.gain == 0) continue;
        auto slot = std::find_if(voices_.begin(),voices_.end(),[](const Voice& v) { return v.samples.empty(); });
        if (slot == voices_.end()) { ++dropped_; continue; }
        slot->samples = bank_.clips_.at(cue.path);
        slot->left = cue.gain * std::sqrt((1-cue.pan)*.5f);
        slot->right = cue.gain * std::sqrt((1+cue.pan)*.5f);
    }
    std::array<float,framesPerTick*2> mix{};
    for (auto& voice : voices_) {
        const auto count = std::min<std::size_t>(framesPerTick,voice.samples.size());
        for (std::size_t i = 0; i < count; ++i) {
            mix[i*2] += voice.samples[i]*voice.left;
            mix[i*2+1] += voice.samples[i]*voice.right;
        }
        voice.samples = voice.samples.subspan(count);
    }
    for (std::size_t i = 0; i < mix.size(); ++i) {
        if (mix[i] < -32768 || mix[i] > 32767) ++clipped_;
        output[i] = std::int16_t(std::lround(std::clamp(mix[i],-32768.f,32767.f)));
    }
}

nlohmann::json mixToWave(const SoundBank& bank, std::span<const GameEvent> events,
                         std::uint64_t ticks, const fs::path& path) {
    if (path.extension() != ".wav" || ticks > 36000) throw std::invalid_argument("expected .wav and at most 36000 ticks");
    const auto frames = unsigned(ticks)*framesPerTick;
    const auto length = frames*4;
    char header[44] = "RIFF    WAVEfmt ";
    auto put = [&](int offset, unsigned value, int bytes = 4) { std::memcpy(header+offset,&value,bytes); };
    put(4,36+length); put(16,16); put(20,1,2); put(22,2,2);
    put(24,sampleRate); put(28,sampleRate*4); put(32,4,2); put(34,16,2);
    std::memcpy(header+36,"data",4);
    put(40,length);
#ifdef _WIN32
    std::FILE* file = nullptr;
    _wfopen_s(&file,path.c_str(),L"wbx");
#else
    auto* file = std::fopen(path.c_str(),"wbx");
#endif
    if (!file) throw std::runtime_error("choose a new writable WAV path");
    Mixer mixer(bank);
    AudioBlock block;
    bool ok = std::fwrite(header,sizeof(header),1,file) == 1;
    int peak = 0;
    while (ok && mixer.tick() < ticks) {
        mixer.render(events,block);
        for (auto sample : block) peak = std::max(peak,std::abs(int(sample)));
        ok = std::fwrite(block.data(),sizeof(block),1,file) == 1;
    }
    if (std::fclose(file) != 0 || !ok) throw std::runtime_error("WAV write failed");
    return {{"frames",frames},{"sampleRate",sampleRate},{"channels",2},{"peak",peak},
            {"clippedSamples",mixer.clipped()},{"droppedVoices",mixer.dropped()}};
}
}
