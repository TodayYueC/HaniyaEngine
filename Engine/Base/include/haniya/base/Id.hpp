#pragma once
#include <array>
#include <compare>
#include <cstdint>
#include <limits>
#include <optional>
#include <haniya/base/Result.hpp>

namespace haniya::base {
template<class Tag>
class Id {
    std::array<std::uint8_t,16> bytes_{};
    Id() = default;
public:
    bool operator==(const Id&) const = default;
    auto operator<=>(const Id&) const = default;
    static std::optional<Id> decode(std::string_view s) noexcept {
        if (s.size() != 32) return {};
        Id id;
        bool any = false;
        for (std::size_t i=0; i<s.size(); ++i) {
            const auto digit = std::string_view("0123456789abcdef").find(s[i]);
            if (digit == std::string_view::npos) return {};
            any |= digit != 0;
            auto& b = id.bytes_[i/2];
            b = static_cast<std::uint8_t>(b*16 + digit);
        }
        if (!any) return {};
        return id;
    }
    std::string text() const {
        constexpr char hex[] = "0123456789abcdef";
        std::string s;
        s.reserve(32);
        for (auto b : bytes_) {
            s += hex[b >> 4];
            s += hex[b & 15];
        }
        return s;
    }
};

using ProjectId = Id<struct ProjectTag>;
using SceneId = Id<struct SceneTag>;
using ObjectId = Id<struct ObjectTag>;
using AssetId = Id<struct AssetTag>;

template<class T>
[[nodiscard]] Result<T> parseId(std::string_view value, std::string path) {
    if (auto id = T::decode(value)) return *id;
    return Error{ErrorCode::InvalidId,path,"expected nonzero 32-digit lowercase hex ID"};
}

struct EntityHandle {
    std::uint64_t world{};
    std::uint32_t slot{};
    std::uint32_t generation{};
    bool operator==(const EntityHandle&) const = default;
    constexpr bool valid() const noexcept { return world && generation; }
    [[nodiscard]] constexpr std::optional<EntityHandle> recycled() const noexcept {
        if (!valid() || generation == std::numeric_limits<std::uint32_t>::max()) return {};
        return EntityHandle{world,slot,generation+1};
    }
};

struct Tick {
    std::uint64_t value{};
    bool operator==(const Tick&) const = default;
    [[nodiscard]] constexpr std::optional<Tick> next() const noexcept {
        if (value == std::numeric_limits<std::uint64_t>::max()) return {};
        return Tick{value+1};
    }
};
}
