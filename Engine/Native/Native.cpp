// The Vulkan half of native extensions, see Native.hpp and haniya/ext_vulkan.h.
#include <haniya/native/Native.hpp>
#include <haniya/ext_vulkan.h>
#include <haniya/gpu/Native.hpp>

#include <algorithm>
#include <cstring>
#include <utility>

namespace haniya::native {
namespace {
using base::Error;
using base::ErrorCode;

// Vulkan's handles are pointers, or on some platforms numbers.
template<class T> T handle(std::uint64_t number) { return (T)number; }

int32_t refuse(HaniyaExtError* err, int32_t code, const std::string& text) {
    if (!err) return code;
    err->code = code;
    if (err->message && err->capacity) {
        const auto n = std::min<std::size_t>(text.size(), err->capacity - 1);
        std::memcpy(err->message, text.data(), n);
        err->message[n] = 0;
    }
    return code;
}

struct Message {
    char text[1024]{};
    HaniyaExtError raw{0, text, sizeof text};
    Error error(ErrorCode code, std::string path) const { return {code, std::move(path), text[0] ? text : "the extension gave no reason"}; }
};

VkFormat formatOf(render::AttributeFormat format, std::uint8_t components) {
    using F = render::AttributeFormat;
    static constexpr VkFormat all[][4] = {
        {VK_FORMAT_R32_SFLOAT, VK_FORMAT_R32G32_SFLOAT, VK_FORMAT_R32G32B32_SFLOAT, VK_FORMAT_R32G32B32A32_SFLOAT},
        {VK_FORMAT_R16_SFLOAT, VK_FORMAT_R16G16_SFLOAT, VK_FORMAT_R16G16B16_SFLOAT, VK_FORMAT_R16G16B16A16_SFLOAT},
        {VK_FORMAT_R8_UNORM, VK_FORMAT_R8G8_UNORM, VK_FORMAT_R8G8B8_UNORM, VK_FORMAT_R8G8B8A8_UNORM},
        {VK_FORMAT_R16_UINT, VK_FORMAT_R16G16_UINT, VK_FORMAT_R16G16B16_UINT, VK_FORMAT_R16G16B16A16_UINT},
        {VK_FORMAT_R32_UINT, VK_FORMAT_R32G32_UINT, VK_FORMAT_R32G32B32_UINT, VK_FORMAT_R32G32B32A32_UINT}};
    static_assert(int(F::F32) == 0 && int(F::F16) == 1 && int(F::U8Norm) == 2 && int(F::U16) == 3 && int(F::U32) == 4);
    return all[int(format)][components - 1];
}

VkPrimitiveTopology topologyOf(render::Topology topology) {
    return topology == render::Topology::Lines ? VK_PRIMITIVE_TOPOLOGY_LINE_LIST
         : topology == render::Topology::Points ? VK_PRIMITIVE_TOPOLOGY_POINT_LIST : VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
}

std::uint32_t numbersIn(render::UniformType type, uint32_t& dtype) {
    using U = render::UniformType;
    dtype = type == U::Int || type == U::IVec2 || type == U::IVec4                      ? HANIYA_DTYPE_I32
          : type == U::Uint || type == U::UVec2 || type == U::UVec4 || type == U::Bool ? HANIYA_DTYPE_U32 : HANIYA_DTYPE_F32;
    switch (type) {
    case U::Vec2: case U::IVec2: case U::UVec2: return 2;
    case U::Vec3: return 3;
    case U::Vec4: case U::IVec4: case U::UVec4: return 4;
    case U::Mat3: return 9;
    case U::Mat4: return 16;
    default: return 1;
    }
}

struct Part {
    extensions::NativePart part;
    std::string unavailable;  // Why, if it is.
};

gpu::DeviceNeeds needsOf(const HaniyaVulkanDesc& d) {
    gpu::DeviceNeeds out;
    for (auto name = d.extensions; name && *name; ++name) out.extensions.emplace_back(*name);
    for (uint32_t i = 0; i < d.feature_count; ++i) out.features.push_back({d.features[i].name, d.features[i].structure, d.features[i].size, d.features[i].offset});
    out.meshUsage = d.mesh_usage;
    out.bufferUsage = d.buffer_usage;
    return out;
}

HaniyaVulkanBuffer bufferOf(const gpu::NativeBuffer& b) { return {handle<VkBuffer>(b.buffer), b.size, b.address, b.slot, 0}; }

// Answers what one record call asks.
struct Recording {
    gpu::Device& device;
    const renderer::NativePass& pass;
    std::vector<HaniyaVulkanMesh> meshes;
    std::vector<HaniyaVulkanInstance> instances;
    bool seen = false;

