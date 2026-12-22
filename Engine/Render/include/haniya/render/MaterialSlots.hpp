#pragma once
// Material handles by submesh slot. The first few live inline because most meshes use one or two;
// there is no upper bound, and a slot that was never set reads as a null handle.
#include <haniya/render/Resources.hpp>
#include <algorithm>
#include <array>
#include <cstddef>
#include <vector>

namespace haniya::render {
class MaterialSlots {
public:
    static constexpr std::size_t inlineSlots = 4;

    // One past the last slot that was set.
    std::size_t size() const noexcept {
        std::size_t n = inlineSlots + more_.size();
        while (n && !(*this)[n - 1]) --n;
        return n;
    }
    MaterialHandle operator[](std::size_t slot) const noexcept {
        if (slot < inlineSlots) return inline_[slot];
        slot -= inlineSlots;
        return slot < more_.size() ? more_[slot] : MaterialHandle{};
    }
    // Writing past the end grows the list.
    MaterialHandle& operator[](std::size_t slot) {
        if (slot < inlineSlots) return inline_[slot];
        slot -= inlineSlots;
        if (slot >= more_.size()) more_.resize(slot + 1);
        return more_[slot];
    }
    void clear() noexcept {
        inline_.fill({});
        more_.clear();
    }
    bool operator==(const MaterialSlots& other) const noexcept {
        const auto n = std::max(size(), other.size());
        for (std::size_t i = 0; i < n; ++i)
            if ((*this)[i] != other[i]) return false;
        return true;
    }

private:
    std::array<MaterialHandle, inlineSlots> inline_{};
    std::vector<MaterialHandle> more_;
};
}
