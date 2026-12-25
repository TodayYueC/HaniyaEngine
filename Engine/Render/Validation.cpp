#include <haniya/render/Half.hpp>
#include <haniya/render/Resources.hpp>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <set>
#include <tuple>

namespace haniya::render {
namespace {
bool finite(Vec2 v) { return std::isfinite(v.x) && std::isfinite(v.y); }
bool finite(Vec4 v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z) && std::isfinite(v.w); }
bool finite(Color c) { return std::isfinite(c.r) && std::isfinite(c.g) && std::isfinite(c.b) && std::isfinite(c.a); }
bool unit(float v) { return std::isfinite(v) && v >= 0 && v <= 1; }
Error invalid(std::string path, std::string message) { return Error{ErrorCode::InvalidValue, std::move(path), std::move(message)}; }
std::string at(const char* field, std::size_t i) { return std::string("mesh.") + field + "[" + std::to_string(i) + "]"; }

bool asciiIdent(std::string_view s) {
    if (s.empty() || !(std::isalpha(static_cast<unsigned char>(s[0])) || s[0] == '_')) return false;
    return std::all_of(s.begin(), s.end(), [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; });
}
}  // namespace

std::size_t componentBytes(AttributeFormat format) noexcept {
    switch (format) {
    case AttributeFormat::F32:
    case AttributeFormat::U32: return 4;
    case AttributeFormat::F16:
    case AttributeFormat::U16: return 2;
    case AttributeFormat::U8Norm: return 1;
    }
    return 0;
}

std::size_t attributeBytes(const VertexAttribute& attr) noexcept {
    return componentBytes(attr.format) * attr.components;
}

const VertexAttribute* findAttribute(const VertexLayout& layout, std::string_view name) noexcept {
    for (const auto& a : layout.attributes)
        if (a.name == name) return &a;
    return nullptr;
}

const VertexAttribute* positionAttribute(const VertexLayout& layout) noexcept {
    if (const auto* p = findAttribute(layout, "position")) return p;
    return findAttribute(layout, "aPosition");
}

std::uint32_t vertexCount(const MeshData& m) noexcept {
    if (m.layout.empty()) return static_cast<std::uint32_t>(m.positions.size());
    if (m.vertexCount != 0) return m.vertexCount;
    if (m.layout.streams.empty() || m.vertexStreams.empty() || m.layout.streams[0].stride == 0) return 0;
    return static_cast<std::uint32_t>(m.vertexStreams[0].size() / m.layout.streams[0].stride);
}

Vec3 vertexPosition(const MeshData& m, std::uint32_t index) noexcept {
    if (m.layout.empty()) return m.positions[index];
    const auto* pos = positionAttribute(m.layout);
    if (!pos || pos->stream >= m.vertexStreams.size()) return {};
    const auto stride = m.layout.streams[pos->stream].stride;
    const auto byteOffset = std::size_t(index) * stride + pos->offset;
    Vec3 out{};
    if (byteOffset + sizeof(Vec3) <= m.vertexStreams[pos->stream].size())
        std::memcpy(&out, m.vertexStreams[pos->stream].data() + byteOffset, sizeof(Vec3));
    return out;
}

std::array<float, 4> attributeValue(const MeshData& mesh, const VertexAttribute& a, std::uint32_t vertex) noexcept {
    std::array<float, 4> out{0, 0, 0, 1};
    const auto* from = mesh.vertexStreams[a.stream].data() + std::size_t(vertex) * mesh.layout.streams[a.stream].stride + a.offset;
    const auto read = [&]<class T>(T value, std::size_t i) {
        std::memcpy(&value, from + i * sizeof(T), sizeof(T));
        return value;
    };
    for (std::size_t i = 0; i < a.components; ++i) switch (a.format) {
        case AttributeFormat::F32: out[i] = read(0.f, i); break;
        case AttributeFormat::F16: out[i] = fromHalf(read(std::uint16_t{}, i)); break;
        case AttributeFormat::U8Norm: out[i] = float(read(std::uint8_t{}, i)) / 255; break;
        case AttributeFormat::U16: out[i] = float(read(std::uint16_t{}, i)); break;
        case AttributeFormat::U32: out[i] = float(read(std::uint32_t{}, i)); break;
    }
    return out;
}