    int32_t image(const char* name, HaniyaVulkanImage* out, HaniyaExtError* err) const {
        const auto it = pass.images.find(name);
        if (it == pass.images.end()) return refuse(err, HANIYA_EXT_MISSING, "the pass has no image '" + std::string(name) + "'");
        const auto& i = it->second;
        const auto fail = [&](const Error& e) { return refuse(err, HANIYA_EXT_ERROR, e.message); };
        auto texture = gpu::native(device, i.texture);
        if (auto* error = std::get_if<Error>(&texture)) return fail(*error);
        const auto t = std::get<gpu::NativeTexture>(texture);
        const auto desc = std::get<gpu::TextureDesc>(device.describe(i.texture));
        using Use = renderer::NativeUse;
        const bool one = i.use == Use::Storage || i.use == Use::Color;
        *out = {handle<VkImage>(t.image), handle<VkImageView>(t.view), static_cast<VkFormat>(t.format),
                i.use == Use::Sampled   ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL
                : i.use == Use::Storage ? VK_IMAGE_LAYOUT_GENERAL
                : i.use == Use::Color   ? VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL
                : gpu::hasStencil(desc.format) ? VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL : VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL,
                std::max(1u, desc.width >> i.mip), std::max(1u, desc.height >> i.mip), one ? 1 : desc.layers, one ? 1 : desc.mips, desc.samples, t.slot};
        if (one && desc.samples == 1) {
            auto view = gpu::nativeView(device, i.texture, i.mip, i.layer, i.use == Use::Storage);
            if (auto* error = std::get_if<Error>(&view)) return fail(*error);
            out->view = handle<VkImageView>(std::get<std::uint64_t>(view));
        }
        if (i.use == Use::Storage) out->slot = std::get<std::uint32_t>(device.storageBindless(i.texture, i.mip, i.layer));
        return HANIYA_EXT_OK;
    }

    int32_t scene(HaniyaVulkanScene* out, HaniyaExtError* err) {
        if (!std::exchange(seen, true)) {
            auto all = pass.meshes();
            if (auto* error = std::get_if<Error>(&all)) return refuse(err, HANIYA_EXT_ERROR, error->path + ": " + error->message);
            for (const auto& m : std::get<std::vector<renderer::NativeMesh>>(all)) {
                auto buffer = gpu::native(device, m.buffer);
                auto indices = gpu::native(device, m.indexBuffer);
                for (auto* each : {&buffer, &indices})
                    if (auto* error = std::get_if<Error>(each)) return refuse(err, HANIYA_EXT_ERROR, error->message);
                meshes.push_back({std::uint64_t(m.mesh.generation) << 32 | m.mesh.slot, m.version, bufferOf(std::get<gpu::NativeBuffer>(buffer)),
                                  bufferOf(std::get<gpu::NativeBuffer>(indices)), m.indexOffset, m.positionOffset, m.positionStride,
                                  formatOf(m.positionFormat, m.positionComponents), m.vertices, m.indices, m.wideIndices ? VK_INDEX_TYPE_UINT32 : VK_INDEX_TYPE_UINT16, topologyOf(m.topology)});
            }
            const auto& frame = pass.frame;
            for (std::uint32_t i = 0; i < frame.items.size(); ++i) {
                const auto& item = frame.items[i];
                const auto& a = item.world.axis;
                const auto& o = item.world.origin;
                HaniyaVulkanInstance x{std::uint64_t(item.entity.generation) << 32 | item.entity.slot, item.meshIndex, item.first, item.count, item.slot,
                                       {a[0].x, a[1].x, a[2].x, o.x, a[0].y, a[1].y, a[2].y, o.y, a[0].z, a[1].z, a[2].z, o.z}, {}, item.layers,
                                       (item.castShadows ? 1u : 0u) | (!item.canvas && i >= frame.blendedBegin ? 2u : 0u) | (item.canvas ? 4u : 0u)};
                std::copy(item.params.begin(), item.params.end(), x.params);
                instances.push_back(x);
            }
        }
        *out = {meshes.data(), instances.data(), std::uint32_t(meshes.size()), std::uint32_t(instances.size())};
        return HANIYA_EXT_OK;
    }
};
}  // namespace

struct Parts::Impl {
    gpu::Device& device;
    HaniyaVulkanDevice native{};
    std::vector<Part> parts;
    std::size_t started = 0;  // This many of them have been told to start.

