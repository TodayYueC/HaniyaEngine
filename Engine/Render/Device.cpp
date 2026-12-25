#include <haniya/render/Device.hpp>
#include <algorithm>
#include <chrono>
#include <utility>
#include <vector>

namespace haniya::render {
namespace {
void mergeRanges(std::vector<ByteRange>& dst, const std::vector<ByteRange>& src) {
    dst.insert(dst.end(), src.begin(), src.end());
    if (dst.size() <= 1) return;
    std::sort(dst.begin(), dst.end(), [](const ByteRange& a, const ByteRange& b) {
        return a.offset != b.offset ? a.offset < b.offset : a.size < b.size;
    });
    std::vector<ByteRange> out;
    out.reserve(dst.size());
    for (const auto& r : dst) {
        if (r.size == 0) continue;
        if (!out.empty() && r.offset <= out.back().offset + out.back().size) {
            const auto end = std::max(out.back().offset + out.back().size, r.offset + r.size);
            out.back().size = end - out.back().offset;
        } else {
            out.push_back(r);
        }
    }
    dst = std::move(out);
}
void mergeVertexPatches(std::vector<VertexPatch>& dst, const std::vector<VertexPatch>& src) {
    for (const auto& vp : src) {
        std::vector<ByteRange> perStream;
        for (const auto& cur : dst)
            if (cur.stream == vp.stream) perStream.push_back(cur.range);
        mergeRanges(perStream, {vp.range});
        std::erase_if(dst, [&](const VertexPatch& cur) { return cur.stream == vp.stream; });
        for (const auto& r : perStream) dst.push_back({vp.stream, r});
    }
}
}  // namespace

template<class T>
Result<std::uint64_t> DeviceCache::take(const std::shared_ptr<const T>& source, double* uploadMs) {
    if (const auto known = bySource_.find(source.get()); known != bySource_.end()) {
        auto& object = objects_.at(known->second);
        if (object.source.lock() == source) {
            ++object.uses;
            return known->second;
        }
    }
    using Clock = std::chrono::steady_clock;
    const auto start = uploadMs ? Clock::now() : Clock::time_point{};
    auto made = device_->upload(*source);
    if (uploadMs) *uploadMs += std::chrono::duration<double, std::milli>(Clock::now() - start).count();
    if (auto* id = std::get_if<std::uint64_t>(&made)) {
        objects_[*id] = {};
        moved(*id, source);
        ++created_;
    }
    return made;
}

void DeviceCache::moved(std::uint64_t id, const std::shared_ptr<const void>& source) {
    auto& object = objects_.at(id);
    if (const auto old = bySource_.find(object.at); old != bySource_.end() && old->second == id) bySource_.erase(old);
    object.source = source;
    object.at = source.get();
    bySource_[source.get()] = id;
}

void DeviceCache::hold(const std::shared_ptr<const void>& source, std::uint64_t id) {
    const auto known = bySource_.find(source.get());
    if (closed_ || (known != bySource_.end() && objects_.at(known->second).source.lock() == source)) return device_->destroy(id);
    objects_[id] = {};
    moved(id, source);
    ++created_;
    held_.push_back(id);
}

void DeviceCache::drop(std::uint64_t id) {
    auto& object = objects_.at(id);
    if (--object.uses) return;
    if (const auto known = bySource_.find(object.at); known != bySource_.end() && known->second == id) bySource_.erase(known);
    objects_.erase(id);
    device_->destroy(id);
    ++destroyed_;
}

Status DeviceCache::stageTexture(const Resources& resources, TextureHandle texture) {
    if (closed_) return Error{ErrorCode::Locked, "device", "the device cache was shut down"};
    if (store_ && store_ != resources.id())
        return Error{ErrorCode::ForeignHandle, "device", "texture belongs to a different resource store"};
    const auto source = resources.staged(texture);
    if (!source || resources.texture(texture))
        return Error{ErrorCode::InvalidValue, "device", "expected a pending texture"};
    const Key key{1, texture.slot, texture.generation, 1};
    if (entries_.contains(key)) return {};
    auto object = take(source);
    if (auto* error = std::get_if<Error>(&object)) return *error;
    entries_.emplace(key, Entry{std::get<std::uint64_t>(object), 0});
    store_ = resources.id();
    return {};
}

Status DeviceCache::ensureTexture(const Resources& resources, TextureHandle texture, std::uint64_t frame) {
    if (closed_) return Error{ErrorCode::Locked, "device", "the device cache was shut down"};
    if (store_ && store_ != resources.id())
        return Error{ErrorCode::ForeignHandle, "device", "texture belongs to a different resource store"};
    const auto source = resources.share(texture);
    if (!source) return Error{ErrorCode::StaleHandle, "device", "texture handle is stale or uncommitted"};
    const Key key{1, texture.slot, texture.generation, resources.version(texture)};
    if (auto it = entries_.find(key); it != entries_.end()) {
        ++cacheHits_;
        it->second.lastUsed = std::max(it->second.lastUsed, frame);
        return {};
    }
    ++cacheMisses_;
    auto object = take(source);
    if (auto* error = std::get_if<Error>(&object)) return *error;
    entries_.emplace(key, Entry{std::get<std::uint64_t>(object), frame});
    store_ = resources.id();
    return {};
}

Status DeviceCache::ensureBuffer(const Resources& resources, BufferHandle buffer, std::uint64_t frame) {
    if (closed_) return Error{ErrorCode::Locked, "device", "the device cache was shut down"};
    if (store_ && store_ != resources.id())
        return Error{ErrorCode::ForeignHandle, "device", "buffer belongs to a different resource store"};
    const auto source = resources.share(buffer);
    if (!source) return Error{ErrorCode::StaleHandle, "device", "buffer handle is stale or uncommitted"};
    const Key key{2, buffer.slot, buffer.generation, resources.version(buffer)};
    if (auto it = entries_.find(key); it != entries_.end()) {
        ++cacheHits_;
        it->second.lastUsed = std::max(it->second.lastUsed, frame);
        return {};
    }
    ++cacheMisses_;
    auto object = take(source);
    if (auto* error = std::get_if<Error>(&object)) return *error;
    entries_.emplace(key, Entry{std::get<std::uint64_t>(object), frame});
    store_ = resources.id();
    return {};
}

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
    used.reserve(frame.meshes.size() + frame.textures.size() + frame.buffers.size());
    std::vector<Key> uploaded;
    auto rollback = [&] {
        for (const auto& k : uploaded) {
            drop(entries_.at(k).object);
            entries_.erase(k);
        }
    };
    auto ensure = [&](const Key& key, const auto& source) -> Status {
        if (auto found = entries_.find(key); found != entries_.end()) {
            ++cacheHits_;
            used.push_back(&found->second);
            return {};
        }
        ++cacheMisses_;
        auto object = take(source, uploadMs);
        if (auto* error = std::get_if<Error>(&object)) return *error;
        entries_[key] = {std::get<std::uint64_t>(object), frame.key.frame};
        uploaded.push_back(key);
        return {};
    };
    // Another resource may still need what a shared object holds.
    auto isIdle = [&](const Entry& e) { return !shared(e.object) && (inFlight_.empty() || *inFlight_.begin() > e.lastUsed); };

