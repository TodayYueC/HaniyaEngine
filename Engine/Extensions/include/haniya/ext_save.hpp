#pragma once
// Everything a native library knows as bytes, for capture and restore of a package. The same words write and read:
//   template<class IO, class T> void body(IO& io, T& b) { io.entity(b.entity), io(b.speed), io.text(b.name); io.list(b.parts, [&](auto& p) { io(p); }); }
#include <haniya/ext_table.hpp>
#include <unordered_map>

namespace haniya::ext {
struct Writer {
    static constexpr bool reads = false;
    std::string bytes;
    std::vector<uint64_t>& entities;  // Each once; the script turns them into names that last and back.
    std::unordered_map<uint64_t, uint32_t> known{};
    template<class T> void operator()(const T& v) {
        static_assert(std::is_trivially_copyable_v<T>);
        bytes.append(reinterpret_cast<const char*>(&v), sizeof(T));
    }
    uint32_t numberOf(uint64_t e) {
        if (!e) return ~0u;
        const auto [at, fresh] = known.try_emplace(e, static_cast<uint32_t>(entities.size()));
        if (fresh) entities.push_back(e);
        return at->second;
    }
    void entity(const uint64_t& e) { (*this)(numberOf(e)); }
    void text(const std::string& s) { (*this)(static_cast<uint32_t>(s.size())), bytes += s; }
    template<class List, class Each> void list(const List& all, Each&& each) {
        (*this)(static_cast<uint32_t>(all.size()));
        for (const auto& one : all) each(one);
    }
};

struct Reader {
    static constexpr bool reads = true;
    std::string_view bytes;
    const std::vector<uint64_t>& entities;  // What they are now; 0 for those that are gone.
    std::string_view take(std::size_t size) {
        if (bytes.size() < size) wrong("the saved state of a package is damaged", HANIYA_EXT_CORRUPT);
        const auto out = bytes.substr(0, size);
        bytes.remove_prefix(size);
        return out;
    }
    template<class T> void operator()(T& v) {
        static_assert(std::is_trivially_copyable_v<T>);
        std::memcpy(&v, take(sizeof(T)).data(), sizeof(T));
    }
    uint64_t named(uint64_t at) const {
        if (static_cast<uint32_t>(at) == ~0u) return 0;
        if (at >= entities.size()) wrong("the saved state of a package is damaged", HANIYA_EXT_CORRUPT);
        return entities[static_cast<std::size_t>(at)];
    }
    void entity(uint64_t& e) {
        uint32_t at = 0;
        (*this)(at);
        e = named(at);
    }
    void text(std::string& s) {
        uint32_t size = 0;
        (*this)(size);
        s = take(size);
    }
    template<class List, class Each> void list(List& all, Each&& each) {
        uint32_t n = 0;
        (*this)(n);
        for (all.clear(); n--;) {
            typename List::value_type one{};
            each(one);
            all.push_back(std::move(one));
        }
    }
};
}  // namespace haniya::ext