    render::Status record(const renderer::NativePass& pass) {
        const auto it = std::ranges::find_if(parts, [&](const auto& p) { return p.part.name == pass.pass.native; });
        const std::string path = "native";
        if (it == parts.end()) return Error{ErrorCode::MissingInput, path, "no extension records '" + pass.pass.native + "'"};
        if (!it->unavailable.empty()) return Error{ErrorCode::GpuFeature, path, "'" + pass.pass.native + "' is not available: " + it->unavailable};
        const auto& d = *it->part.description;
        if (!d.record) return Error{ErrorCode::Unsupported, path, "'" + pass.pass.native + "' has no record function"};
        Recording answers{device, pass, {}, {}};
        HaniyaVulkanPass out{};
        out.struct_size = sizeof out;
        out.rendering = pass.rendering;
        out.device = &native;
        out.name = pass.pass.name.c_str();
        out.frame = pass.frame.key.frame;
        out.time = pass.time;
        out.width = pass.width;
        out.height = pass.height;
        out.has_camera = pass.viewProjection.has_value();
        if (pass.viewProjection)
            for (int i = 0; i < 16; ++i) out.view_projection[i % 4 * 4 + i / 4] = (*pass.viewProjection)[i];
        out.eye[0] = pass.eye.x, out.eye[1] = pass.eye.y, out.eye[2] = pass.eye.z;
        out.ctx = &answers;
        out.image = [](void* ctx, const char* name, HaniyaVulkanImage* to, HaniyaExtError* err) -> int32_t {
            return name && to ? static_cast<Recording*>(ctx)->image(name, to, err) : refuse(err, HANIYA_EXT_INVALID_VALUE, "image needs a name and a place for the answer");
        };
        out.buffer = [](void* ctx, const char* name, HaniyaVulkanBuffer* to, HaniyaExtError* err) -> int32_t {
            if (!name || !to) return refuse(err, HANIYA_EXT_INVALID_VALUE, "buffer needs a name and a place for the answer");
            const auto& self = *static_cast<Recording*>(ctx);
            const auto found = self.pass.buffers.find(name);
            if (found == self.pass.buffers.end()) return refuse(err, HANIYA_EXT_MISSING, "the pass has no buffer '" + std::string(name) + "'");
            auto buffer = gpu::native(self.device, found->second);
            if (auto* error = std::get_if<Error>(&buffer)) return refuse(err, HANIYA_EXT_ERROR, error->message);
            *to = bufferOf(std::get<gpu::NativeBuffer>(buffer));
            return HANIYA_EXT_OK;
        };
        out.uniform = [](void* ctx, const char* name, HaniyaBufferView* to, HaniyaExtError* err) -> int32_t {
            if (!name || !to) return refuse(err, HANIYA_EXT_INVALID_VALUE, "uniform needs a name and a place for the answer");
            const auto& all = static_cast<Recording*>(ctx)->pass.pass.uniforms;
            const auto found = all.find(name);
            if (found == all.end()) return refuse(err, HANIYA_EXT_MISSING, "the pass has no uniform '" + std::string(name) + "'");
            to->data = found->second.words.data();
            to->count = numbersIn(found->second.type, to->dtype);
            to->reserved = 0;
            return HANIYA_EXT_OK;
        };
        out.scene = [](void* ctx, HaniyaVulkanScene* to, HaniyaExtError* err) -> int32_t {
            return to ? static_cast<Recording*>(ctx)->scene(to, err) : refuse(err, HANIYA_EXT_INVALID_VALUE, "scene needs a place for the answer");
        };
        out.later = [](void* ctx, void (*run)(void*), void* user) { gpu::later(static_cast<Recording*>(ctx)->pass.list, [run, user] { run(user); }); };
        return gpu::record(pass.list, [&](void* commands) -> render::Status {
            out.commands = static_cast<VkCommandBuffer>(commands);
            Message message;
            if (d.record(it->part.state, &out, &message.raw) != HANIYA_EXT_OK) return message.error(ErrorCode::Script, path + "." + pass.pass.native);
            return {};
        });
    }
};

Result<Plan> plan(const std::filesystem::path& root, const std::vector<std::string>& extensions, const gpu::Instance& instance, std::optional<std::uint32_t> adapter) {
    auto found = extensions::nativeParts(root, extensions);
    if (auto* error = std::get_if<Error>(&found)) return *error;
    Plan out;
    for (const auto& part : std::get<std::vector<extensions::NativePart>>(found)) {
        const auto needs = needsOf(*part.description);
        auto missing = instance.lacking(adapter, needs);
        if (auto* error = std::get_if<Error>(&missing)) return Error{error->code, part.extension + "." + part.name, error->message};
        if (const auto& names = std::get<std::vector<std::string>>(missing); !names.empty()) {
            std::string why = "this GPU has no ";
            for (std::size_t i = 0; i < names.size(); ++i) why += (i ? ", " : "") + names[i];
            if (!part.description->unavailable) return Error{ErrorCode::GpuFeature, part.extension + "." + part.name, why};
            out.unavailable[part.name] = why;
            continue;
        }
        for (const auto& name : needs.extensions)
            if (std::ranges::find(out.needs.extensions, name) == out.needs.extensions.end()) out.needs.extensions.push_back(name);
        for (const auto& feature : needs.features)
            if (std::ranges::find(out.needs.features, feature) == out.needs.features.end()) out.needs.features.push_back(feature);
        out.needs.meshUsage |= needs.meshUsage;
        out.needs.bufferUsage |= needs.bufferUsage;
    }
    return out;
}

Parts::Parts(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}

Result<std::unique_ptr<Parts>> Parts::start(gpu::Device& device, const extensions::ExtensionManager& manager, const Plan& plan) {
    if (manager.native().empty()) return std::unique_ptr<Parts>{};
    std::unique_ptr<Parts> out(new Parts(std::make_unique<Impl>(Impl{device})));
    auto& self = *out->impl_;
    const auto from = gpu::native(device);
    auto& to = self.native;
    to.struct_size = sizeof to;
    to.instance = static_cast<VkInstance>(from.instance);
    to.physical_device = static_cast<VkPhysicalDevice>(from.physical);
    to.device = static_cast<VkDevice>(from.device);
    to.get_instance_proc = reinterpret_cast<PFN_vkGetInstanceProcAddr>(from.instanceProc);
    to.get_device_proc = reinterpret_cast<PFN_vkGetDeviceProcAddr>(from.deviceProc);
    to.queue = static_cast<VkQueue>(from.graphics.queue), to.queue_family = from.graphics.family;
    to.compute_queue = static_cast<VkQueue>(from.compute.queue), to.compute_family = from.compute.family;
    to.transfer_queue = static_cast<VkQueue>(from.transfer.queue), to.transfer_family = from.transfer.family;
    to.table_layout = handle<VkDescriptorSetLayout>(from.tableLayout);
    to.table = handle<VkDescriptorSet>(from.table);
    to.engine = &device;
    to.lock_queues = [](void* engine) { gpu::lockQueues(*static_cast<gpu::Device*>(engine)); };
    to.unlock_queues = [](void* engine) { gpu::unlockQueues(*static_cast<gpu::Device*>(engine)); };
    for (const auto& part : manager.native()) {
        const auto why = plan.unavailable.find(part.name);
        self.parts.push_back({part, why == plan.unavailable.end() ? "" : why->second});
    }
    for (auto& [part, unavailable] : self.parts) {
        ++self.started;
        const auto& d = *part.description;
        if (!unavailable.empty()) {
            d.unavailable(part.state, unavailable.c_str());
            continue;
        }
        Message message;
        if (d.start && d.start(part.state, &to, &message.raw) != HANIYA_EXT_OK) {
            --self.started;  // It has nothing to stop.
            return message.error(ErrorCode::GpuFailure, part.extension + "." + part.name);
        }
    }
    return out;
}

Parts::~Parts() {
    (void)impl_->device.waitIdle();  // What it can fail with, a lost device, ends the program elsewhere.
    for (auto i = impl_->started; i-- > 0;)
        if (const auto& p = impl_->parts[i]; p.unavailable.empty() && p.part.description->stop) p.part.description->stop(p.part.state);
}

std::map<std::string, std::string> Parts::problems() const {
    std::map<std::string, std::string> out;
    for (const auto& part : impl_->parts) out[part.part.name] = part.unavailable;
    return out;
}

renderer::NativeRecorder Parts::recorder() {
    return [impl = impl_.get()](const renderer::NativePass& pass) { return impl->record(pass); };
}
}  // namespace haniya::native
