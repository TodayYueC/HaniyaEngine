#pragma once
// Small meshes keep their indices in shared buffers, so that one indirect call draws many of them.
#include <haniya/gpu/Gpu.hpp>

#include <algorithm>
#include <array>
#include <cstdint>
#include <iterator>
#include <map>
#include <optional>
#include <span>
#include <vector>

namespace haniya::renderer::detail {

class IndexPages {
public:
    struct Place {
        gpu::BufferHandle buffer;
        std::uint64_t offset = 0;
    };
    // Larger meshes gain nothing: their own triangles outweigh the call.
    static constexpr std::uint64_t largest = 256ull << 10;

    base::Result<Place> add(gpu::Device& device, std::span<const std::byte> indices, bool wide) {
        const auto bytes = (indices.size() + 15) / 16 * 16;
        auto& pages = pages_[wide];
        Page* page = nullptr;
        std::map<std::uint64_t, std::uint64_t>::iterator gap;
        for (auto& each : pages) {
            gap = std::ranges::find_if(each.free, [&](const auto& f) { return f.second >= bytes; });
            if (gap == each.free.end()) continue;
            page = &each;
            break;
        }
        if (!page) {
            // The first pages are small, since a small game needs no more.
            const auto size = std::max<std::uint64_t>(bytes, (64ull << 10) << std::min<std::size_t>(pages.size(), 4));
            auto made = device.createBuffer({size, gpu::Index | gpu::Storage | gpu::TransferDestination, gpu::Memory::Device, "mesh indices", device.needs().meshUsage});
            if (auto* e = std::get_if<base::Error>(&made)) return *e;
            page = &pages.emplace_back(Page{std::get<gpu::BufferHandle>(made), size, {{0, size}}});
            gap = page->free.begin();
        }
        const Place place{page->buffer, gap->first};
        if (auto up = device.upload(place.buffer, indices, place.offset); auto* e = std::get_if<base::Error>(&up)) return *e;
        const auto left = gap->second - bytes;
        page->free.erase(gap);
        if (left) page->free.emplace(place.offset + bytes, left);
        return place;
    }

    // A list that was recorded with the mesh cannot be submitted any more, so the space is free at once.
    void remove(gpu::Device& device, const Place& place, std::uint64_t size, bool wide) {
        auto& pages = pages_[wide];
        const auto page = std::ranges::find_if(pages, [&](const Page& p) { return p.buffer.index == place.buffer.index && p.buffer.generation == place.buffer.generation; });
        auto at = page->free.emplace(place.offset, (size + 15) / 16 * 16).first;
        if (const auto next = std::next(at); next != page->free.end() && at->first + at->second == next->first) {
            at->second += next->second;
            page->free.erase(next);
        }
        if (at != page->free.begin())
            if (const auto before = std::prev(at); before->first + before->second == at->first) {
                before->second += at->second;
                page->free.erase(at);
                at = before;
            }
        if (at->second != page->size) return;
        device.destroy(page->buffer);
        pages.erase(page);
    }

private:
    struct Page {
        gpu::BufferHandle buffer;
        std::uint64_t size = 0;
        std::map<std::uint64_t, std::uint64_t> free;  // offset and size of every gap
    };
    std::array<std::vector<Page>, 2> pages_;  // of 16 and of 32 bits
};

}  // namespace haniya::renderer::detail
