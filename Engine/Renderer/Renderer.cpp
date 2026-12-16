#include "Shaders.hpp"

#include <haniya/renderer/Renderer.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstring>
#include <map>
#include <tuple>
#include <unordered_map>

namespace haniya::renderer {
using render::DrawItem;
using render::Frame;

namespace {
// GPU layouts; Shaders.hpp declares the same structures in Slang.
struct Vertex {
    float position[3], normal[3], uv[2], color[4];
};
struct Instance {
    float rows[3][4];
    float normals[3][4];
    float tint[4];
    float params[4];
    std::uint32_t pick, pad[3];
};
struct MaterialGpu {
    float baseColor[4];
    float emissive[4];  // w = metallic
    float params[4];
    float roughness, cutoff;
    std::uint32_t alphaMode, texture, sampler, doubleSided, pad0, pad1;
};
struct Header {
    float ambient[4];
    std::uint32_t lightCount, encode, pad0, pad1;
};
struct LightGpu {
    float vector[4], color[4], spot[4], extra[4];
};
struct Constants {
    float view[4][4];
    float eye[4];
    std::uint32_t frame, instances, instanceBase, vertices, vertexBase, materials, material, pad;
};
static_assert(sizeof(Vertex) == 48 && sizeof(Instance) == 144 && sizeof(MaterialGpu) == 80);
static_assert(sizeof(Header) == 32 && sizeof(LightGpu) == 64 && sizeof(Constants) == 112);

constexpr std::uint32_t noTexture = 0xffffffffu;
constexpr std::uint64_t indexAlignment = 16;

template<class T> std::span<const std::byte> bytesOf(const std::vector<T>& v) {
    return std::as_bytes(std::span(v));
}

// Tries a gpu result; on an error returns it from the enclosing function.
#define HANIYA_TRY(name, expression)                                     \
    auto name##Result = (expression);                                    \
    if (auto* name##Error = std::get_if<Error>(&name##Result))           \
        return std::move(*name##Error);                                  \
    auto name = std::get<0>(std::move(name##Result))

bool identifier(std::string_view s) {
    if (s.empty() || !(std::isalpha(static_cast<unsigned char>(s[0])) || s[0] == '_'))
        return false;
    return std::all_of(s.begin(), s.end(), [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; });
}
}

// ---------------------------------------------------------------------------------------------
// Device objects

struct GpuDevice::Impl {
    struct Object {
        gpu::BufferHandle buffer;  // meshes: indices, then vertices at vertexBase
        std::uint32_t bufferSlot = 0, vertexBase = 0;
        gpu::TextureHandle texture;
        std::uint32_t textureSlot = 0, samplerSlot = 0;
    };
    gpu::Device* device{};
    std::unordered_map<std::uint64_t, Object> objects;
    std::uint64_t next = 1;
    std::array<gpu::SamplerHandle, 4> samplers{};  // by filter * 2 + wrap
    std::array<std::uint32_t, 4> samplerSlots{};

    void release(Object& o) {
        if (o.buffer)
            device->destroy(o.buffer);
        if (o.texture)
            device->destroy(o.texture);
    }
    const Object* find(std::uint64_t id) const {
        auto it = objects.find(id);
        return it == objects.end() ? nullptr : &it->second;
    }
};

GpuDevice::GpuDevice(gpu::Device& device) : impl_(std::make_unique<Impl>()) {
    impl_->device = &device;
}

GpuDevice::~GpuDevice() {
    for (auto& [id, o] : impl_->objects)
        impl_->release(o);
    for (auto s : impl_->samplers)
        if (s)
            impl_->device->destroy(s);
}

Result<std::uint64_t> GpuDevice::upload(const render::MeshData& source) {
    render::MeshData mesh = source;
    if (mesh.normals.empty())
        if (auto error = render::computeNormals(mesh))
            return *error;
    if (mesh.positions.empty() || mesh.indices.empty())
        return Error{ErrorCode::InvalidValue, "device.mesh", "a mesh needs positions and indices"};
    const std::uint64_t indexBytes = mesh.indices.size() * 4;
    const std::uint64_t vertexBase = (indexBytes + indexAlignment - 1) / indexAlignment * indexAlignment;
    if (vertexBase + mesh.positions.size() * sizeof(Vertex) > 0xffffffffull)
        return Error{ErrorCode::OutOfRange, "device.mesh", "a mesh is limited to 4 GiB"};
    std::vector<std::byte> data(vertexBase + mesh.positions.size() * sizeof(Vertex));
    std::memcpy(data.data(), mesh.indices.data(), indexBytes);
    for (std::size_t i = 0; i < mesh.positions.size(); ++i) {
        const auto& p = mesh.positions[i];
        const auto& n = mesh.normals[i];
        const render::Vec2 uv = mesh.uvs.empty() ? render::Vec2{} : mesh.uvs[i];
        const render::Color c = mesh.colors.empty() ? render::Color{} : mesh.colors[i];
        Vertex v{{p.x, p.y, p.z}, {n.x, n.y, n.z}, {uv.x, uv.y}, {c.r, c.g, c.b, c.a}};
        std::memcpy(data.data() + vertexBase + i * sizeof(Vertex), &v, sizeof v);
    }
    auto& d = *impl_->device;
    HANIYA_TRY(buffer, d.createBuffer({data.size(), gpu::Index | gpu::Storage, gpu::Memory::Device, "mesh"}, data));
    auto slot = d.bindless(buffer);
    if (auto* error = std::get_if<Error>(&slot)) {
        d.destroy(buffer);
        return *error;
    }
    Impl::Object o;
    o.buffer = buffer;
    o.bufferSlot = std::get<std::uint32_t>(slot);
    o.vertexBase = static_cast<std::uint32_t>(vertexBase);
    const auto id = impl_->next++;
    impl_->objects.emplace(id, o);
    return id;
}

Result<std::uint64_t> GpuDevice::upload(const render::TextureData& texture) {
    auto& d = *impl_->device;
    if (texture.width == 0 || texture.height == 0)
        return Error{ErrorCode::InvalidValue, "device.texture", "a texture needs a size"};
    const std::size_t pixels = std::size_t{texture.width} * texture.height;
    std::vector<std::uint8_t> rgba;
    if (texture.format == render::PixelFormat::R8) {
        // Grey: one channel spread over colour, opaque.
        rgba.resize(pixels * 4);
        for (std::size_t i = 0; i < pixels; ++i) {
            rgba[i * 4] = rgba[i * 4 + 1] = rgba[i * 4 + 2] = texture.pixels[i];
            rgba[i * 4 + 3] = 255;
        }
    }
    const auto& source = texture.format == render::PixelFormat::R8 ? rgba : texture.pixels;
    if (source.size() != pixels * 4)
        return Error{ErrorCode::InvalidValue, "device.texture", "pixel data does not match the size"};
    gpu::TextureDesc desc{texture.width, texture.height, texture.srgb ? gpu::Format::RGBA8Srgb : gpu::Format::RGBA8Unorm,
                          gpu::Sampled | gpu::CopyDestination, "texture"};
    HANIYA_TRY(handle, d.createTexture(desc));
    auto fail = [&](Error e) -> Result<std::uint64_t> {
        d.destroy(handle);
        return e;
    };
    if (auto r = d.upload(handle, std::as_bytes(std::span(source))); std::holds_alternative<Error>(r))
        return fail(std::get<Error>(r));
    const int which = (texture.filter == render::Filter::Nearest ? 0 : 2) + (texture.wrap == render::Wrap::Clamp ? 1 : 0);
    if (!impl_->samplers[which]) {
        gpu::SamplerDesc s;
        s.filter = s.mipFilter = texture.filter == render::Filter::Nearest ? gpu::Filter::Nearest : gpu::Filter::Linear;
        s.address = texture.wrap == render::Wrap::Clamp ? gpu::AddressMode::Clamp : gpu::AddressMode::Repeat;
        s.label = "texture sampler";
        auto sampler = d.createSampler(s);
        if (auto* error = std::get_if<Error>(&sampler))
            return fail(*error);
        auto samplerSlot = d.bindless(std::get<gpu::SamplerHandle>(sampler));
        if (auto* error = std::get_if<Error>(&samplerSlot)) {
            d.destroy(std::get<gpu::SamplerHandle>(sampler));
            return fail(*error);
        }
        impl_->samplers[which] = std::get<gpu::SamplerHandle>(sampler);
        impl_->samplerSlots[which] = std::get<std::uint32_t>(samplerSlot);
    }
    auto slot = d.bindless(handle);
    if (auto* error = std::get_if<Error>(&slot))
        return fail(*error);
    Impl::Object o;
    o.texture = handle;
    o.textureSlot = std::get<std::uint32_t>(slot);
    o.samplerSlot = impl_->samplerSlots[which];
    const auto id = impl_->next++;
    impl_->objects.emplace(id, o);
    return id;
}

void GpuDevice::destroy(std::uint64_t object) {
    auto it = impl_->objects.find(object);
    if (it == impl_->objects.end())
        return;
    impl_->release(it->second);
    impl_->objects.erase(it);
}

std::size_t GpuDevice::live() const {
    return impl_->objects.size();
}

// ---------------------------------------------------------------------------------------------
// Materials

struct Materials::Impl {
    struct Entry {
        gpu::CompiledShader shader;
        std::uint64_t generation = 0;
    };
    gpu::ShaderCompiler* compiler{};
    std::map<std::string, Entry, std::less<>> entries;  // "" is the standard material
    std::uint64_t generation = 0;
    std::size_t compilations = 0;

    Status build(const std::string& name, std::string_view code, const std::vector<std::string>& params) {
        std::string text = detail::prelude;
        static constexpr char lanes[] = "xyzw";
        for (std::size_t i = 0; i < params.size(); ++i)
            text += "#define " + params[i] + " s.material." + lanes[i] + "\n";
        const std::string file = (name.empty() ? std::string("standard") : name) + ".slang";
        text += "#line 1 \"" + file + "\"\n";
        text += code;
        text += "\n#line 1 \"material-entries\"\n";
        for (const auto& p : params)
            text += "#undef " + p + "\n";
        text += detail::entries;
        std::vector<gpu::EntryPoint> points{{"vertexMain", gpu::Stage::Vertex}, {"fragmentMain", gpu::Stage::Fragment}};
        if (name.empty())
            points.insert(points.end(), {{"idVertexMain", gpu::Stage::Vertex}, {"idMain", gpu::Stage::Fragment}});
        ++compilations;
        auto result = compiler->compile(text, file, points);
        if (auto* error = std::get_if<Error>(&result)) {
            // path is "<file>:<line>:<column>" of the first error.
            std::string where = error->path, line;
            if (auto last = where.rfind(':'); last != std::string::npos)
                if (auto colon = where.rfind(':', last - 1); colon != std::string::npos) {
                    line = where.substr(colon + 1, last - colon - 1);
                    where.resize(colon);
                }
            const std::string path = "shader." + (name.empty() ? std::string("standard") : name);
            if (where == file && !line.empty())
                return Error{ErrorCode::Script, path, "line " + line + ": " + error->message};
            return Error{ErrorCode::Script, path, "engine wrapper failed: " + error->message};
        }
        entries[name] = Entry{std::get<gpu::CompiledShader>(std::move(result)), ++generation};
        return {};
    }
};

Materials::Materials(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
Materials::~Materials() = default;

Result<std::unique_ptr<Materials>> Materials::create(gpu::ShaderCompiler& compiler) {
    auto impl = std::make_unique<Impl>();
    impl->compiler = &compiler;
    if (auto error = impl->build("", "float4 shade(Surface s) { return standard(s); }\n", {}))
        return *error;
    return std::unique_ptr<Materials>(new Materials(std::move(impl)));
}

Status Materials::compile(const ShaderSource& source) {
    if (source.name.empty() || std::any_of(source.name.begin(), source.name.end(), [](char c) {
            return static_cast<unsigned char>(c) < 32 || c == '"' || c == '\\';
        }))
        return Error{ErrorCode::InvalidValue, "shader", "a material needs a printable name without quotes or backslashes"};
    const std::string path = "shader." + source.name;
    if (source.params.size() > 4)
        return Error{ErrorCode::OutOfRange, path, "at most 4 params, got " + std::to_string(source.params.size())};
    for (const auto& p : source.params)
        if (!identifier(p))
            return Error{ErrorCode::InvalidValue, path, "param '" + p + "' is not an identifier"};
    return impl_->build(source.name, source.code, source.params);
}

bool Materials::has(std::string_view name) const {
    return !name.empty() && impl_->entries.contains(name);
}

std::size_t Materials::compilations() const {
    return impl_->compilations;
}

// ---------------------------------------------------------------------------------------------
// Renderer

namespace {
enum class Kind { Opaque, Blended, Canvas, Ids, IdsCanvas };

struct Rect {
    std::int32_t x = 0, y = 0;
    std::uint32_t width = 0, height = 0;
};

// The lens viewport in pixels, rounded like the CPU pick expects, clipped to the target.
Rect pixels(const render::Lens& lens, std::uint32_t w, std::uint32_t h) {
    const auto& v = lens.viewport;
    long x = std::lround(v[0] * static_cast<float>(w)), y = std::lround(v[1] * static_cast<float>(h));
    long width = std::lround(v[2] * static_cast<float>(w)), height = std::lround(v[3] * static_cast<float>(h));
    const long right = std::min<long>(x + width, w), bottom = std::min<long>(y + height, h);
    x = std::max<long>(x, 0);
    y = std::max<long>(y, 0);
    if (right <= x || bottom <= y)
        return {};
    return {static_cast<std::int32_t>(x), static_cast<std::int32_t>(y), static_cast<std::uint32_t>(right - x),
            static_cast<std::uint32_t>(bottom - y)};
}

// Rows of projection * view for Vulkan clip space (depth 0..1, +y up before the flipped viewport).
void viewRows(const render::ViewItem& view, float aspect, float out[4][4]) {
    const auto& lens = view.lens;
    const float n = lens.nearPlane, f = lens.farPlane;
    float p[4][4]{};
    if (lens.orthographic) {
        const float hh = lens.height * .5f, hw = hh * aspect;
        p[0][0] = 1 / hw;
        p[1][1] = 1 / hh;
        p[2][2] = 1 / (n - f);
        p[2][3] = n / (n - f);
        p[3][3] = 1;
    } else {
        const float t = 1 / std::tan(lens.fovY * .5f);
        p[0][0] = t / aspect;
        p[1][1] = t;
        p[2][2] = f / (n - f);
        p[2][3] = n * f / (n - f);
        p[3][2] = -1;
    }
    const auto inv = view.world.inverse().value_or(render::Affine{});
    const float v[4][4] = {{inv.axis[0].x, inv.axis[1].x, inv.axis[2].x, inv.origin.x},
                           {inv.axis[0].y, inv.axis[1].y, inv.axis[2].y, inv.origin.y},
                           {inv.axis[0].z, inv.axis[1].z, inv.axis[2].z, inv.origin.z},
                           {0, 0, 0, 1}};
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c) {
            float sum = 0;
            for (int k = 0; k < 4; ++k)
                sum += p[r][k] * v[k][c];
            out[r][c] = sum;
        }
}

Instance instanceOf(const DrawItem& item) {
    Instance o{};
    const auto& w = item.world;
    for (int r = 0; r < 3; ++r) {
        const float* axis0 = &w.axis[0].x;
        const float* axis1 = &w.axis[1].x;
        const float* axis2 = &w.axis[2].x;
        const float* origin = &w.origin.x;
        o.rows[r][0] = axis0[r];
        o.rows[r][1] = axis1[r];
        o.rows[r][2] = axis2[r];
        o.rows[r][3] = origin[r];
    }
    // Normals use the inverse transpose: its rows are the columns of the inverse.
    if (auto inv = w.inverse())
        for (int r = 0; r < 3; ++r) {
            o.normals[r][0] = inv->axis[r].x;
            o.normals[r][1] = inv->axis[r].y;
            o.normals[r][2] = inv->axis[r].z;
        }
    else
        for (int r = 0; r < 3; ++r)
            o.normals[r][r] = 1;
    const float tint[4] = {item.tint.r, item.tint.g, item.tint.b, item.tint.a};
    std::copy(tint, tint + 4, o.tint);
    std::copy(item.params.begin(), item.params.end(), o.params);
    o.pick = item.pick;
    return o;
}

bool colourTarget(gpu::Format f) {
    using gpu::Format;
    return f == Format::RGBA8Unorm || f == Format::BGRA8Unorm || f == Format::RGBA8Srgb || f == Format::BGRA8Srgb ||
           f == Format::RGBA16Float || f == Format::RGBA32Float;
}
}

struct Renderer::Impl {
    gpu::Device* device{};
    GpuDevice::Impl* objects{};
    render::DeviceCache* cache{};
    Materials::Impl* materials{};
    // (material name, generation, kind, double-sided, target format) -> pipeline
    std::map<std::tuple<std::string, std::uint64_t, int, bool, int>, gpu::PipelineHandle> pipelines;
    gpu::TextureHandle depth;
    std::uint32_t depthWidth = 0, depthHeight = 0;

    ~Impl() {
        for (auto& [key, p] : pipelines)
            device->destroy(p);
        if (depth)
            device->destroy(depth);
    }

    Result<gpu::PipelineHandle> pipeline(const std::string& name, Kind kind, bool doubleSided, gpu::Format format) {
        const auto& entry = materials->entries.at(name);
        const auto key = std::make_tuple(name, entry.generation, static_cast<int>(kind), doubleSided, static_cast<int>(format));
        if (auto it = pipelines.find(key); it != pipelines.end())
            return it->second;
        // A recompiled material leaves its older pipelines behind; release them now.
        for (auto it = pipelines.begin(); it != pipelines.end();)
            if (std::get<0>(it->first) == name && std::get<1>(it->first) != entry.generation) {
                device->destroy(it->second);
                it = pipelines.erase(it);
            } else {
                ++it;
            }
        const bool ids = kind == Kind::Ids || kind == Kind::IdsCanvas;
        const bool canvas = kind == Kind::Canvas || kind == Kind::IdsCanvas;
        const auto* vertex = entry.shader.find(ids ? "idVertexMain" : "vertexMain");
        const auto* fragment = entry.shader.find(ids ? "idMain" : "fragmentMain");
        gpu::GraphicsPipelineDesc d;
        d.vertex = {vertex->spirv, vertex->name};
        d.fragment = {fragment->spirv, fragment->name};
        d.colors = {format};
        d.depth = gpu::Format::D32Float;
        d.cull = doubleSided ? gpu::Cull::None : gpu::Cull::Back;
        d.blend = kind == Kind::Blended || kind == Kind::Canvas ? gpu::Blend::Alpha : gpu::Blend::Opaque;
        d.depthWrite = kind == Kind::Opaque || kind == Kind::Ids;
        d.depthCompare = canvas ? gpu::CompareOp::Always : gpu::CompareOp::LessEqual;
        d.pushConstantBytes = sizeof(Constants);
        d.label = "material " + (name.empty() ? std::string("standard") : name);
        HANIYA_TRY(handle, device->createPipeline(d));
        pipelines.emplace(key, handle);
        return handle;
    }

    Result<Stats> record(const Frame& frame, gpu::CommandList& list, gpu::TextureHandle target, const Options& options, bool ids) {
        HANIYA_TRY(desc, device->describe(target));
        if (!(desc.usage & gpu::RenderTarget))
            return Error{ErrorCode::InvalidValue, "renderer.target", "texture '" + desc.label + "' is not a render target"};
        if (ids ? desc.format != gpu::Format::R32Uint : !colourTarget(desc.format))
            return Error{ErrorCode::InvalidValue, "renderer.target",
                         ids ? "pick ids need an R32Uint target" : "colour needs an 8-bit, 16-bit or 32-bit float RGBA target"};
        const std::uint32_t width = desc.width, height = desc.height;
        if (!depth || depthWidth != width || depthHeight != height) {
            if (depth)
                device->destroy(depth);
            depth = {};
            HANIYA_TRY(created, device->createTexture({width, height, gpu::Format::D32Float, gpu::DepthTarget, "renderer depth"}));
            depth = created;
            depthWidth = width;
            depthHeight = height;
        }

        Stats stats;
        if (!ids)
            for (const auto& [handle, material] : frame.materials)
                if (!material.shader.empty() && !materials->entries.contains(material.shader) &&
                    std::find(stats.fallbacks.begin(), stats.fallbacks.end(), "shader." + material.shader) == stats.fallbacks.end())
                    stats.fallbacks.push_back("shader." + material.shader);

        // Device objects of every item that may be drawn; a missing one means the frame was not prepared.
        const std::uint32_t begin = options.threeD ? 0 : frame.canvasBegin;
        const std::uint32_t end = options.canvas ? static_cast<std::uint32_t>(frame.items.size()) : frame.canvasBegin;
        std::vector<const GpuDevice::Impl::Object*> meshes(frame.items.size(), nullptr);
        for (std::uint32_t i = begin; i < end; ++i) {
            const auto& item = frame.items[i];
            meshes[i] = objects->find(cache->object(item.mesh, item.meshVersion));
            if (!meshes[i] || !meshes[i]->buffer)
                return Error{ErrorCode::StaleHandle, "device", "frame " + std::to_string(frame.key.frame) + " was not prepared"};
        }

        // Per-frame data: materials, instances (one per item, same index), header and lights.
        std::vector<MaterialGpu> materialData(std::max<std::size_t>(frame.materials.size(), 1));
        std::vector<const GpuDevice::Impl::Object*> textures;
        for (std::size_t i = 0; i < frame.materials.size(); ++i) {
            const auto& m = frame.materials[i].second;
            auto& g = materialData[i];
            const float base[4] = {m.baseColor.r, m.baseColor.g, m.baseColor.b, m.baseColor.a};
            std::copy(base, base + 4, g.baseColor);
            const float emissive[4] = {m.emissive.x, m.emissive.y, m.emissive.z, m.metallic};
            std::copy(emissive, emissive + 4, g.emissive);
            std::copy(m.params.begin(), m.params.end(), g.params);
            g.roughness = m.roughness;
            g.cutoff = m.cutoff;
            g.alphaMode = static_cast<std::uint32_t>(m.alpha);
            g.doubleSided = m.doubleSided;
            g.texture = noTexture;
            if (m.baseTexture)
                if (const auto* t = objects->find(cache->object(m.baseTexture)); t && t->texture) {
                    g.texture = t->textureSlot;
                    g.sampler = t->samplerSlot;
                    textures.push_back(t);
                }
        }
        std::vector<Instance> instanceData(std::max<std::size_t>(frame.items.size(), 1));
        for (std::size_t i = 0; i < frame.items.size(); ++i)
            instanceData[i] = instanceOf(frame.items[i]);
        std::vector<std::byte> frameData(sizeof(Header) + frame.lights.size() * sizeof(LightGpu));
        Header header{{options.ambient.x, options.ambient.y, options.ambient.z, 0}, static_cast<std::uint32_t>(frame.lights.size()),
                      desc.format == gpu::Format::RGBA8Unorm || desc.format == gpu::Format::BGRA8Unorm, 0, 0};
        std::memcpy(frameData.data(), &header, sizeof header);
        for (std::size_t i = 0; i < frame.lights.size(); ++i) {
            const auto& l = frame.lights[i];
            const bool directional = l.light.kind == render::LightKind::Directional;
            const auto v = directional ? l.direction : l.position;
            LightGpu g{{v.x, v.y, v.z, static_cast<float>(static_cast<int>(l.light.kind))},
                       {l.light.color.x * l.light.intensity, l.light.color.y * l.light.intensity, l.light.color.z * l.light.intensity,
                        l.light.range},
                       {l.direction.x, l.direction.y, l.direction.z, std::cos(l.light.outer)},
                       {std::cos(l.light.inner), 0, 0, 0}};
            std::memcpy(frameData.data() + sizeof(Header) + i * sizeof(LightGpu), &g, sizeof g);
        }
        std::array<gpu::BufferHandle, 3> perFrame{};
        auto releaseFrame = [&] {
            for (auto b : perFrame)
                if (b)
                    device->destroy(b);
        };
        std::array<std::uint32_t, 3> slots{};
        const std::array<std::span<const std::byte>, 3> contents{bytesOf(materialData), bytesOf(instanceData), std::span<const std::byte>(frameData)};
        const char* labels[3] = {"frame materials", "frame instances", "frame lights"};
        for (int i = 0; i < 3; ++i) {
            auto b = device->createBuffer({contents[i].size(), gpu::Storage, gpu::Memory::Device, labels[i]}, contents[i]);
            if (auto* error = std::get_if<Error>(&b)) {
                releaseFrame();
                return *error;
            }
            perFrame[i] = std::get<gpu::BufferHandle>(b);
            slots[i] = std::get<std::uint32_t>(device->bindless(perFrame[i]));
        }

        // Everything reached through the bindless table is declared before the pass. The list owns
        // the per-frame buffers and destroys them once it has run.
        for (auto b : perFrame) {
            list.use(b);
            list.release(b);
        }
        for (std::uint32_t i = begin; i < end; ++i)
            list.use(meshes[i]->buffer);
        for (const auto* t : textures)
            list.use(t->texture);

        const auto clear = ids ? std::array<float, 4>{0, 0, 0, 0}
                               : std::array<float, 4>{options.clear.r, options.clear.g, options.clear.b, options.clear.a};
        list.beginPass({{{target, clear}}, gpu::DepthAttachment{depth, 1.0f}});
        Constants constants{};
        constants.materials = slots[0];
        constants.instances = slots[1];
        constants.frame = slots[2];
        gpu::PipelineHandle current{};
        bool clockwise = false;
        const GpuDevice::Impl::Object* boundMesh = nullptr;

        auto drawRun = [&](std::uint32_t first, std::uint32_t count, Kind kind) -> Status {
            const auto& item = frame.items[first];
            const auto& material = frame.materials[item.materialIndex].second;
            const std::string name = ids || !materials->entries.contains(material.shader) ? std::string() : material.shader;
            auto p = pipeline(name, kind, material.doubleSided, desc.format);
            if (auto* error = std::get_if<Error>(&p))
                return *error;
            const auto handle = std::get<gpu::PipelineHandle>(p);
            if (handle.index != current.index || handle.generation != current.generation) {
                list.setPipeline(handle);
                current = handle;
                clockwise = false;
                boundMesh = nullptr;
            }
            // A mirrored transform turns the winding over; the front face follows it.
            const bool mirrored = item.world.determinant() < 0;
            if (mirrored != clockwise) {
                list.setFrontFace(mirrored);
                clockwise = mirrored;
            }
            const auto* mesh = meshes[first];
            if (mesh != boundMesh) {
                list.setIndexBuffer(mesh->buffer, 0, true);
                boundMesh = mesh;
            }
            constants.instanceBase = first;
            constants.vertices = mesh->bufferSlot;
            constants.vertexBase = mesh->vertexBase;
            constants.material = item.materialIndex;
            list.pushConstants(std::as_bytes(std::span(&constants, 1)));
            list.drawIndexed(item.count, count, item.first, 0, 0);
            ++stats.drawCalls;
            stats.instances += count;
            return {};
        };

        auto pass = [&](bool canvas) -> Status {
            const std::uint32_t from = canvas ? frame.canvasBegin : 0;
            const std::uint32_t to = canvas ? static_cast<std::uint32_t>(frame.items.size()) : frame.canvasBegin;
            for (const auto& view : frame.views) {
                const Rect rect = pixels(view.lens, width, height);
                if (rect.width == 0 || rect.height == 0)
                    continue;
                list.setViewport(static_cast<float>(rect.x), static_cast<float>(rect.y), static_cast<float>(rect.width),
                                 static_cast<float>(rect.height));
                list.setScissor(rect.x, rect.y, rect.width, rect.height);
                if (!canvas)
                    list.clearRect(clear, 1.0f, rect.x, rect.y, rect.width, rect.height);
                const float aspect = static_cast<float>(rect.width) / static_cast<float>(rect.height);
                viewRows(view, aspect, constants.view);
                const auto eye = view.world.origin;
                constants.eye[0] = eye.x;
                constants.eye[1] = eye.y;
                constants.eye[2] = eye.z;
                auto visible = [&](const DrawItem& item) { return (item.layers & view.lens.layers) && (!ids || item.pick); };
                for (std::uint32_t i = from; i < to;) {
                    const auto& item = frame.items[i];
                    if (!visible(item)) {
                        ++i;
                        continue;
                    }
                    const bool blended = !canvas && i >= frame.blendedBegin;
                    std::uint32_t j = i + 1;
                    // Opaque runs of one mesh range, material and handedness become one instanced draw.
                    if (!canvas && !blended) {
                        const bool mirrored = item.world.determinant() < 0;
                        while (j < to && j < frame.blendedBegin) {
                            const auto& next = frame.items[j];
                            if (!visible(next) || next.materialIndex != item.materialIndex || next.mesh != item.mesh ||
                                next.meshVersion != item.meshVersion || next.first != item.first || next.count != item.count ||
                                (next.world.determinant() < 0) != mirrored)
                                break;
                            ++j;
                        }
                    }
                    const Kind kind = ids ? (canvas ? Kind::IdsCanvas : Kind::Ids)
                                          : canvas ? Kind::Canvas : blended ? Kind::Blended : Kind::Opaque;
                    if (auto error = drawRun(i, j - i, kind))
                        return error;
                    i = j;
                }
            }
            return {};
        };

        Status status;
        if (options.threeD)
            status = pass(false);
        if (!status && options.canvas && frame.canvasBegin < frame.items.size())
            status = pass(true);
        list.endPass();
        if (status)
            return *status;
        return stats;
    }
};

Renderer::Renderer(gpu::Device& device, GpuDevice& objects, render::DeviceCache& cache, Materials& materials)
    : impl_(std::make_unique<Impl>()) {
    impl_->device = &device;
    impl_->objects = objects.impl_.get();
    impl_->cache = &cache;
    impl_->materials = materials.impl_.get();
}

Renderer::~Renderer() = default;

Result<Stats> Renderer::draw(const Frame& frame, gpu::CommandList& list, gpu::TextureHandle target, const Options& options) {
    return impl_->record(frame, list, target, options, false);
}

Result<Stats> Renderer::drawIds(const Frame& frame, gpu::CommandList& list, gpu::TextureHandle target, const Options& options) {
    return impl_->record(frame, list, target, options, true);
}
}