PixelTraits traits(PixelFormat format) noexcept {
    using F = PixelFormat;
    using V = PixelValues;
    switch (format) {
    case F::RGBA8: return {4, 4, V::Unorm};
    case F::R8: return {1, 1, V::Unorm};
    case F::RG8: return {2, 2, V::Unorm};
    case F::RGBA16F: return {4, 8, V::Float};
    case F::RGBA32F: return {4, 16, V::Float};
    case F::R16F: return {1, 2, V::Float};
    case F::R32F: return {1, 4, V::Float};
    case F::D32F: return {1, 4, V::Depth};
    case F::RG16F: return {2, 4, V::Float};
    case F::RG32F: return {2, 8, V::Float};
    case F::RG11B10F: return {3, 4, V::Float, true};
    case F::RGB10A2: return {4, 4, V::Unorm, true};
    case F::R16: return {1, 2, V::Unorm};
    case F::RG16: return {2, 4, V::Unorm};
    case F::RGBA16: return {4, 8, V::Unorm};
    case F::R8UI: return {1, 1, V::Uint};
    case F::RG8UI: return {2, 2, V::Uint};
    case F::RGBA8UI: return {4, 4, V::Uint};
    case F::R16UI: return {1, 2, V::Uint};
    case F::RG16UI: return {2, 4, V::Uint};
    case F::RGBA16UI: return {4, 8, V::Uint};
    case F::R32UI: return {1, 4, V::Uint};
    case F::RG32UI: return {2, 8, V::Uint};
    case F::RGBA32UI: return {4, 16, V::Uint};
    case F::R8I: return {1, 1, V::Int};
    case F::RG8I: return {2, 2, V::Int};
    case F::RGBA8I: return {4, 4, V::Int};
    case F::R16I: return {1, 2, V::Int};
    case F::RG16I: return {2, 4, V::Int};
    case F::RGBA16I: return {4, 8, V::Int};
    case F::R32I: return {1, 4, V::Int};
    case F::RG32I: return {2, 8, V::Int};
    case F::RGBA32I: return {4, 16, V::Int};
    case F::BC1: return {4, 8, V::Unorm, false, 4};
    case F::BC2: case F::BC3: case F::BC7: return {4, 16, V::Unorm, false, 4};
    case F::BC4: case F::BC4S: return {1, 8, V::Unorm, false, 4};
    case F::BC5: case F::BC5S: return {2, 16, V::Unorm, false, 4};
    case F::BC6H: case F::BC6HS: return {3, 16, V::Float, false, 4};
    }
    return {};
}

std::size_t channels(PixelFormat format) noexcept { return traits(format).channels; }
std::size_t bytesPerTexel(PixelFormat format) noexcept { return traits(format).bytes; }
std::uint64_t imageBytes(PixelFormat format, std::uint32_t width, std::uint32_t height) noexcept {
    const auto t = traits(format);
    return ((std::uint64_t(width) + t.block - 1) / t.block) * ((std::uint64_t(height) + t.block - 1) / t.block) * t.bytes;
}
bool samePipeline(const MaterialData& a, const MaterialData& b) noexcept {
    return a.effectiveCull() == b.effectiveCull() && a.effectiveBlend() == b.effectiveBlend() && a.pixels == b.pixels &&
           a.depthTest == b.depthTest && a.effectiveDepthWrite() == b.effectiveDepthWrite() && a.polygonOffset == b.polygonOffset &&
           a.pointSize == b.pointSize && a.lineWidth == b.lineWidth && a.extended() == b.extended() && a.layered() == b.layered();
}
bool isFloatOrDepth(PixelFormat format) noexcept {
    const auto v = traits(format).values;
    return v == PixelValues::Float || v == PixelValues::Depth;
}

std::size_t bytes(const MeshData& m) noexcept {
    std::size_t total = m.positions.size() * sizeof(Vec3) + m.normals.size() * sizeof(Vec3) +
                        (m.uvs.size() + m.uvs1.size()) * sizeof(Vec2) + m.colors.size() * sizeof(Color) +
                        m.tangents.size() * sizeof(Vec4) + m.indices.size() * sizeof(std::uint32_t) +
                        m.levels.size() * sizeof(MeshLevel) + m.clusters.size() * sizeof(MeshCluster) + m.levelIndices.size() * sizeof(std::uint32_t) +
                        m.submeshes.size() * sizeof(Submesh) + std::max<std::size_t>(1, m.submeshes.size()) * sizeof(Bounds);
    for (const auto& s : m.vertexStreams) total += s.size();
    total += m.skin.binds.size() * sizeof(MeshSkin::Bind) + m.skin.joints.size() * sizeof(std::uint16_t) + m.skin.weights.size() * sizeof(float);
    for (const auto& morph : m.morphs) total += (morph.positions.size() + morph.normals.size() + morph.tangents.size()) * sizeof(Vec3);
    total += m.layout.streams.size() * sizeof(VertexStream) + m.layout.attributes.size() * sizeof(VertexAttribute);
    return total;
}