    // Collect candidate in-place mesh/buffer patches; execute them only after all non-mutating
    // full uploads succeed so rollback never leaves a mutated predecessor behind.
    struct PendingMeshPatch {
        std::size_t index;
        Key oldKey, newKey;
        std::vector<VertexPatch> vertices;
        std::vector<ByteRange> indices;
    };
    std::vector<PendingMeshPatch> meshPatches;
    for (std::size_t i = 0; i < frame.meshes.size(); ++i) {
        const auto handle = frame.meshes[i].first;
        const auto& source = frame.meshSources[i];
        const Key key{0, handle.slot, handle.generation, source.version};
        if (!entries_.contains(key) && !source.deltas.empty() && source.deltas.back().toVersion == source.version) {
            std::size_t matchIdx = source.deltas.size();
            Key oldKey{};
            for (std::size_t d = source.deltas.size(); d-- > 0;) {
                const Key cand{0, handle.slot, handle.generation, source.deltas[d].fromVersion};
                auto it = entries_.find(cand);
                if (it != entries_.end() && isIdle(it->second)) {
                    // Ensure the old version is not also referenced by another entry in this frame.
                    const bool sharedInFrame = std::any_of(frame.meshes.begin(), frame.meshes.end(), [&](const auto& m) {
                        const auto idx = static_cast<std::size_t>(&m - frame.meshes.data());
                        return idx != i && m.first == handle && frame.meshSources[idx].version == source.deltas[d].fromVersion;
                    });
                    if (!sharedInFrame) {
                        matchIdx = d;
                        oldKey = cand;
                        break;
                    }
                }
                if (d > 0 && source.deltas[d - 1].toVersion != source.deltas[d].fromVersion) break;
            }
            if (matchIdx < source.deltas.size()) {
                PendingMeshPatch patch{i, oldKey, key, {}, {}};
                for (std::size_t d = matchIdx; d < source.deltas.size(); ++d) {
                    mergeVertexPatches(patch.vertices, source.deltas[d].vertices);
                    mergeRanges(patch.indices, source.deltas[d].indices);
                }
                meshPatches.push_back(std::move(patch));
                continue;
            }
        }
        if (auto error = ensure(key, source.data)) {
            rollback();
            return error;
        }
    }

