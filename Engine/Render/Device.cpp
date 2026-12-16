#include <haniya/render/Device.hpp>
#include <algorithm>
#include <chrono>
#include <vector>

namespace haniya::render {
Status DeviceCache::prepare(const Frame& frame, double* uploadMs) {
    using Clock = std::chrono::steady_clock;
    if (uploadMs) *uploadMs = 0;
    if (closed_) return Error{ErrorCode::Locked, "device", "the device cache was shut down"};
    if (store_ && store_ != frame.store)
        return Error{ErrorCode::ForeignHandle, "device", "frame belongs to a different resource store"};
    if (frame.meshes.size() != frame.meshSources.size() || frame.meshes.size() > frame.items.size())
        return Error{ErrorCode::InvalidValue, "device", "incomplete mesh source table"};
    if (inFlight_.contains(frame.key.frame))
        return Error{ErrorCode::Conflict, "device", "frame " + std::to_string(frame.key.frame) + " is already in flight"};
    std::vector<Entry*> used;
    used.reserve(frame.meshes.size() + frame.textures.size());
    std::vector<Key> uploaded;
    auto rollback = [&] {
        for (const auto& k : uploaded) {
            device_->destroy(entries_.at(k).object);
            entries_.erase(k);
            ++destroyed_;
        }
    };
    auto ensure = [&](const Key& key, auto&& upload) -> Status {
        if (auto found = entries_.find(key); found != entries_.end()) {
            ++cacheHits_;
            used.push_back(&found->second);
            return {};
        }
        ++cacheMisses_;
        const auto start = uploadMs ? Clock::now() : Clock::time_point{};
        auto object = upload();
        if (uploadMs) *uploadMs += std::chrono::duration<double, std::milli>(Clock::now() - start).count();
        if (auto* error = std::get_if<Error>(&object)) return *error;
        entries_[key] = {std::get<std::uint64_t>(object), frame.key.frame};
        uploaded.push_back(key);
        ++created_;
        return {};
    };
    for (std::size_t i = 0; i < frame.meshes.size(); ++i) {
        auto handle = frame.meshes[i].first;
        const auto& source = frame.meshSources[i];
        if (auto error = ensure({0, handle.slot, handle.generation, source.version}, [&] { return device_->upload(*source.data); })) {
            rollback();
            return error;
        }
    }
    for (const auto& [handle, data] : frame.textures)
        if (auto error = ensure({1, handle.slot, handle.generation, 1}, [&] { return device_->upload(*data); })) {
            rollback();
            return error;
        }
    for (auto* entry : used) entry->lastUsed = std::max(entry->lastUsed, frame.key.frame);
    duplicateMeshes_ += frame.items.size() - frame.meshes.size();
    store_ = frame.store;
    inFlight_.insert(frame.key.frame);
    return {};
}

std::uint64_t DeviceCache::object(MeshHandle mesh, std::uint64_t version) const {
    auto it = entries_.find({0, mesh.slot, mesh.generation, version});
    return it == entries_.end() ? 0 : it->second.object;
}

std::uint64_t DeviceCache::object(TextureHandle texture) const {
    auto it = entries_.find({1, texture.slot, texture.generation, 1});
    return it == entries_.end() ? 0 : it->second.object;
}

void DeviceCache::complete(std::uint64_t frame, const Resources& resources) {
    if (resources.id() != store_) return;
    inFlight_.erase(frame);
    for (auto it = entries_.begin(); it != entries_.end();) {
        const auto [kind, slot, generation, version] = it->first;
        const bool current = kind == 0 ? resources.version(MeshHandle{slot, generation}) == version
                                       : resources.texture(TextureHandle{slot, generation}) != nullptr;
        // In use while any unfinished frame at or before its last use exists.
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

DeviceStats DeviceCache::stats() const {
    return {entries_.size(), inFlight_.size(), created_, destroyed_, cacheHits_, cacheMisses_, duplicateMeshes_};
}
}