std::size_t uniformSize(UniformType type) noexcept {
    switch (type) {
    case UniformType::Float:
    case UniformType::Int:
    case UniformType::Uint:
    case UniformType::Bool: return 4;
    case UniformType::Vec2:
    case UniformType::IVec2:
    case UniformType::UVec2: return 8;
    case UniformType::Vec3: return 12;
    case UniformType::Vec4:
    case UniformType::IVec4:
    case UniformType::UVec4: return 16;
    case UniformType::Mat3: return 48;  // 3 padded vec4 rows (row-major, std430)
    case UniformType::Mat4: return 64;
    }
    return 0;
}

std::size_t uniformAlign(UniformType type) noexcept {
    switch (type) {
    case UniformType::Float:
    case UniformType::Int:
    case UniformType::Uint:
    case UniformType::Bool: return 4;
    case UniformType::Vec2:
    case UniformType::IVec2:
    case UniformType::UVec2: return 8;
    case UniformType::Vec3:
    case UniformType::Vec4:
    case UniformType::IVec4:
    case UniformType::UVec4:
    case UniformType::Mat3:
    case UniformType::Mat4: return 16;
    }
    return 0;
}

std::size_t bytes(const MaterialData& m) noexcept {
    std::size_t total = sizeof(MaterialData);
    for (const auto& [k, v] : m.uniforms) { (void)v; total += k.size() + sizeof(UniformValue); }
    for (const auto& [k, v] : m.textures) { (void)v; total += k.size() + sizeof(TextureBinding); }
    for (const auto& [k, v] : m.buffers) { (void)v; total += k.size() + sizeof(BufferHandle); }
    return total;
}

namespace {
Status validateSkin(const MeshSkin& s, std::size_t vertices) {
    if (s.empty()) return s.joints.empty() && s.weights.empty() ? Status{} : invalid("mesh.skin.binds", "joints and weights need them");
    if (!s.perVertex || s.joints.size() != vertices * s.perVertex || s.weights.size() != s.joints.size())
        return invalid("mesh.skin", "expected " + std::to_string(s.perVertex) + " joints and weights for each of " + std::to_string(vertices) + " vertices");
    for (std::size_t i = 0; i < s.binds.size(); ++i)
        if (!s.binds[i].inverse.finite()) return invalid(at("skin.binds", i), "must be finite");
    for (std::size_t v = 0; v < vertices; ++v) {
        float sum = 0;
        for (std::size_t i = v * s.perVertex; i < (v + 1) * s.perVertex; ++i) {
            if (!(s.weights[i] >= 0) || !std::isfinite(s.weights[i])) return invalid(at("skin.weights", i), "must be 0 or more");
            if (s.weights[i] > 0 && s.joints[i] >= s.binds.size())
                return Error{ErrorCode::OutOfRange, at("skin.joints", i), "there is no joint " + std::to_string(s.joints[i]) + " among " + std::to_string(s.binds.size())};
            sum += s.weights[i];
        }
        if (std::abs(sum - 1) > 1e-3f) return invalid(at("skin.weights", v * s.perVertex), "the weights of vertex " + std::to_string(v) + " add up to " + std::to_string(sum) + ", not to 1");
    }
    return {};
}
Status validateMorph(const MeshMorph& m, std::size_t vertices, const std::string& path) {
    if (std::size_t(m.first) + m.positions.size() > vertices) return Error{ErrorCode::OutOfRange, path, "more vertices than the mesh has"};
    for (const auto* list : {&m.positions, &m.normals, &m.tangents}) {
        if (list != &m.positions && !list->empty() && list->size() != m.positions.size()) return invalid(path, "normals and tangents must be as many as positions");
        for (const auto& v : *list)
            if (!finite(v)) return invalid(path, "must be finite");
    }
    return {};
}
}  // namespace