    struct PendingBufferPatch {
        std::size_t index;
        Key oldKey, newKey;
        std::vector<ByteRange> ranges;
    };
    std::vector<PendingBufferPatch> bufferPatches;
    for (std::size_t i = 0; i < frame.buffers.size(); ++i) {
        const auto& bs = frame.buffers[i];
        const Key key{2, bs.handle.slot, bs.handle.generation, bs.version};
        if (!entries_.contains(key) && !bs.deltas.empty() && bs.deltas.back().toVersion == bs.version) {
            std::size_t matchIdx = bs.deltas.size();
            Key oldKey{};
            for (std::size_t d = bs.deltas.size(); d-- > 0;) {
                const Key cand{2, bs.handle.slot, bs.handle.generation, bs.deltas[d].fromVersion};
                auto it = entries_.find(cand);
                if (it != entries_.end() && isIdle(it->second)) {
                    matchIdx = d;
                    oldKey = cand;
                    break;
                }
                if (d > 0 && bs.deltas[d - 1].toVersion != bs.deltas[d].fromVersion) break;
            }
            if (matchIdx < bs.deltas.size()) {
                PendingBufferPatch patch{i, oldKey, key, {}};
                for (std::size_t d = matchIdx; d < bs.deltas.size(); ++d)
                    mergeRanges(patch.ranges, bs.deltas[d].ranges);
                bufferPatches.push_back(std::move(patch));
                continue;
            }
        }
        if (auto error = ensure(key, bs.data)) {
            rollback();
            return error;
        }
    }

    auto textureKey = [](TextureHandle h, std::uint64_t ver) { return Key{1, h.slot, h.generation, ver}; };
    struct PendingTexturePatch {
        std::size_t index;
        Key oldKey, newKey;
        std::vector<TextureRegion> regions;
    };
    std::vector<PendingTexturePatch> texturePatches;
    for (std::size_t i = 0; i < frame.textures.size(); ++i) {
        const auto& [handle, data] = frame.textures[i];
        const auto ver = i < frame.textureVersions.size() ? frame.textureVersions[i] : 1u;
        const auto key = textureKey(handle, ver);
        if (i < frame.textureDeltas.size() && !entries_.contains(key)) {
            // The newest version that no picture in the making needs, and everything that changed since.
            const auto& deltas = frame.textureDeltas[i];
            PendingTexturePatch patch{i, {}, key, {}};
            bool found = false;
            for (std::uint64_t d = deltas.size(), next = ver; !found && d-- > 0 && deltas[d].toVersion == next; next = deltas[d].fromVersion) {
                patch.regions.insert(patch.regions.end(), deltas[d].regions.begin(), deltas[d].regions.end());
                patch.oldKey = textureKey(handle, deltas[d].fromVersion);
                const auto old = entries_.find(patch.oldKey);
                found = old != entries_.end() && isIdle(old->second);
            }
            if (found) {
                texturePatches.push_back(std::move(patch));
                continue;
            }
        }
        if (auto error = ensure(key, data)) {
            rollback();
            return error;
        }
    }

    for (const auto& mp : meshPatches) {
        const auto& source = frame.meshSources[mp.index];
        auto old = entries_.find(mp.oldKey);
        const auto start = uploadMs ? Clock::now() : Clock::time_point{};
        auto patched = device_->updateMesh(old->second.object, *source.data, mp.vertices, mp.indices);
        if (uploadMs) *uploadMs += std::chrono::duration<double, std::milli>(Clock::now() - start).count();
        bool okPatched = false;
        if (auto* error = std::get_if<Error>(&patched)) {
            if (error->code != ErrorCode::Unsupported) {
                ++cacheMisses_;
                rollback();
                return *error;
            }
        } else {
            okPatched = std::get<bool>(patched);
        }
        if (okPatched) {
            ++cacheMisses_;
            auto node = entries_.extract(old);
            node.key() = mp.newKey;
            node.mapped().lastUsed = frame.key.frame;
            moved(node.mapped().object, source.data);
            entries_.insert(std::move(node));
        } else if (auto error = ensure(mp.newKey, source.data)) {
            rollback();
            return error;
        }
    }

