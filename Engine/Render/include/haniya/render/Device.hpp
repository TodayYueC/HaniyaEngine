#pragma once
// Device objects for resources, keyed by handle and version. An object is destroyed only when its
// resource version is no longer current and no unfinished frame uses it, so frames in flight
// finish with the data they were extracted with even across reloads.
#include <haniya/render/Frame.hpp>
#include <map>
#include <set>
#include <memory>
#include <tuple>
#include <unordered_map>

namespace haniya::render {
// Implemented by a graphics backend. Object ids are nonzero and owned by the backend.
class Device {
public:
    virtual ~Device() = default;
    virtual Result<std::uint64_t> upload(const MeshData& mesh) = 0;
    virtual Result<std::uint64_t> upload(const TextureData& texture) = 0;
    virtual Result<std::uint64_t> upload(const BufferData&) {
        return Error{ErrorCode::Unsupported, "device.buffer", "GPU buffers are unsupported by this backend"};
    }
    // Patch a completed predecessor in place. False or Unsupported requests a full upload;
    // neither false nor an error may modify the previous contents.
    virtual Result<bool> updateTexture(std::uint64_t, const TextureData&, std::span<const TextureRegion>) { return false; }
    virtual Result<bool> updateMesh(std::uint64_t, const MeshData&, std::span<const VertexPatch>,
                                    std::span<const ByteRange>) {
        return Error{ErrorCode::Unsupported, "device.mesh", "partial mesh updates are unsupported by this backend"};
    }
    virtual Result<bool> updateBuffer(std::uint64_t, const BufferData&, std::span<const ByteRange>) {
        return Error{ErrorCode::Unsupported, "device.buffer", "partial buffer updates are unsupported by this backend"};
    }
    virtual void destroy(std::uint64_t object) = 0;
};

struct DeviceStats {
    std::size_t live{}, inFlight{}, created{}, destroyed{};
    // Lifetime prepare lookups per unique resource version, including failed uploads.
    std::size_t cacheHits{}, cacheMisses{}, duplicateMeshes{};
};

class DeviceCache {
public:
    explicit DeviceCache(Device& device) : device_(&device) {}
    ~DeviceCache() { shutdown(); }
    DeviceCache(const DeviceCache&) = delete;
    DeviceCache& operator=(const DeviceCache&) = delete;

    // Uploads mesh versions the frame needs and marks them used by it. A failed upload leaves
    // nothing new behind and the frame is not marked in flight.
    // Optional wall time spent inside backend uploads, not GPU completion time.
    Status prepare(const Frame& frame, double* uploadMs = nullptr);
    // Upload a pending replacement before its transaction becomes visible. The
    // host tracks the upload ticket and publishes only when the device is ready.
    Status stageTexture(const Resources& resources, TextureHandle texture);
    // Ensure a committed standalone texture or buffer (e.g. LUT or compute buffer not referenced
    // by a scene material) is uploaded and kept alive through `frame`.
    Status ensureTexture(const Resources& resources, TextureHandle texture, std::uint64_t frame);
    Status ensureBuffer(const Resources& resources, BufferHandle buffer, std::uint64_t frame);
    // An object that the device made from this content before a frame needs it. It stays as long as the content does.
    void hold(const std::shared_ptr<const void>& source, std::uint64_t object);
    // The object for a mesh/texture/buffer version, or 0 if it is not uploaded.
    std::uint64_t object(MeshHandle mesh, std::uint64_t version) const;
    std::uint64_t object(TextureHandle texture) const;
    std::uint64_t object(TextureHandle texture, std::uint64_t version) const;
    std::uint64_t object(BufferHandle buffer) const;
    std::uint64_t object(BufferHandle buffer, std::uint64_t version) const;
    // The device has finished drawing this frame. Objects whose version is no longer current and
    // that no unfinished frame uses are destroyed.
    void complete(std::uint64_t frame, const Resources& resources);
    // Destroys every object, finished or not. Call before closing the window; later prepare
    // calls return world.locked.
    void shutdown();
    DeviceStats stats() const;

private:
    struct Entry {
        std::uint64_t object{}, lastUsed{};
    };
    // Resources with one copy of their content between them share its object.
    struct Object {
        std::weak_ptr<const void> source;
        const void* at{};
        std::size_t uses = 1;
    };
    // Kind (0 mesh, 1 texture, 2 buffer), slot, generation, version.
    using Key = std::tuple<int, std::uint32_t, std::uint32_t, std::uint64_t>;
    Device* device_{};
    // Upload what is not there yet, and give up a use of an object.
    template<class T>
    Result<std::uint64_t> take(const std::shared_ptr<const T>& source, double* uploadMs = nullptr);
    void drop(std::uint64_t object);
    void moved(std::uint64_t object, const std::shared_ptr<const void>& source);  // It was patched to hold this instead.
    bool shared(std::uint64_t object) const { return objects_.at(object).uses > 1; }

    std::map<Key, Entry> entries_;
    std::unordered_map<std::uint64_t, Object> objects_;
    std::unordered_map<const void*, std::uint64_t> bySource_;
    std::vector<std::uint64_t> held_;
    std::set<std::uint64_t> inFlight_;
    std::size_t created_{}, destroyed_{};
    std::size_t cacheHits_{}, cacheMisses_{};
    std::size_t duplicateMeshes_{};
    std::uint64_t store_{};
    bool closed_{};
};
}