Status validate(const MeshData& m) {
    std::size_t n = 0;
    if (m.layout.empty()) {
        if (!m.vertexStreams.empty())
            return invalid("mesh.vertex_streams", "vertexStreams require a non-empty VertexLayout");
        n = m.positions.size();
        if (!n) return invalid("mesh.positions", "mesh has no vertices");
        if (n > 0xffffffffu) return Error{ErrorCode::OutOfRange, "mesh.positions", "too many vertices for 32-bit indices"};
        auto sized = [&](std::size_t count, const char* field) -> Status {
            if (count && count != n)
                return invalid(std::string("mesh.") + field,
                               "has " + std::to_string(count) + " entries for " + std::to_string(n) + " positions");
            return {};
        };
        for (auto [count, field] : {std::pair{m.normals.size(), "normals"}, std::pair{m.uvs.size(), "uvs"}, std::pair{m.uvs1.size(), "uvs1"},
                                    std::pair{m.colors.size(), "colors"}, std::pair{m.tangents.size(), "tangents"}})
            if (auto error = sized(count, field)) return error;
        for (std::size_t i = 0; i < n; ++i)
            if (!finite(m.positions[i])) return invalid(at("positions", i), "position is not finite");
        for (std::size_t i = 0; i < m.normals.size(); ++i) {
            const auto& v = m.normals[i];
            if (!finite(v) || base::length(v) < 1e-6f) return invalid(at("normals", i), "normal is not finite or has zero length");
        }
        for (std::size_t i = 0; i < m.uvs.size(); ++i)
            if (!finite(m.uvs[i])) return invalid(at("uvs", i), "uv is not finite");
        for (std::size_t i = 0; i < m.uvs1.size(); ++i)
            if (!finite(m.uvs1[i])) return invalid(at("uvs1", i), "uv is not finite");
        for (std::size_t i = 0; i < m.colors.size(); ++i)
            if (!finite(m.colors[i]) || m.colors[i].a < 0 || m.colors[i].a > 1)
                return invalid(at("colors", i), "color is not finite or alpha is outside 0..1");
        for (std::size_t i = 0; i < m.tangents.size(); ++i) {
            const auto& t = m.tangents[i];
            if (!finite(t) || base::length(Vec3{t.x, t.y, t.z}) < 1e-6f || (t.w != 1.f && t.w != -1.f))
                return invalid(at("tangents", i), "tangent must be finite with nonzero xyz and w in {-1, 1}");
        }
    } else {
        if (!m.positions.empty() || !m.normals.empty() || !m.uvs.empty() || !m.uvs1.empty() || !m.colors.empty() || !m.tangents.empty())
            return invalid("mesh.layout", "custom VertexLayout cannot be mixed with legacy attribute arrays");
        if (m.layout.streams.empty()) return invalid("mesh.layout.streams", "custom VertexLayout needs at least one stream");
        if (m.layout.attributes.empty()) return invalid("mesh.layout.attributes", "custom VertexLayout needs at least one attribute");
        if (m.vertexStreams.size() != m.layout.streams.size())
            return invalid("mesh.vertex_streams", "vertexStreams count must match layout.streams count");
        for (std::size_t s = 0; s < m.layout.streams.size(); ++s) {
            const auto stride = m.layout.streams[s].stride;
            const auto path = "mesh.layout.streams[" + std::to_string(s) + "]";
            if (stride == 0) return invalid(path, "stream stride must be > 0");
            if (m.vertexStreams[s].empty() || m.vertexStreams[s].size() % stride != 0)
                return invalid("mesh.vertex_streams[" + std::to_string(s) + "]",
                               "stream byte length must be a non-zero multiple of stride " + std::to_string(stride));
            const std::size_t count = m.vertexStreams[s].size() / stride;
            if (s == 0) n = count;
            else if (count != n)
                return invalid("mesh.vertex_streams[" + std::to_string(s) + "]",
                               "stream vertex count " + std::to_string(count) + " does not match stream 0 count " + std::to_string(n));
        }
        if (m.vertexCount != 0 && m.vertexCount != n)
            return invalid("mesh.vertex_count", "vertexCount does not match vertex stream length");
        if (n == 0) return invalid("mesh.layout", "mesh has no vertices");
        if (n > 0xffffffffu) return Error{ErrorCode::OutOfRange, "mesh.layout", "too many vertices for 32-bit indices"};
        std::set<std::string> seen;
        for (std::size_t i = 0; i < m.layout.attributes.size(); ++i) {
            const auto& a = m.layout.attributes[i];
            const auto path = "mesh.layout.attributes[" + std::to_string(i) + "]";
            if (!asciiIdent(a.name)) return invalid(path, "attribute name must be an ASCII identifier");
            if (!seen.insert(a.name).second) return invalid(path, "duplicate attribute name '" + a.name + "'");
            const auto compSize = componentBytes(a.format);
            if (!compSize) return invalid(path, "unknown attribute format");
            if (a.components < 1 || a.components > 4) return invalid(path, "components must be 1..4");
            if (a.stream >= m.layout.streams.size()) return Error{ErrorCode::OutOfRange, path, "stream index out of range"};
            const auto stride = m.layout.streams[a.stream].stride;
            if (a.offset % compSize != 0 || stride % compSize != 0)
                return invalid(path, "attribute offset and stream stride must be aligned to component size");
            if (std::uint64_t(a.offset) + compSize * a.components > stride)
                return Error{ErrorCode::OutOfRange, path, "attribute exceeds stream stride"};
        }
        const auto* pos = positionAttribute(m.layout);
        if (!pos || pos->format != AttributeFormat::F32 || pos->components < 3)
            return invalid("mesh.layout", "custom VertexLayout requires a 'position' or 'aPosition' F32 attribute with 3 or 4 components");
        for (std::uint32_t i = 0; i < n; ++i)
            if (!finite(vertexPosition(m, i))) return invalid(at("positions", i), "position is not finite");
    }
    if (auto error = validateSkin(m.skin, n)) return error;
    for (std::size_t i = 0; i < m.morphs.size(); ++i)
        if (auto error = validateMorph(m.morphs[i], n, at("morphs", i))) return error;
    if (m.indices.empty()) return invalid("mesh.indices", "mesh has no indices");
    if (m.topology > Topology::Points) return invalid("mesh.topology", "unknown topology");
    const auto per = indicesPer(m.topology);
    if (m.indices.size() % per)
        return invalid("mesh.indices", std::to_string(m.indices.size()) + " indices is not a multiple of " + std::to_string(per));
    for (std::size_t i = 0; i < m.indices.size(); ++i)
        if (m.indices[i] >= n)
            return Error{ErrorCode::OutOfRange, at("indices", i),
                         "index " + std::to_string(m.indices[i]) + " is outside " + std::to_string(n) + " vertices"};
    for (std::size_t i = 0; i < m.submeshes.size(); ++i) {
        const auto& s = m.submeshes[i];
        const auto path = at("submeshes", i);
        if (s.count == 0 || s.first % per || s.count % per)
            return invalid(path, "range must be a non-empty multiple of " + std::to_string(per));
        if (std::size_t(s.first) + s.count > m.indices.size()) return Error{ErrorCode::OutOfRange, path, "range is outside the indices"};
    }
    for (std::size_t i = 0; i < m.clusters.size(); ++i) {
        const auto& c = m.clusters[i];
        if (!finite(c.low) || !finite(c.high) || c.low.x > c.high.x || c.low.y > c.high.y || c.low.z > c.high.z) return invalid(at("clusters", i), "expected finite bounds");
    }
    for (std::size_t i = 0; i < m.levels.size(); ++i) {
        const auto& l = m.levels[i];
        const auto path = at("levels", i);
        if (l.part >= std::max<std::size_t>(m.submeshes.size(), 1)) return Error{ErrorCode::OutOfRange, path + ".part", "the mesh has " + std::to_string(std::max<std::size_t>(m.submeshes.size(), 1)) + " parts"};
        if (l.count == 0 || l.first % per || l.count % per) return invalid(path, "range must be a non-empty multiple of " + std::to_string(per));
        if (std::size_t(l.first) + l.count > m.levelIndices.size()) return Error{ErrorCode::OutOfRange, path, "range is outside the indices of the levels"};
        if (!std::isfinite(l.error) || l.error < 0) return invalid(path + ".error", "expected a finite distance of 0 or more");
        if (l.cluster != MeshLevel::whole && (l.cluster >= m.clusters.size() || m.clusters[l.cluster].part != l.part)) return invalid(path + ".cluster", "not a cluster of this part");
        // The whole part comes first: + 1 turns its number into 0.
        const auto key = [](const MeshLevel& x) { return std::tuple(x.part, x.cluster + 1, x.error); };
        if (i && key(m.levels[i - 1]) > key(l)) return invalid(path, "levels go by part and cluster, and in each from the smallest error to the largest");
    }
    for (std::size_t i = 0; i < m.levelIndices.size(); ++i)
        if (m.levelIndices[i] >= n)
            return Error{ErrorCode::OutOfRange, at("levelIndices", i), "index " + std::to_string(m.levelIndices[i]) + " is outside " + std::to_string(n) + " vertices"};
    return {};
}