    for (const auto& bp : bufferPatches) {
        const auto& bs = frame.buffers[bp.index];
        auto old = entries_.find(bp.oldKey);
        const auto start = uploadMs ? Clock::now() : Clock::time_point{};
        auto patched = device_->updateBuffer(old->second.object, *bs.data, bp.ranges);
        if (uploadMs) *uploadMs += std::chrono::duration<double, std::milli>(Clock::now() - start).count();
        bool okPatched = false;
        if (auto* error = std::get_if<Error>(&patched)) {
            if (error->code != ErrorCode::Unsupported) {
                ++cacheMisses_;
                rollback();
                return *error;
            }
        } else {
            okPatched = std::get<bool>(patched);
        }
        if (okPatched) {
            ++cacheMisses_;
            auto node = entries_.extract(old);
            node.key() = bp.newKey;
            node.mapped().lastUsed = frame.key.frame;
            moved(node.mapped().object, bs.data);
            entries_.insert(std::move(node));
        } else if (auto error = ensure(bp.newKey, bs.data)) {
            rollback();
            return error;
        }
    }

    for (const auto& tp : texturePatches) {
        const auto& data = frame.textures[tp.index].second;
        const auto old = entries_.find(tp.oldKey);
        const auto start = uploadMs ? Clock::now() : Clock::time_point{};
        auto patched = device_->updateTexture(old->second.object, *data, tp.regions);
        if (uploadMs) *uploadMs += std::chrono::duration<double, std::milli>(Clock::now() - start).count();
        if (auto* error = std::get_if<Error>(&patched)) {
            ++cacheMisses_;
            rollback();
            return *error;
        }
        if (std::get<bool>(patched)) {
            ++cacheMisses_;
            auto node = entries_.extract(old);
            node.key() = tp.newKey;
            node.mapped().lastUsed = frame.key.frame;
            moved(node.mapped().object, data);
            entries_.insert(std::move(node));
        } else if (auto error = ensure(tp.newKey, data)) {
            rollback();
            return error;
        }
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

std::uint64_t DeviceCache::object(TextureHandle texture, std::uint64_t version) const {
    auto it = entries_.find({1, texture.slot, texture.generation, version});
    return it == entries_.end() ? 0 : it->second.object;
}

std::uint64_t DeviceCache::object(TextureHandle texture) const {
    auto upper = entries_.upper_bound({1, texture.slot, texture.generation, UINT64_MAX});
    if (upper == entries_.begin()) return 0;
    --upper;
    const auto [kind, slot, gen, ver] = upper->first;
    (void)ver;
    return (kind == 1 && slot == texture.slot && gen == texture.generation) ? upper->second.object : 0;
}

std::uint64_t DeviceCache::object(BufferHandle buffer) const {
    auto upper = entries_.upper_bound({2, buffer.slot, buffer.generation, UINT64_MAX});
    if (upper == entries_.begin()) return 0;
    --upper;
    const auto [kind, slot, gen, ver] = upper->first;
    (void)ver;
    return (kind == 2 && slot == buffer.slot && gen == buffer.generation) ? upper->second.object : 0;
}

std::uint64_t DeviceCache::object(BufferHandle buffer, std::uint64_t version) const {
    auto it = entries_.find({2, buffer.slot, buffer.generation, version});
    return it == entries_.end() ? 0 : it->second.object;
}

void DeviceCache::complete(std::uint64_t frame, const Resources& resources) {
    if (resources.id() != store_) return;
    inFlight_.erase(frame);
    for (auto it = entries_.begin(); it != entries_.end();) {
        const auto [kind, slot, generation, version] = it->first;
        bool current = false;
        if (kind == 0) {
            current = resources.version(MeshHandle{slot, generation}) == version;
        } else if (kind == 1) {
            const TextureHandle h{slot, generation};
            current = resources.version(h) == version || (resources.known(h) && !resources.texture(h) && version == 1);
        } else if (kind == 2) {
            current = resources.version(BufferHandle{slot, generation}) == version;
        }
        const bool used = std::any_of(inFlight_.begin(), inFlight_.end(),
                                      [&](std::uint64_t f) { return f <= it->second.lastUsed; });
        if (!current && !used) {
            drop(it->second.object);
            it = entries_.erase(it);
        } else {
            ++it;
        }
    }
    std::erase_if(held_, [&](std::uint64_t id) {
        if (!objects_.at(id).source.expired()) return false;
        drop(id);
        return true;
    });
}

void DeviceCache::shutdown() {
    if (closed_) return;
    for (const auto id : std::exchange(held_, {})) drop(id);
    for (const auto& [key, entry] : entries_) drop(entry.object);
    entries_.clear();
    inFlight_.clear();
    closed_ = true;
}

DeviceStats DeviceCache::stats() const {
    return {objects_.size(), inFlight_.size(), created_, destroyed_, cacheHits_, cacheMisses_, duplicateMeshes_};
}
}
