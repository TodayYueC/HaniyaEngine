#pragma once
// Finds what was made before with the same content, so that it is kept, uploaded and drawn from once.
#include <haniya/base/Digest.hpp>
#include <haniya/render/Resources.hpp>
#include <algorithm>
#include <memory>
#include <span>
#include <unordered_map>

namespace haniya::render::detail {
// Sizes and a few words of every array: enough to tell nearly everything apart without reading it all.
class Sample {
public:
    template<class T> Sample& operator()(const std::vector<T>& values) {
        const auto bytes = std::as_bytes(std::span(values));
        hash_.u64(bytes.size());
        constexpr std::size_t words = 32;
        const auto step = std::max<std::size_t>(bytes.size() / words, 8);
        for (std::size_t at = 0; at + 8 <= bytes.size(); at += step) {
            std::uint64_t word;
            std::memcpy(&word, bytes.data() + at, 8);
            hash_.u64(word);
        }
        return *this;
    }
    Sample& operator()(std::uint64_t value) { hash_.u64(value); return *this; }
    std::uint64_t value() const { return hash_.value(); }
private:
    base::Hasher hash_;
};
inline std::uint64_t sampleOf(const MeshData& m) {
    Sample s;
    s(m.positions)(m.normals)(m.uvs)(m.uvs1)(m.colors)(m.tangents)(m.indices)(m.submeshes.size())(m.layout.attributes.size());
    for (const auto& stream : m.vertexStreams) s(stream);
    return s.value();
}
inline std::uint64_t sampleOf(const TextureData& t) {
    return Sample{}(t.width)(t.height)(t.layers)(std::uint64_t(t.format))(t.pixels)(t.mipPixels).value();
}
// Passes write into some textures, and glyphs are added to others where they are.
inline bool shareable(const MeshData&) { return true; }
inline bool shareable(const TextureData& t) { return !t.pixels.empty() && !writtenByGpu(t) && !t.append.previous; }

template<class T, class Stored>
class Twins {
public:
    // The one that was there first, or `made` itself.
    std::shared_ptr<const Stored> of(std::shared_ptr<const Stored> made) {
        if (!shareable(*made)) return made;
        const auto key = sampleOf(*made);
        for (auto [it, end] = known_.equal_range(key); it != end;) {
            const auto other = it->second.lock();
            if (!other) {
                it = known_.erase(it);
                continue;
            }
            if (static_cast<const T&>(*other) == static_cast<const T&>(*made)) return other;
            ++it;
        }
        if (known_.size() >= limit_) {
            std::erase_if(known_, [](const auto& each) { return each.second.expired(); });
            limit_ = std::max<std::size_t>(256, known_.size() * 2);
        }
        known_.emplace(key, made);
        return made;
    }
private:
    std::unordered_multimap<std::uint64_t, std::weak_ptr<const Stored>> known_;
    std::size_t limit_ = 256;  // Clears out what is gone when it has doubled.
};
}