static bool canHaveMipmaps(PixelFormat format) noexcept {
    const auto f = traits(format);
    return !f.integer() && !f.packed && !f.compressed() && f.values != PixelValues::Depth;
}

bool makesMipmaps(const TextureData& t) noexcept {
    const bool usual = t.format == PixelFormat::RGBA8 && t.dimension == TextureDimension::Tex2D && !writtenByGpu(t);
    return t.mipmaps.value_or(usual) && canHaveMipmaps(t.format) && t.filter != Filter::Nearest && !t.append.previous && !t.pixels.empty();
}

bool hasLevels(const TextureData& t) noexcept { return makesMipmaps(t) || !t.mipPixels.empty() || (t.mipmaps.value_or(false) && t.pixels.empty() && writtenByGpu(t)); }

std::size_t mipBytes(std::uint32_t width, std::uint32_t height) {
    std::size_t total = 0;
    while (width > 1 || height > 1) {
        width = std::max(width / 2, 1u);
        height = std::max(height / 2, 1u);
        total += std::size_t(width) * height * 4;
    }
    return total;
}

namespace {
// Smaller levels until they have at least so many bytes, and how many bytes those have.
std::pair<std::uint32_t, std::uint64_t> countLevels(const TextureData& t, std::uint64_t bytes) noexcept {
    const bool volume = t.dimension == TextureDimension::Tex3D;
    std::uint64_t total = 0;
    std::uint32_t levels = 0;
    for (std::uint32_t w = t.width, h = t.height, d = volume ? t.layers : 1; (w > 1 || h > 1 || d > 1) && total < bytes; ++levels) {
        w = std::max(w / 2, 1u), h = std::max(h / 2, 1u), d = std::max(d / 2, 1u);
        total += imageBytes(t.format, w, h) * (volume ? d : t.layers);
    }
    return {levels, total};
}
}
std::size_t levelBytes(const TextureData& t) noexcept { return std::size_t(countLevels(t, UINT64_MAX).second); }
std::uint32_t preparedLevels(const TextureData& t) noexcept {
    const auto [levels, bytes] = countLevels(t, t.mipPixels.size());
    return bytes == t.mipPixels.size() ? levels : 0;
}

