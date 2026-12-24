// Acceleration structures of the scene: one for every mesh, made again when the game rewrites it, and one of all instances for every picture.
#include "HardwareRays.hpp"
#include <algorithm>
#include <cstring>
#include <map>
#include <memory>
#include <tuple>
#include <vector>

namespace {
struct Buffer {
    const Functions& f;
    VkDevice device;
    VkBuffer buffer{};
    VkDeviceMemory memory{};
    VkDeviceAddress address = 0;
    VkDeviceSize size;
    void* mapped = nullptr;

    Buffer(const Functions& functions, const HaniyaVulkanDevice& d, VkDeviceSize bytes, VkBufferUsageFlags usage, bool host) : f(functions), device(d.device), size(bytes) {
        VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        info.size = bytes;
        info.usage = usage | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;
        check(f.vkCreateBuffer(device, &info, nullptr, &buffer), "vkCreateBuffer");
        VkMemoryRequirements needs;
        f.vkGetBufferMemoryRequirements(device, buffer, &needs);
        VkPhysicalDeviceMemoryProperties kinds;
        reinterpret_cast<PFN_vkGetPhysicalDeviceMemoryProperties>(d.get_instance_proc(d.instance, "vkGetPhysicalDeviceMemoryProperties"))(d.physical_device, &kinds);
        const VkMemoryPropertyFlags wanted = host ? VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT : VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
        uint32_t kind = 0;
        while (kind < kinds.memoryTypeCount && !(needs.memoryTypeBits >> kind & 1 && (kinds.memoryTypes[kind].propertyFlags & wanted) == wanted)) ++kind;
        VkMemoryAllocateFlagsInfo flags{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO, nullptr, VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT, 0};
        const VkMemoryAllocateInfo allocate{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, &flags, needs.size, kind};
        check(f.vkAllocateMemory(device, &allocate, nullptr, &memory), "vkAllocateMemory");
        check(f.vkBindBufferMemory(device, buffer, memory, 0), "vkBindBufferMemory");
        if (host) check(f.vkMapMemory(device, memory, 0, VK_WHOLE_SIZE, 0, &mapped), "vkMapMemory");
        const VkBufferDeviceAddressInfo where{VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO, nullptr, buffer};
        address = f.vkGetBufferDeviceAddress(device, &where);
    }
    ~Buffer() {
        f.vkDestroyBuffer(device, buffer, nullptr);
        f.vkFreeMemory(device, memory, nullptr);
    }
    Buffer(const Buffer&) = delete;
};

struct Structure {
    const Functions& f;
    VkAccelerationStructureKHR handle{};
    Buffer buffer;
    VkDeviceAddress address = 0;
    uint64_t version = 0, used = 0;  // The picture that last had it.

    Structure(const Functions& functions, const HaniyaVulkanDevice& d, VkDeviceSize size, VkAccelerationStructureTypeKHR type)
        : f(functions), buffer(functions, d, size, VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR, false) {
        VkAccelerationStructureCreateInfoKHR info{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR};
        info.buffer = buffer.buffer;
        info.size = size;
        info.type = type;
        check(f.vkCreateAccelerationStructureKHR(d.device, &info, nullptr, &handle), "vkCreateAccelerationStructureKHR");
        const VkAccelerationStructureDeviceAddressInfoKHR where{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_DEVICE_ADDRESS_INFO_KHR, nullptr, handle};
        address = f.vkGetAccelerationStructureDeviceAddressKHR(d.device, &where);
    }
    ~Structure() { f.vkDestroyAccelerationStructureKHR(buffer.device, handle, nullptr); }
};
}  // namespace

struct Rays {
    const HaniyaVulkanDevice& device;
    Functions f;
    std::map<std::tuple<uint64_t, uint32_t, uint32_t>, std::unique_ptr<Structure>> meshes;  // By mesh and range of its indices.
    std::unique_ptr<Structure> scene;
    std::unique_ptr<Buffer> scratch;
    VkDeviceSize scratchAlignment = 0;

    // What the GPU may still use is destroyed when it is done with the pass.
    template<class T> void retire(const HaniyaVulkanPass& pass, std::unique_ptr<T> old) {
        if (old) pass.later(pass.ctx, [](void* p) { delete static_cast<T*>(p); }, old.release());
    }

