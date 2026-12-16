#include "Mixer.hpp"
#include "Engine/AssetPath.hpp"
#include "Engine/Formats.hpp"
#include <memory>
#include "external/dr_mp3.h"
#define STB_VORBIS_HEADER_ONLY
#include "external/stb_vorbis.c"
// The raylib target enables SUPPORT_FILEFORMAT_FLAC.
#include "external/dr_flac.h"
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
        if (!ok) throw std::invalid_argument(name + ": invalid audio (mono/stereo, 8-192 kHz, max 10 seconds and 8 MiB)");
    };
    const auto type = audioFormat(name);
    check(!type.empty() && size >= 12 && size <= 8*1024*1024);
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
    unsigned rate = 0, channels = 0;
    std::vector<short> pcm;
    auto prepare = [&](unsigned hz, unsigned ch, std::uint64_t frames) {
        check(hz >= 8000 && hz <= 192000 && (ch == 1 || ch == 2));
        check(frames && frames <= hz*10);
        rate = hz;
        channels = ch;
        pcm.resize(std::size_t(frames)*ch);
    };
    if (type == ".flac") {
        check(tag(0,"fLaC") && size >= 42 && (bytes[4]&127) == 0);
        std::unique_ptr<drflac,decltype(&drflac_close)> file(
            drflac_open_memory(bytes.data(),bytes.size(),nullptr),drflac_close);
        check(bool(file));
        prepare(file->sampleRate,file->channels,file->totalPCMFrameCount);
        check(drflac_read_pcm_frames_s16(file.get(),file->totalPCMFrameCount,pcm.data()) == file->totalPCMFrameCount);
        check(!drflac_read_pcm_frames_s16(file.get(),1,nullptr));
    } else if (type == ".ogg") {
        check(tag(0,"OggS"));
        std::vector<char> arena(8*1024*1024);
        stb_vorbis_alloc alloc{arena.data(),int(arena.size())};
        std::unique_ptr<stb_vorbis,decltype(&stb_vorbis_close)> file(
            stb_vorbis_open_memory(bytes.data(),int(size),nullptr,&alloc),stb_vorbis_close);
        check(bool(file));
        const auto info = stb_vorbis_get_info(file.get());
        const auto frames = stb_vorbis_stream_length_in_samples(file.get());
        prepare(info.sample_rate,info.channels,frames);
        check(stb_vorbis_get_samples_short_interleaved(file.get(),info.channels,pcm.data(),int(pcm.size())) == int(frames));
        check(stb_vorbis_get_error(file.get()) == VORBIS__no_error);
    } else if (type == ".mp3") {
        check(!std::memcmp(bytes.data(),"ID3",3) || (bytes[0] == 255 && (bytes[1]&0xe0) == 0xe0));
        drmp3 decoder{};
        check(drmp3_init_memory(&decoder,bytes.data(),bytes.size(),nullptr));
        std::unique_ptr<drmp3,decltype(&drmp3_uninit)> guard(&decoder,drmp3_uninit);
        prepare(decoder.sampleRate,decoder.channels,10ull*decoder.sampleRate);
        const auto frames = drmp3_read_pcm_frames_s16(&decoder,10*rate,pcm.data());
        short extra[2];
        check(frames && !drmp3_read_pcm_frames_s16(&decoder,1,extra));
        pcm.resize(std::size_t(frames)*channels);
    } else {
        check(type == ".wav" && tag(0,"RIFF") && number(4) == size-8 && tag(8,"WAVE"));
        unsigned stride = 0;
        for (std::size_t pos = 12; pos < size;) {
            check(size-pos >= 8);
            const auto length = number(pos+4);
            const auto data = pos+8;
            check(length <= size-data);
            if (tag(pos,"fmt ")) {
                check(!stride && length >= 16 && number(data,2) == 1);
                channels = number(data+2,2);
                rate = number(data+4);
                const auto bits = number(data+14,2);
                check((channels == 1 || channels == 2) && (bits == 8 || bits == 16 || bits == 24 || bits == 32));
                stride = channels*(bits/8);
                check(number(data+12,2) == stride && number(data+8) == rate*stride);
            } else if (tag(pos,"data")) {
                check(stride && pcm.empty() && length%stride == 0);
                prepare(rate,channels,length/stride);
                // Integer PCM only. WAV stores 8-bit samples unsigned; for signed
                // 16/24/32-bit samples keep the high two bytes, as dr_wav does.
                const auto width = stride/channels;
                for (std::size_t i = 0; i < pcm.size(); ++i) {
                    const auto end = data + (i+1)*width;
                    pcm[i] = width == 1 ? short((int(bytes[end-1])-128)*256)
                                       : short(number(end-2,2));
                }
            }
            pos = data + length;
            if (pos < size) pos += length & 1u;
        }
        check(!pcm.empty());
    }
    // Interleave stereo at the bank boundary; duplicate mono for equal-power panning.
    const auto frames = pcm.size()/channels;
    const auto count = (frames*std::uint64_t(sampleRate)+rate-1)/rate;
    std::vector<std::int16_t> output(std::size_t(count)*2);
    for (std::size_t i = 0; i < count; ++i) {
        const auto phase = std::uint64_t(i)*rate;
        const auto a = std::size_t(phase/sampleRate);
        const auto b = std::min(a+1,frames-1);
        const double t = double(phase%sampleRate)/sampleRate;
        for (unsigned c = 0; c < 2; ++c) {
            const auto x = pcm[a*channels+c%channels], y = pcm[b*channels+c%channels];
            output[2*i+c] = std::int16_t(std::lround(x+(y-x)*t));
        }
    }
    return output;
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
        result.push_back({{"path",path},{"sampleRate",sampleRate},{"frames",data.size()/2}});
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
        const auto count = std::min<std::size_t>(framesPerTick,voice.samples.size()/2);
        for (std::size_t i = 0; i < count; ++i) {
            mix[i*2] += voice.samples[i*2]*voice.left;
            mix[i*2+1] += voice.samples[i*2+1]*voice.right;
        }
        voice.samples = voice.samples.subspan(count*2);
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