Status validate(const TextureData& t) {
    if (!t.width || !t.height)
        return Error{ErrorCode::OutOfRange, "texture.size", "width and height must be at least 1"};
    const auto bpp = bytesPerTexel(t.format);
    if (!bpp) return invalid("texture.format", "unknown pixel format");
    if (t.usage == TextureUsage::None)
        return invalid("texture.usage", "texture must declare at least one usage");
    if (t.format == PixelFormat::D32F && hasUsage(t.usage, TextureUsage::Storage))
        return invalid("texture.usage", "depth format D32F cannot have Storage usage");
    switch (t.dimension) {
    case TextureDimension::Tex2D:
        if (t.layers != 1) return invalid("texture.layers", "Tex2D must have layers == 1");
        break;
    case TextureDimension::Cube:
        if (t.layers != 6) return invalid("texture.layers", "Cube texture must have layers == 6");
        if (t.width != t.height) return invalid("texture.size", "Cube texture must be square");
        break;
    case TextureDimension::Tex2DArray:
        if (t.layers == 0) return Error{ErrorCode::OutOfRange, "texture.layers", "Tex2DArray needs at least one layer"};
        break;
    case TextureDimension::Tex3D:
        if (t.layers == 0) return Error{ErrorCode::OutOfRange, "texture.depth", "a 3D texture needs a depth of at least 1"};
        if (hasUsage(t.usage, TextureUsage::RenderTarget)) return invalid("texture.usage", "a 3D texture cannot be drawn into; write it from a compute shader");
        if (t.format == PixelFormat::D32F) return invalid("texture.format", "a 3D texture cannot hold depth");
        break;
    default:
        return invalid("texture.dimension", "unknown texture dimension");
    }
    if (std::uint64_t(t.width) * t.height > (std::uint64_t(1) << 62) / (std::uint64_t(t.layers) * bpp))
        return Error{ErrorCode::OutOfRange, "texture.size", "texture byte size overflows 64 bits"};
    const bool allowEmpty = t.format == PixelFormat::D32F ||
                            hasUsage(t.usage, TextureUsage::RenderTarget) ||
                            hasUsage(t.usage, TextureUsage::Storage);
    if (t.format == PixelFormat::D32F && !t.pixels.empty())
        return invalid("texture.pixels", "depth texture cannot supply initial CPU pixels");
    if (!t.pixels.empty() || !allowEmpty) {
        const auto expected = imageBytes(t.format, t.width, t.height) * t.layers;
        if (t.pixels.size() != expected)
            return invalid("texture.pixels", "has " + std::to_string(t.pixels.size()) + " bytes, expected " + std::to_string(expected));
    }
    if (t.wrap > Wrap::Mirror || (t.wrapV && *t.wrapV > Wrap::Mirror)) return invalid("texture.wrap", "unknown texture wrap");
    if (traits(t.format).compressed() && (writtenByGpu(t) || t.append.previous))
        return invalid("texture.usage", "compressed formats are for sampling alone");
    if (t.srgb && !supportsSrgb(t))
        return invalid("texture.srgb", "sRGB is only supported for RGBA8 (without Storage), BC1, BC2, BC3 and BC7, and 2D sampled R8 textures with pixel data");
    if (t.mipmaps.value_or(false) && !canHaveMipmaps(t.format) && !hasLevels(t))
        return invalid("texture.mipmaps", "are not made for integer, packed, compressed and depth formats");
    if (!t.mipPixels.empty() && (t.pixels.empty() || t.append.previous || expandsR8(t) || !preparedLevels(t)))
        return invalid("texture.mips", "expected whole smaller levels of a texture that has pixels");
    return {};
}

