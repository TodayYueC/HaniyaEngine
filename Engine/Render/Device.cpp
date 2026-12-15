#include <haniya/render/Device.hpp>
#include <algorithm>
#include <vector>

namespace haniya::render {
Status DeviceCache::prepare(const Frame& frame) {
    if (closed_) return Error{ErrorCode::Locked, "device", "the device cache was shut down"};
    if (inFlight_.contains(frame.key.frame)) return Error{ErrorCode::Conflict, "device", "frame " + std::to_string(frame.key.frame) + " is already in flight"};
    std::vector<Key> uploaded;
    for (const auto& item : frame.items) {
        const Key key{item.mesh.slot, item.mesh.generation, item.meshVersion};
        if (entries_.contains(key)) continue;
        auto object = device_->upload(*item.data);
        if (auto* error = std::get_if<Error>(&object)) {
            for (const auto& k : uploaded) {
                device_->destroy(entries_.at(k).object);
                entries_.erase(k);
                ++destroyed_;
            }
            return *error;
        }
        entries_[key] = {std::get<std::uint64_t>(object), frame.key.frame};
        uploaded.push_back(key);
        ++created_;
    }
    for (const auto& item : frame.items) {
        auto& entry = entries_.at({item.mesh.slot, item.mesh.generation, item.meshVersion});
        entry.lastUsed = std::max(entry.lastUsed, frame.key.frame);
    }
    inFlight_.insert(frame.key.frame);
    return {};
}

std::uint64_t DeviceCache::object(MeshHandle mesh, std::uint64_t version) const {
    auto it = entries_.find({mesh.slot, mesh.generation, version});
    return it == entries_.end() ? 0 : it->second.object;
}

void DeviceCache::complete(std::uint64_t frame, const Resources& resources) {
    inFlight_.erase(frame);
    for (auto it = entries_.begin(); it != entries_.end();) {
        const auto [slot, generation, version] = it->first;
        const bool current = resources.version(MeshHandle{slot, generation}) == version;
        // In use while any unfinished frame at or after its last use exists.
        const bool used = std::any_of(inFlight_.begin(), inFlight_.end(), [&](std::uint64_t f) { return f <= it->second.lastUsed; });
        if (!current && !used) {
            device_->destroy(it->second.object);
            ++destroyed_;
            it = entries_.erase(it);
        } else {
            ++it;
        }
    }
}

void DeviceCache::shutdown() {
    if (closed_) return;
    for (const auto& [key, entry] : entries_) {
        device_->destroy(entry.object);
        ++destroyed_;
    }
    entries_.clear();
    inFlight_.clear();
    closed_ = true;
}

DeviceStats DeviceCache::stats() const { return {entries_.size(), inFlight_.size(), created_, destroyed_}; }
}