    void build(const HaniyaVulkanPass& pass, std::unique_ptr<Structure>& to, VkAccelerationStructureTypeKHR type, const VkAccelerationStructureGeometryKHR& shape, uint32_t count,
               uint32_t firstIndex = 0) {
        VkAccelerationStructureBuildGeometryInfoKHR info{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR};
        info.type = type;
        info.flags = VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR;
        info.geometryCount = 1;
        info.pGeometries = &shape;
        VkAccelerationStructureBuildSizesInfoKHR sizes{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR};
        f.vkGetAccelerationStructureBuildSizesKHR(device.device, VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR, &info, &count, &sizes);
        if (!to || to->buffer.size < sizes.accelerationStructureSize) {
            retire(pass, std::move(to));
            to = std::make_unique<Structure>(f, device, sizes.accelerationStructureSize, type);
        }
        if (const auto needed = sizes.buildScratchSize + scratchAlignment; !scratch || scratch->size < needed) {
            retire(pass, std::move(scratch));
            scratch = std::make_unique<Buffer>(f, device, needed * 3 / 2, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, false);
        }
        info.dstAccelerationStructure = to->handle;
        info.scratchData.deviceAddress = (scratch->address + scratchAlignment - 1) / scratchAlignment * scratchAlignment;
        const VkAccelerationStructureBuildRangeInfoKHR range{count, firstIndex * (shape.geometry.triangles.indexType == VK_INDEX_TYPE_UINT16 ? 2u : 4u), 0, 0};
        const VkAccelerationStructureBuildRangeInfoKHR* ranges = &range;
        f.vkCmdBuildAccelerationStructuresKHR(pass.commands, 1, &info, &ranges);
        // The next build uses the same scratch memory, and may read this structure.
        VkMemoryBarrier2 done{VK_STRUCTURE_TYPE_MEMORY_BARRIER_2, nullptr, VK_PIPELINE_STAGE_2_ACCELERATION_STRUCTURE_BUILD_BIT_KHR, VK_ACCESS_2_ACCELERATION_STRUCTURE_WRITE_BIT_KHR,
                              VK_PIPELINE_STAGE_2_ACCELERATION_STRUCTURE_BUILD_BIT_KHR,
                              VK_ACCESS_2_ACCELERATION_STRUCTURE_READ_BIT_KHR | VK_ACCESS_2_ACCELERATION_STRUCTURE_WRITE_BIT_KHR};
        VkDependencyInfo dependency{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
        dependency.memoryBarrierCount = 1;
        dependency.pMemoryBarriers = &done;
        f.vkCmdPipelineBarrier2(pass.commands, &dependency);
    }
};

Rays* startRays(const HaniyaVulkanDevice& d) {
    VkPhysicalDeviceAccelerationStructurePropertiesKHR about{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_PROPERTIES_KHR};
    VkPhysicalDeviceProperties2 properties{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &about, {}};
    reinterpret_cast<PFN_vkGetPhysicalDeviceProperties2>(d.get_instance_proc(d.instance, "vkGetPhysicalDeviceProperties2"))(d.physical_device, &properties);
    return new Rays{d, Functions(d), {}, {}, {}, about.minAccelerationStructureScratchOffsetAlignment};
}

void stopRays(Rays* rays) { delete rays; }

void recordRays(Rays& r, const HaniyaVulkanPass& pass) {
    const auto world = ask<HaniyaVulkanScene>([&](auto* out, auto* err) { return pass.scene(pass.ctx, out, err); });
    const auto address = ask<HaniyaVulkanBuffer>([&](auto* out, auto* err) { return pass.buffer(pass.ctx, "address", out, err); });
    std::vector<VkAccelerationStructureInstanceKHR> instances;
    for (uint32_t i = 0; i < world.instance_count; ++i) {
        const auto& item = world.instances[i];
        const auto& mesh = world.meshes[item.mesh];
        if (item.flags & 4 || mesh.topology != VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST || !(item.layers & 0xff)) continue;
        if (mesh.position_format != VK_FORMAT_R32G32B32_SFLOAT) throw std::runtime_error("rays need meshes whose positions are three 32-bit floats");
        auto& structure = r.meshes[{mesh.id, item.first_index, item.index_count}];
        if (!structure || structure->version != mesh.version) {
            VkAccelerationStructureGeometryKHR shape{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR};
            shape.geometryType = VK_GEOMETRY_TYPE_TRIANGLES_KHR;
            shape.flags = VK_GEOMETRY_OPAQUE_BIT_KHR;
            auto& t = shape.geometry.triangles;
            t = {VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_TRIANGLES_DATA_KHR};
            t.vertexFormat = mesh.position_format;
            t.vertexData.deviceAddress = mesh.buffer.address + mesh.position_offset;
            t.vertexStride = mesh.position_stride;
            t.maxVertex = mesh.vertex_count - 1;
            t.indexType = mesh.index_type;
            t.indexData.deviceAddress = mesh.index_buffer.address + mesh.index_offset;
            r.build(pass, structure, VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR, shape, item.index_count / 3, item.first_index);
            structure->version = mesh.version;
        }
        structure->used = pass.frame;
        VkAccelerationStructureInstanceKHR one{};
        std::memcpy(&one.transform, item.transform, sizeof one.transform);
        one.instanceCustomIndex = static_cast<uint32_t>(item.params[0]) & 0xffffff;  // The game says what its shader finds there.
        one.mask = item.layers & 0xff;
        one.flags = VK_GEOMETRY_INSTANCE_TRIANGLE_FACING_CULL_DISABLE_BIT_KHR;
        one.accelerationStructureReference = structure->address;
        instances.push_back(one);
    }
    for (auto it = r.meshes.begin(); it != r.meshes.end();)
        if (it->second->used != pass.frame) {
            r.retire(pass, std::move(it->second));
            it = r.meshes.erase(it);
        } else ++it;

    auto list = std::make_unique<Buffer>(r.f, r.device, std::max<std::size_t>(instances.size(), 1) * sizeof instances[0], VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR, true);
    std::memcpy(list->mapped, instances.data(), instances.size() * sizeof instances[0]);
    VkAccelerationStructureGeometryKHR all{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR};
    all.geometryType = VK_GEOMETRY_TYPE_INSTANCES_KHR;
    all.geometry.instances = {VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_INSTANCES_DATA_KHR};
    all.geometry.instances.data.deviceAddress = list->address;
    r.build(pass, r.scene, VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR, all, static_cast<uint32_t>(instances.size()));
    r.retire(pass, std::move(list));
    r.f.vkCmdUpdateBuffer(pass.commands, address.buffer, 0, sizeof r.scene->address, &r.scene->address);
}