Status validate(const MaterialData& m) {
    if (!finite(m.baseColor) || m.baseColor.r < 0 || m.baseColor.g < 0 || m.baseColor.b < 0 || !unit(m.baseColor.a))
        return invalid("material.base_color", "channels must be finite, color at least 0 and alpha within 0..1");
    if (!unit(m.metallic)) return Error{ErrorCode::OutOfRange, "material.metallic", "must be within 0..1"};
    if (!unit(m.roughness)) return Error{ErrorCode::OutOfRange, "material.roughness", "must be within 0..1"};
    if (!unit(m.cutoff)) return Error{ErrorCode::OutOfRange, "material.cutoff", "must be within 0..1"};
    if (m.distanceField && !m.baseTexture)
        return Error{ErrorCode::InvalidValue, "material.distance_field", "needs a base texture holding the distance field"};
    if (!finite(m.emissive) || m.emissive.x < 0 || m.emissive.y < 0 || m.emissive.z < 0)
        return invalid("material.emissive", "must be finite and not negative");
    for (float p : m.params)
        if (!std::isfinite(p)) return invalid("material.params", "must be finite");
    if (m.shader.size() > 64) return invalid("material.shader", "name is longer than 64 characters");
    if (!std::isfinite(m.normalScale)) return invalid("material.normal_scale", "must be finite");
    if (!unit(m.occlusionStrength)) return Error{ErrorCode::OutOfRange, "material.occlusion_strength", "must be within 0..1"};
    if (!std::isfinite(m.ior) || m.ior < 1) return Error{ErrorCode::OutOfRange, "material.ior", "must be at least 1"};
    if (!unit(m.specular)) return Error{ErrorCode::OutOfRange, "material.specular", "must be within 0..1"};
    if (!finite(m.specularColor) || m.specularColor.x < 0 || m.specularColor.y < 0 || m.specularColor.z < 0)
        return invalid("material.specular_color", "must be finite and not negative");
    if (!unit(m.clearcoat)) return Error{ErrorCode::OutOfRange, "material.clearcoat", "must be within 0..1"};
    if (!unit(m.clearcoatRoughness)) return Error{ErrorCode::OutOfRange, "material.clearcoat_roughness", "must be within 0..1"};
    if (!std::isfinite(m.clearcoatNormalScale)) return invalid("material.clearcoat_normal_scale", "must be finite");
    if (!finite(m.sheenColor) || m.sheenColor.x < 0 || m.sheenColor.y < 0 || m.sheenColor.z < 0)
        return invalid("material.sheen_color", "must be finite and not negative");
    if (!unit(m.sheenRoughness)) return Error{ErrorCode::OutOfRange, "material.sheen_roughness", "must be within 0..1"};
    if (!unit(m.anisotropy)) return Error{ErrorCode::OutOfRange, "material.anisotropy", "must be within 0..1"};
    if (!std::isfinite(m.anisotropyRotation)) return invalid("material.anisotropy_rotation", "must be finite");
    if (!unit(m.iridescence)) return Error{ErrorCode::OutOfRange, "material.iridescence", "must be within 0..1"};
    if (!std::isfinite(m.iridescenceIor) || m.iridescenceIor < 1) return Error{ErrorCode::OutOfRange, "material.iridescence_ior", "must be at least 1"};
    if (!std::isfinite(m.iridescenceThickness.x) || !std::isfinite(m.iridescenceThickness.y) || m.iridescenceThickness.x < 0 || m.iridescenceThickness.y < 0)
        return Error{ErrorCode::OutOfRange, "material.iridescence_thickness", "must be nanometres, at least 0"};
    if (!std::isfinite(m.pointSize) || m.pointSize < 1) return Error{ErrorCode::OutOfRange, "material.point_size", "must be at least 1 pixel"};
    if (!std::isfinite(m.lineWidth) || m.lineWidth < 1) return Error{ErrorCode::OutOfRange, "material.line_width", "must be at least 1 pixel"};
    for (const auto& [which, uv] : m.uv) {
        if (std::size_t(which) >= materialTextureCount) return invalid("material.uv", "unknown texture");
        if (uv.set > 1) return Error{ErrorCode::OutOfRange, "material.uv", "a mesh has texture coordinate sets 0 and 1"};
        if (!finite(uv.offset) || !finite(uv.scale) || !std::isfinite(uv.rotation)) return invalid("material.uv", "must be finite");
    }
    if (!std::isfinite(m.polygonOffset.factor) || !std::isfinite(m.polygonOffset.units))
        return invalid("material.polygon_offset", "factor and units must be finite");
    if (!finite(m.displacementBounds) || m.displacementBounds.x < 0 || m.displacementBounds.y < 0 || m.displacementBounds.z < 0)
        return invalid("material.displacement_bounds", "must be finite and non-negative");
    if (m.blend && static_cast<std::uint8_t>(*m.blend) > static_cast<std::uint8_t>(BlendMode::Premultiplied))
        return invalid("material.blend", "unknown blend mode");
    if (m.pixels.channels > allChannels) return invalid("material.channels", "a channel is red, green, blue or alpha");
    if (m.cull && static_cast<std::uint8_t>(*m.cull) > static_cast<std::uint8_t>(CullMode::None))
        return invalid("material.cull", "unknown cull mode");
    for (const auto& [k, v] : m.uniforms) {
        const auto path = "material.uniforms." + k;
        if (!asciiIdent(k)) return invalid(path, "uniform name must be an ASCII identifier");
        if (!uniformSize(v.type)) return invalid(path, "unknown uniform type");
        std::size_t floats = 0;
        switch (v.type) {
        case UniformType::Float: floats = 1; break;
        case UniformType::Vec2: floats = 2; break;
        case UniformType::Vec3: floats = 3; break;
        case UniformType::Vec4: floats = 4; break;
        case UniformType::Mat3: floats = 9; break;
        case UniformType::Mat4: floats = 16; break;
        default: break;
        }
        for (std::size_t i = 0; i < floats; ++i)
            if (!std::isfinite(std::bit_cast<float>(v.words[i])))
                return invalid(path, "float uniform component is not finite");
    }
    for (const auto& [k, tb] : m.textures) {
        const auto path = "material.textures." + k;
        if (!asciiIdent(k)) return invalid(path, "texture binding name must be an ASCII identifier");
        if (tb.filter && *tb.filter > Filter::Crisp)
            return invalid(path, "unknown texture filter");
        if ((tb.wrap && *tb.wrap > Wrap::Mirror) || (tb.wrapV && *tb.wrapV > Wrap::Mirror))
            return invalid(path, "unknown texture wrap");
    }
    for (const auto& [k, bh] : m.buffers) {
        (void)bh;
        if (!asciiIdent(k)) return invalid("material.buffers." + k, "buffer binding name must be an ASCII identifier");
    }
    return {};
}

Status validate(const BufferData& b) {
    if (b.size == 0) return Error{ErrorCode::OutOfRange, "buffer.size", "buffer size must be > 0"};
    if (b.usage == BufferUsage::None) return invalid("buffer.usage", "buffer must declare at least one usage");
    if (!b.data.empty() && b.data.size() != b.size)
        return invalid("buffer.data", "has " + std::to_string(b.data.size()) + " bytes, expected " + std::to_string(b.size));
    return {};
}

Bounds bounds(const MeshData& m) {
    Bounds b{};
    const auto n = vertexCount(m);
    if (!n) return b;
    b.low = b.high = vertexPosition(m, 0);
    for (std::uint32_t i = 1; i < n; ++i) {
        const auto p = vertexPosition(m, i);
        b.low = {std::min(b.low.x, p.x), std::min(b.low.y, p.y), std::min(b.low.z, p.z)};
        b.high = {std::max(b.high.x, p.x), std::max(b.high.y, p.y), std::max(b.high.z, p.z)};
    }
    return b;
}

Status computeNormals(MeshData& m) {
    if (!m.layout.empty())
        return Error{ErrorCode::Unsupported, "mesh.layout", "computeNormals only supports default SOA meshes"};
    std::vector<Vec3> sum(m.positions.size());
    for (std::size_t i = 0; m.topology == Topology::Triangles && i + 2 < m.indices.size(); i += 3) {
        const auto a = m.indices[i], b = m.indices[i + 1], c = m.indices[i + 2];
        if (a >= sum.size() || b >= sum.size() || c >= sum.size())
            return Error{ErrorCode::OutOfRange, at("indices", i), "index is outside the vertices"};
        const auto n = base::cross(m.positions[b] - m.positions[a], m.positions[c] - m.positions[a]);
        for (auto v : {a, b, c}) sum[v] = sum[v] + n;
    }
    m.normals.resize(m.positions.size());
    for (std::size_t i = 0; i < sum.size(); ++i) {
        const float l = base::length(sum[i]);
        m.normals[i] = l > 1e-12f && std::isfinite(l) ? sum[i] * (1 / l) : Vec3{0, 1, 0};
    }
    return {};
}
}
