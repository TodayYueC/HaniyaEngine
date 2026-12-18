#include "FrameRenderer.hpp"
#include <haniya/render/ViewOrder.hpp>
#include "raylib.h"
#include "raymath.h"
#include "rlgl.h"
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <algorithm>
#include <regex>
#include <sstream>
#include <unordered_map>
#include <unordered_set>

namespace haniya::gfx {
namespace {
using render::Affine;
using render::DrawItem;
using render::Frame;
using render::Vec3;

::Color clearBytes(render::Color color) {
    auto byte = [](float v) {
        return static_cast<unsigned char>(std::lround(std::clamp(v, 0.f, 1.f) * 255));
    };
    return {byte(color.r), byte(color.g), byte(color.b), byte(color.a)};
}

constexpr const char* vertexShader = R"(#version 330
in vec3 vertexPosition;
in vec2 vertexTexCoord;
in vec3 vertexNormal;
in vec4 vertexColor;
in mat4 instanceTransform;
in vec4 instanceTint;
in vec4 instanceParams;
in vec4 instanceId;
uniform mat4 mvp;
out vec3 fragPosition;
out vec3 fragNormal;
out vec4 fragColor;
out vec2 fragTexCoord;
out vec4 fragInstance;
flat out vec4 fragId;
void main() {
    fragInstance = instanceParams;
    fragId = instanceId;
    vec4 world = instanceTransform * vec4(vertexPosition, 1.0);
    fragPosition = world.xyz;
    fragNormal = transpose(inverse(mat3(instanceTransform))) * vertexNormal;
    fragColor = vertexColor * instanceTint;
    fragTexCoord = vertexTexCoord;
    gl_Position = mvp * world;
}
)";

constexpr const char* fragmentHeader = R"(#version 330
in vec3 fragPosition;
in vec3 fragNormal;
in vec4 fragColor;
in vec2 fragTexCoord;
in vec4 fragInstance;
flat in vec4 fragId;
uniform sampler2D texture0;
uniform vec4 baseColor;
uniform vec3 emissive;
uniform vec4 materialParams;
uniform int hasTexture;
uniform int srgbTexture;
uniform int surfaceFlags;
uniform int maskMode;
uniform float cutoff;
uniform vec3 ambient;
uniform int lightCount;
uniform vec4 lightVector[4];
uniform vec4 lightColor[4];
uniform vec4 lightSpot[4];
uniform int idPass;
out vec4 finalColor;
struct Surface {
    vec3 position;
    vec3 normal;
    vec2 uv;
    vec4 albedo;
    vec3 emissive;
    vec4 material;
    vec4 instance;
};
vec3 lighting(vec3 position, vec3 normal) {
    vec3 sum = ambient;
    for (int i = 0; i < lightCount; ++i) {
        vec3 l;
        float fade = 1.0;
        if (lightVector[i].w < 0.5) {
            l = -lightVector[i].xyz;
        } else {
            vec3 d = lightVector[i].xyz - position;
            float distance = length(d);
            l = d / max(distance, 1e-4);
            fade = clamp(1.0 - distance / lightColor[i].w, 0.0, 1.0);
            if (lightVector[i].w > 1.5) fade *= smoothstep(lightSpot[i].w, min(lightSpot[i].w + 0.05, 1.0), dot(-l, lightSpot[i].xyz));
        }
        sum += lightColor[i].rgb * max(dot(normal, l), 0.0) * fade;
    }
    return sum;
}
vec4 standard(Surface s) {
    return vec4(s.albedo.rgb * lighting(s.position, s.normal) + s.emissive, s.albedo.a);
}
)";

constexpr const char* fragmentMain = R"(
#line 100000
void main() {
    vec4 albedo = baseColor * fragColor;
    if (hasTexture == 1) {
        vec4 t = texture(texture0, fragTexCoord);
        if (srgbTexture == 1) t.rgb = pow(t.rgb, vec3(2.2));
        if ((surfaceFlags & 2) != 0)
            albedo.a *= clamp((t.r - 0.5) / max(fwidth(t.r), 1e-5) + 0.5, 0.0, 1.0);
        else
            albedo *= t;
    }
    if (maskMode == 1 && albedo.a < cutoff) discard;
    if (idPass == 1) {
        finalColor = fragId;
        return;
    }
    vec3 n = normalize(fragNormal);
    if (!gl_FrontFacing) n = -n;
    vec4 c = (surfaceFlags & 1) != 0 ? vec4(albedo.rgb + emissive, albedo.a) : shade(Surface(fragPosition, n, fragTexCoord, albedo, emissive, materialParams, fragInstance));
    finalColor = vec4(pow(max(c.rgb, vec3(0.0)), vec3(1.0 / 2.2)), c.a);
}
)";

constexpr const char* effectHeader = R"(#version 330
in vec2 fragTexCoord;
in vec4 fragColor;
uniform sampler2D texture0;
out vec4 finalColor;
#define source texture0
)";

constexpr const char* effectMain = R"(
#line 100000
void main() { finalColor = effect(fragTexCoord); }
)";

std::string* captured = nullptr;
void capture(int, const char* text, va_list args) {
    if (!captured) return;
    char buffer[4096];
    std::vsnprintf(buffer, sizeof buffer, text, args);
    *captured += buffer;
    *captured += '\n';
}

// Loads a program, returning the GL log on failure.
Result<::Shader> load(const char* vs, const std::string& fs, const std::string& name) {
    std::string log;
    captured = &log;
    SetTraceLogCallback(capture);
    SetTraceLogLevel(LOG_WARNING);
    ::Shader shader = LoadShaderFromMemory(vs, fs.c_str());
    SetTraceLogLevel(LOG_NONE);
    SetTraceLogCallback(nullptr);
    captured = nullptr;
    if (shader.id != 0 && shader.id != rlGetShaderIdDefault()) return shader;
    UnloadShader(shader);
    // Drivers write "0(12) : error ...", "ERROR: 0:12: ..." or, on Mesa, "0:12(5): error: ...".
    // #line 1 makes these user lines.
    std::smatch match;
    static const std::regex located(R"((?:\b0\((\d+)\)|\b0:(\d+)(?:\(\d+\))?:)\s*:?\s*(.*))");
    std::string message = "compile failed";
    std::istringstream lines(log);
    for (std::string line; std::getline(lines, line);) {
        if (line.find("rror") == std::string::npos) continue;
        if (std::regex_search(line, match, located)) {
            const auto number = std::stoul(match[1].matched ? match[1].str() : match[2].str());
            if (number >= 100000) return Error{ErrorCode::Script, "shader." + name, "engine wrapper failed: " + match[3].str()};
            return Error{ErrorCode::Script, "shader." + name, "line " + std::to_string(number) + ": " + match[3].str()};
        }
        message = line;
    }
    return Error{ErrorCode::Script, "shader." + name, message};
}

struct Program {
    ::Shader shader{};
    int baseColor{}, emissive{}, materialParams{}, hasTexture{}, srgbTexture{}, surfaceFlags{}, maskMode{}, cutoff{}, ambient{},
        lightCount{}, lightVector{}, lightColor{}, lightSpot{}, idPass{};
    // Per-instance attributes: transform (4 slots), tint, params and pick id. -1 when unused.
    int transform{}, tint{}, params{}, id{};
    void locate() {
        transform = GetShaderLocationAttrib(shader, "instanceTransform");
        tint = GetShaderLocationAttrib(shader, "instanceTint");
        params = GetShaderLocationAttrib(shader, "instanceParams");
        id = GetShaderLocationAttrib(shader, "instanceId");
        auto at = [&](const char* name) { return GetShaderLocation(shader, name); };
        baseColor = at("baseColor");
        emissive = at("emissive");
        materialParams = at("materialParams");
        hasTexture = at("hasTexture");
        srgbTexture = at("srgbTexture");
        surfaceFlags = at("surfaceFlags");
        maskMode = at("maskMode");
        cutoff = at("cutoff");
        ambient = at("ambient");
        lightCount = at("lightCount");
        lightVector = at("lightVector");
        lightColor = at("lightColor");
        lightSpot = at("lightSpot");
        idPass = at("idPass");
    }
};

// 16 floats of transform, then tint, params and pick id: 28 floats per instance.
constexpr int instanceFloats = 28;

// Instanced draw with every per-instance difference as a vertex attribute, so one batch is one
// call whatever its tints, params or pick ids. Follows raylib's DrawMeshInstanced.
void instanced(const ::Mesh& mesh, const Program& prog, const std::vector<float>& data, const ::Texture* texture) {
    const int count = int(data.size() / instanceFloats), stride = instanceFloats * int(sizeof(float));
    rlEnableShader(prog.shader.id);
    rlEnableVertexArray(mesh.vaoId);
    const unsigned buffer = rlLoadVertexBuffer(data.data(), int(data.size() * sizeof(float)), false);
    std::vector<int> enabled;
    auto attribute = [&](int location, int offset) {
        if (location < 0) return;
        rlEnableVertexAttribute(unsigned(location));
        rlSetVertexAttribute(unsigned(location), 4, RL_FLOAT, false, stride, offset);
        rlSetVertexAttributeDivisor(unsigned(location), 1);
        enabled.push_back(location);
    };
    if (prog.transform >= 0)
        for (int i = 0; i < 4; ++i) attribute(prog.transform + i, 16 * i);
    attribute(prog.tint, 64);
    attribute(prog.params, 80);
    attribute(prog.id, 96);
    rlDisableVertexBuffer();
    if (texture) {
        rlActiveTextureSlot(0);
        rlEnableTexture(texture->id);
        const int unit = 0;
        if (prog.shader.locs[SHADER_LOC_MAP_DIFFUSE] >= 0) rlSetUniform(prog.shader.locs[SHADER_LOC_MAP_DIFFUSE], &unit, SHADER_UNIFORM_INT, 1);
    }
    rlSetUniformMatrix(prog.shader.locs[SHADER_LOC_MATRIX_MVP], MatrixMultiply(rlGetMatrixModelview(), rlGetMatrixProjection()));
    if (mesh.indices) rlDrawVertexArrayElementsInstanced(0, mesh.triangleCount * 3, nullptr, count);
    else rlDrawVertexArrayInstanced(0, mesh.vertexCount, count);
    if (texture) {
        rlActiveTextureSlot(0);
        rlDisableTexture();
    }
    // The buffer is freed below; the mesh's vertex array must not keep pointing at it.
    for (const auto location : enabled) {
        rlSetVertexAttributeDivisor(unsigned(location), 0);
        rlDisableVertexAttribute(unsigned(location));
    }
    rlDisableVertexArray();
    rlDisableShader();
    rlUnloadVertexBuffer(buffer);
}

void column(float* m, const Affine& a) {
    const Vec3 c[4]{a.axis[0], a.axis[1], a.axis[2], a.origin};
    for (int i = 0; i < 4; ++i) {
        m[4 * i] = c[i].x;
        m[4 * i + 1] = c[i].y;
        m[4 * i + 2] = c[i].z;
        m[4 * i + 3] = i == 3 ? 1.f : 0.f;
    }
}

void vec4(int loc, const float* v, const ::Shader& s) {
    if (loc >= 0) SetShaderValue(s, loc, v, SHADER_UNIFORM_VEC4);
}
}

// ---------------------------------------------------------------- device

struct RaylibDevice::Impl {
    std::uint64_t next = 1;
    std::unordered_map<std::uint64_t, std::vector<std::pair<std::uint32_t, ::Mesh>>> meshes;
    std::unordered_map<std::uint64_t, ::Texture> textures;
    std::unordered_set<std::uint64_t> srgb;
};

RaylibDevice::RaylibDevice() : impl_(new Impl) {}
RaylibDevice::~RaylibDevice() {
    for (auto& [id, ranges] : impl_->meshes)
        for (auto& [first, m] : ranges) UnloadMesh(m);
    for (auto& [id, t] : impl_->textures) UnloadTexture(t);
    delete impl_;
}

Result<std::uint64_t> RaylibDevice::upload(const render::MeshData& data) {
    if (!IsWindowReady()) return Error{ErrorCode::Locked, "device", "no graphics context"};
    if (!data.layout.empty()) return Error{ErrorCode::Unsupported, "device", "custom vertex layouts unsupported"};
    render::MeshData m = data;
    if (m.normals.empty())
        if (auto error = render::computeNormals(m)) return *error;
    // raylib draws whole meshes, so each submesh range becomes its own mesh.
    std::vector<render::Submesh> ranges = m.submeshes;
    if (ranges.empty()) ranges.push_back({0, std::uint32_t(m.indices.size()), 0});
    std::vector<std::pair<std::uint32_t, ::Mesh>> uploaded;
    for (const auto& range : ranges) {
        render::MeshData part;
        std::unordered_map<std::uint32_t, std::uint32_t> remap;
        for (std::uint32_t i = range.first; i < range.first + range.count; ++i) {
            auto [it, inserted] = remap.emplace(m.indices[i], std::uint32_t(part.positions.size()));
            if (inserted) {
                part.positions.push_back(m.positions[m.indices[i]]);
                part.normals.push_back(m.normals[m.indices[i]]);
                if (!m.uvs.empty()) part.uvs.push_back(m.uvs[m.indices[i]]);
                if (!m.colors.empty()) part.colors.push_back(m.colors[m.indices[i]]);
            }
            part.indices.push_back(it->second);
        }
        auto mesh = uploadPart(part);
        if (!mesh.vaoId) {
            for (auto& [f, done] : uploaded) UnloadMesh(done);
            return Error{ErrorCode::Exhausted, "device", "mesh upload failed"};
        }
        uploaded.emplace_back(range.first, mesh);
    }
    const auto id = impl_->next++;
    impl_->meshes[id] = std::move(uploaded);
    return id;
}

::Mesh RaylibDevice::uploadPart(const render::MeshData& m) {
    // raylib indexes with 16 bits; larger parts are drawn without an index buffer.
    const bool indexed = m.positions.size() <= 65535;
    const std::size_t count = indexed ? m.positions.size() : m.indices.size();
    ::Mesh mesh{};
    mesh.vertexCount = int(count);
    mesh.triangleCount = int(m.indices.size() / 3);
    mesh.vertices = static_cast<float*>(MemAlloc(unsigned(count * 3 * sizeof(float))));
    mesh.normals = static_cast<float*>(MemAlloc(unsigned(count * 3 * sizeof(float))));
    mesh.texcoords = static_cast<float*>(MemAlloc(unsigned(count * 2 * sizeof(float))));
    mesh.colors = static_cast<unsigned char*>(MemAlloc(unsigned(count * 4)));
    for (std::size_t i = 0; i < count; ++i) {
        const auto v = indexed ? i : m.indices[i];
        const auto& p = m.positions[v];
        const auto& n = m.normals[v];
        mesh.vertices[3 * i] = p.x; mesh.vertices[3 * i + 1] = p.y; mesh.vertices[3 * i + 2] = p.z;
        mesh.normals[3 * i] = n.x; mesh.normals[3 * i + 1] = n.y; mesh.normals[3 * i + 2] = n.z;
        const auto uv = m.uvs.empty() ? render::Vec2{} : m.uvs[v];
        mesh.texcoords[2 * i] = uv.x;
        mesh.texcoords[2 * i + 1] = uv.y;
        const auto c = m.colors.empty() ? render::Color{} : m.colors[v];
        const float channels[4]{c.r, c.g, c.b, c.a};
        for (int k = 0; k < 4; ++k) mesh.colors[4 * i + k] = static_cast<unsigned char>(std::lround(std::clamp(channels[k], 0.f, 1.f) * 255));
    }
    if (indexed) {
        mesh.indices = static_cast<unsigned short*>(MemAlloc(unsigned(m.indices.size() * sizeof(unsigned short))));
        for (std::size_t i = 0; i < m.indices.size(); ++i) mesh.indices[i] = static_cast<unsigned short>(m.indices[i]);
    }
    UploadMesh(&mesh, false);
    if (!mesh.vaoId) {
        UnloadMesh(mesh);
        return ::Mesh{};
    }
    return mesh;
}

Result<std::uint64_t> RaylibDevice::upload(const render::TextureData& t) {
    if (!IsWindowReady()) return Error{ErrorCode::Locked, "device", "no graphics context"};
    if ((t.format != render::PixelFormat::RGBA8 && t.format != render::PixelFormat::R8) ||
        t.dimension != render::TextureDimension::Tex2D || t.pixels.empty())
        return Error{ErrorCode::Unsupported, "device", "unsupported texture format or dimension"};
    ::Image image{};
    image.data = const_cast<std::uint8_t*>(t.pixels.data());
    image.width = int(t.width);
    image.height = int(t.height);
    image.mipmaps = 1;
    image.format = t.format == render::PixelFormat::R8 ? PIXELFORMAT_UNCOMPRESSED_GRAYSCALE : PIXELFORMAT_UNCOMPRESSED_R8G8B8A8;
    ::Texture texture = LoadTextureFromImage(image);
    if (!texture.id) return Error{ErrorCode::Exhausted, "device", "texture upload failed"};
    SetTextureFilter(texture, t.filter == render::Filter::Nearest ? TEXTURE_FILTER_POINT : TEXTURE_FILTER_BILINEAR);
    SetTextureWrap(texture, t.wrap == render::Wrap::Clamp ? TEXTURE_WRAP_CLAMP : TEXTURE_WRAP_REPEAT);
    const auto id = impl_->next++;
    impl_->textures[id] = texture;
    if (t.srgb && t.format == render::PixelFormat::RGBA8) impl_->srgb.insert(id);
    return id;
}

void RaylibDevice::destroy(std::uint64_t object) {
    if (auto it = impl_->meshes.find(object); it != impl_->meshes.end()) {
        for (auto& [first, m] : it->second) UnloadMesh(m);
        impl_->meshes.erase(it);
    } else if (auto t = impl_->textures.find(object); t != impl_->textures.end()) {
        UnloadTexture(t->second);
        impl_->textures.erase(t);
        impl_->srgb.erase(object);
    }
}

const ::Mesh* RaylibDevice::mesh(std::uint64_t object, std::uint32_t first) const {
    auto it = impl_->meshes.find(object);
    if (it == impl_->meshes.end()) return nullptr;
    for (const auto& [start, m] : it->second)
        if (start == first) return &m;
    return nullptr;
}
const ::Texture* RaylibDevice::texture(std::uint64_t object) const {
    auto it = impl_->textures.find(object);
    return it == impl_->textures.end() ? nullptr : &it->second;
}
bool RaylibDevice::srgb(std::uint64_t texture) const { return impl_->srgb.contains(texture); }
std::size_t RaylibDevice::live() const { return impl_->meshes.size() + impl_->textures.size(); }

// ---------------------------------------------------------------- shaders

struct Shaders::Impl {
    std::map<std::string, Program, std::less<>> materials;
    std::map<std::string, ::Shader, std::less<>> effects;
    std::size_t compilations{};
    ~Impl() {
        for (auto& [n, p] : materials) UnloadShader(p.shader);
        for (auto& [n, s] : effects) UnloadShader(s);
    }
};

Shaders::Shaders() : impl_(new Impl) {
    if (auto error = compile(ShaderSource{"", "vec4 shade(Surface s) { return standard(s); }", {}}))
        throw std::runtime_error("standard shader: " + error->message);
}
Shaders::~Shaders() { delete impl_; }
bool Shaders::has(std::string_view name) const { return impl_->materials.contains(name) || impl_->effects.contains(name); }
std::size_t Shaders::compilations() const { return impl_->compilations; }

Status Shaders::compile(const ShaderSource& source) {
    if (!IsWindowReady()) return Error{ErrorCode::Locked, "shader." + source.name, "no graphics context"};
    if (source.params.size() > 4) return Error{ErrorCode::OutOfRange, "shader." + source.name, "at most 4 parameters"};
    std::string fs = fragmentHeader;
    static const char* axes[] = {"x", "y", "z", "w"};
    for (std::size_t i = 0; i < source.params.size(); ++i) {
        const auto& p = source.params[i];
        if (p.empty() || !std::all_of(p.begin(), p.end(), [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }))
            return Error{ErrorCode::InvalidValue, "shader." + source.name, "parameter names are identifiers"};
        fs += "#define " + p + " s.material." + axes[i] + "\n";
    }
    fs += "#line 1\n" + source.code + fragmentMain;
    ++impl_->compilations;
    auto loaded = load(vertexShader, fs, source.name);
    if (auto* error = std::get_if<Error>(&loaded)) return *error;
    Program program{std::get<::Shader>(loaded)};
    program.locate();
    if (auto it = impl_->materials.find(source.name); it != impl_->materials.end()) {
        UnloadShader(it->second.shader);
        it->second = program;
    } else {
        impl_->materials.emplace(source.name, program);
    }
    return {};
}

Status Shaders::compile(const EffectSource& source) {
    if (!IsWindowReady()) return Error{ErrorCode::Locked, "shader." + source.name, "no graphics context"};
    if (source.name.empty()) return Error{ErrorCode::InvalidValue, "shader", "effects need a name"};
    ++impl_->compilations;
    auto loaded = load(nullptr, std::string(effectHeader) + "#line 1\n" + source.code + effectMain, source.name);
    if (auto* error = std::get_if<Error>(&loaded)) return *error;
    if (auto it = impl_->effects.find(source.name); it != impl_->effects.end()) {
        UnloadShader(it->second);
        it->second = std::get<::Shader>(loaded);
    } else {
        impl_->effects.emplace(source.name, std::get<::Shader>(loaded));
    }
    return {};
}

// ---------------------------------------------------------------- renderer

struct Renderer::Impl {
    RaylibDevice* device{};
    render::DeviceCache* cache{};
    Shaders* shaders{};
    ::RenderTexture scene{}, swap{};
    std::vector<float> data;

    ~Impl() {
        if (scene.id) UnloadRenderTexture(scene);
        if (swap.id) UnloadRenderTexture(swap);
    }
    void ensure(::RenderTexture& t, int w, int h) {
        if (t.id && t.texture.width == w && t.texture.height == h) return;
        if (t.id) UnloadRenderTexture(t);
        t = LoadRenderTexture(w, h);
    }
    const Program& program(const render::MaterialData& m) {
        auto it = shaders->impl_->materials.find(m.shader);
        // Unknown names draw with the standard shader; the caller reports them once per frame.
        return it != shaders->impl_->materials.end() ? it->second : shaders->impl_->materials.at("");
    }
    void viewport(const render::Lens& lens, int w, int h, bool upperLeft) {
        const auto& v = lens.viewport;
        const int x = int(std::lround(v[0] * float(w))), width = int(std::lround(v[2] * float(w)));
        const int height = int(std::lround(v[3] * float(h))), top = int(std::lround(v[1] * float(h)));
        const int y = upperLeft ? top : h - top - height;
        rlDrawRenderBatchActive();
        rlViewport(x, y, width, height);
        rlEnableScissorTest();
        rlScissor(x, y, width, height);
    }
    void camera(const render::ViewItem& view, int w, int h, bool zeroToOne) {
        const float aspect = (view.lens.viewport[2] * float(w)) / (view.lens.viewport[3] * float(h));
        float p[16]{};
        const float n = view.lens.nearPlane, f = view.lens.farPlane;
        if (view.lens.orthographic) {
            const float hh = view.lens.height * .5f, hw = hh * aspect;
            p[0] = 1 / hw;
            p[5] = 1 / hh;
            p[10] = zeroToOne ? 1 / (n - f) : -2 / (f - n);
            p[14] = zeroToOne ? n / (n - f) : -(f + n) / (f - n);
            p[15] = 1;
        } else {
            const float t = 1 / std::tan(view.lens.fovY * .5f);
            p[0] = t / aspect;
            p[5] = t;
            p[10] = zeroToOne ? f / (n - f) : (f + n) / (n - f);
            p[11] = -1;
            p[14] = zeroToOne ? n * f / (n - f) : 2 * f * n / (n - f);
        }
        float m[16];
        column(m, view.world.inverse().value_or(Affine{}));
        rlMatrixMode(RL_PROJECTION);
        rlLoadIdentity();
        rlMultMatrixf(p);
        rlMatrixMode(RL_MODELVIEW);
        rlLoadIdentity();
        rlMultMatrixf(m);
    }
    void lights(const Program& prog, const Frame& frame, const Options& options) {
        float vectors[16]{}, colors[16]{}, spots[16]{};
        int count = 0;
        for (const auto& l : frame.lights) {
            if (count == 4) break;
            const auto kind = float(int(l.light.kind));
            const Vec3 v = l.light.kind == render::LightKind::Directional ? l.direction : l.position;
            vectors[4 * count] = v.x; vectors[4 * count + 1] = v.y; vectors[4 * count + 2] = v.z; vectors[4 * count + 3] = kind;
            colors[4 * count] = l.light.color.x * l.light.intensity;
            colors[4 * count + 1] = l.light.color.y * l.light.intensity;
            colors[4 * count + 2] = l.light.color.z * l.light.intensity;
            colors[4 * count + 3] = l.light.range;
            spots[4 * count] = l.direction.x; spots[4 * count + 1] = l.direction.y; spots[4 * count + 2] = l.direction.z;
            spots[4 * count + 3] = std::cos(l.light.outer);
            ++count;
        }
        const auto& s = prog.shader;
        if (prog.lightCount >= 0) SetShaderValue(s, prog.lightCount, &count, SHADER_UNIFORM_INT);
        if (prog.lightVector >= 0) SetShaderValueV(s, prog.lightVector, vectors, SHADER_UNIFORM_VEC4, 4);
        if (prog.lightColor >= 0) SetShaderValueV(s, prog.lightColor, colors, SHADER_UNIFORM_VEC4, 4);
        if (prog.lightSpot >= 0) SetShaderValueV(s, prog.lightSpot, spots, SHADER_UNIFORM_VEC4, 4);
        if (prog.ambient >= 0) SetShaderValue(s, prog.ambient, &options.ambient, SHADER_UNIFORM_VEC3);
    }
    // Draws items that share mesh, range and material with one instanced call.
    Status run(const Frame& frame, const std::vector<const DrawItem*>& items, const Options& options, bool ids, Stats& stats) {
        if (items.empty()) return {};
        const auto& first = *items.front();
        const auto& material = frame.materials[first.materialIndex].second;
        const auto& prog = ids ? shaders->impl_->materials.at("") : program(material);
        const auto* mesh = device->mesh(cache->object(first.mesh, first.meshVersion), first.first);
        if (!mesh) return Error{ErrorCode::StaleHandle, "device", "frame " + std::to_string(frame.key.frame) + " was not prepared"};
        lights(prog, frame, options);
        const auto& s = prog.shader;
        const float base[4]{material.baseColor.r, material.baseColor.g, material.baseColor.b, material.baseColor.a};
        vec4(prog.baseColor, base, s);
        if (prog.emissive >= 0) SetShaderValue(s, prog.emissive, &material.emissive, SHADER_UNIFORM_VEC3);
        vec4(prog.materialParams, material.params.data(), s);
        const int mask = material.alpha == render::AlphaMode::Mask ? 1 : 0, idPass = ids ? 1 : 0;
        if (prog.maskMode >= 0) SetShaderValue(s, prog.maskMode, &mask, SHADER_UNIFORM_INT);
        if (prog.cutoff >= 0) SetShaderValue(s, prog.cutoff, &material.cutoff, SHADER_UNIFORM_FLOAT);
        if (prog.idPass >= 0) SetShaderValue(s, prog.idPass, &idPass, SHADER_UNIFORM_INT);
        const ::Texture* texture = nullptr;
        int srgb = 0;
        if (material.baseTexture) {
            const auto object = cache->object(material.baseTexture);
            texture = device->texture(object);
            srgb = texture && device->srgb(object) ? 1 : 0;
        }
        const int textured = texture ? 1 : 0;
        if (prog.hasTexture >= 0) SetShaderValue(s, prog.hasTexture, &textured, SHADER_UNIFORM_INT);
        const int flags = (material.unlit ? 1 : 0) | (material.distanceField ? 2 : 0);
        if (prog.surfaceFlags >= 0) SetShaderValue(s, prog.surfaceFlags, &flags, SHADER_UNIFORM_INT);
        if (prog.srgbTexture >= 0) SetShaderValue(s, prog.srgbTexture, &srgb, SHADER_UNIFORM_INT);
        material.doubleSided ? rlDisableBackfaceCulling() : rlEnableBackfaceCulling();
        data.resize(items.size() * instanceFloats);
        for (std::size_t i = 0; i < items.size(); ++i) {
            const auto& item = *items[i];
            float* out = data.data() + i * instanceFloats;
            column(out, item.world);
            const float values[12]{item.tint.r, item.tint.g, item.tint.b, item.tint.a,
                                   item.params[0], item.params[1], item.params[2], item.params[3],
                                   float(item.pick & 255) / 255.f, float((item.pick >> 8) & 255) / 255.f,
                                   float((item.pick >> 16) & 255) / 255.f, 1};
            std::copy(values, values + 12, out + 16);
        }
        instanced(*mesh, prog, data, texture);
        ++stats.drawCalls;
        stats.instances += items.size();
        rlEnableBackfaceCulling();
        return {};
    }
    // Leaves rlgl as raylib expects it: no depth test, depth writes and culling on, full target.
    static Status restore(Status status) {
        rlDrawRenderBatchActive();
        rlEnableColorBlend();
        rlSetBlendMode(RL_BLEND_ALPHA);
        rlDisableScissorTest();
        rlEnableDepthMask();
        rlDisableDepthTest();
        rlEnableBackfaceCulling();
        return status;
    }
    bool visible(const DrawItem& item, const render::ViewItem& view, bool ids) const {
        return (item.layers & view.lens.layers) && (!ids || item.pick);
    }
    Status pass(const Frame& frame, int w, int h, const Options& options, bool ids, bool canvas, Stats& stats) {
        if (!ids) {
            // Straight-alpha source-over: RGB is weighted by opacity, alpha already is opacity.
            rlSetBlendFactorsSeparate(RL_SRC_ALPHA, RL_ONE_MINUS_SRC_ALPHA, RL_ONE, RL_ONE_MINUS_SRC_ALPHA,
                                      RL_FUNC_ADD, RL_FUNC_ADD);
            rlSetBlendMode(RL_BLEND_CUSTOM_SEPARATE);
        }
        for (const auto& view : frame.views) {
            viewport(view.lens, w, h, options.upperLeftZeroToOne);
            bool blending = canvas && !ids;
            if (!blending) rlDisableColorBlend();
            if (!canvas) {
                const auto clear = clearBytes(ids ? render::Color{0, 0, 0, 0} : options.clear);
                rlClearColor(clear.r, clear.g, clear.b, clear.a);
                rlClearScreenBuffers();
            }
            camera(view, w, h, options.upperLeftZeroToOne);
            const std::uint32_t begin = canvas ? frame.canvasBegin : 0, end = canvas ? std::uint32_t(frame.items.size()) : frame.canvasBegin;
            canvas ? rlDisableDepthTest() : rlEnableDepthTest();
            std::vector<const DrawItem*> group;
            auto flush = [&]() -> Status {
                auto status = run(frame, group, options, ids, stats);
                group.clear();
                return status;
            };
            auto drawItem = [&](std::uint32_t i) -> Status {
                const auto& item = frame.items[i];
                if (!visible(item, view, ids)) return {};
                const bool blended = i >= frame.blendedBegin;
                const bool same = !group.empty() && (canvas || !blended) && group.back()->materialIndex == item.materialIndex &&
                                  group.back()->mesh == item.mesh && group.back()->meshVersion == item.meshVersion &&
                                  group.back()->first == item.first && group.back()->count == item.count;
                if (!group.empty() && !same)
                    if (auto error = flush()) return error;
                // Blended surfaces test depth but do not write it, after every opaque surface.
                if (blended && !ids && !blending) {
                    rlEnableColorBlend();
                    rlDisableDepthMask();
                    blending = true;
                }
                group.push_back(&item);
                if (blended && !canvas) return flush();
                return {};
            };
            const bool reorder = !canvas && render::needsBlendOrder(frame, view);
            const auto directEnd = reorder ? frame.blendedBegin : end;
            for (std::uint32_t i = begin; i < directEnd; ++i)
                if (auto error = drawItem(i)) return restore(error);
            if (reorder)
                for (auto entry : render::blendOrderForView(frame, view))
                    if (auto error = drawItem(entry.index)) return restore(error);
            if (auto error = flush()) return restore(error);
            rlEnableDepthMask();
        }
        return restore({});
    }
};

Renderer::Renderer(RaylibDevice& device, render::DeviceCache& cache, Shaders& shaders) : impl_(new Impl) {
    impl_->device = &device;
    impl_->cache = &cache;
    impl_->shaders = &shaders;
}
Renderer::~Renderer() { delete impl_; }

std::uint32_t Renderer::decode(unsigned char r, unsigned char g, unsigned char b) {
    return std::uint32_t(r) | (std::uint32_t(g) << 8) | (std::uint32_t(b) << 16);
}

Result<Stats> Renderer::draw(const Frame& frame, ::RenderTexture& target, const Options& options) {
    Stats stats;
    std::vector<std::string> effects;
    for (const auto& name : options.effects)
        (impl_->shaders->impl_->effects.contains(name) ? effects : stats.fallbacks).push_back("effect." + name);
    for (auto& name : effects) name.erase(0, 7);
    for (const auto& [handle, material] : frame.materials)
        if (!material.shader.empty() && !impl_->shaders->impl_->materials.contains(material.shader) &&
            std::find(stats.fallbacks.begin(), stats.fallbacks.end(), "shader." + material.shader) == stats.fallbacks.end())
            stats.fallbacks.push_back("shader." + material.shader);
    const int w = target.texture.width, h = target.texture.height;
    const bool post = options.threeD && !effects.empty();
    auto& first = post ? impl_->scene : target;
    if (post) impl_->ensure(impl_->scene, w, h);
    BeginTextureMode(first);
    ClearBackground(clearBytes(options.clear));
    Status status;
    if (options.threeD) status = impl_->pass(frame, w, h, options, false, false, stats);
    EndTextureMode();
    if (status) return *status;
    if (post) {
        impl_->ensure(impl_->swap, w, h);
        ::RenderTexture* source = &impl_->scene;
        for (std::size_t i = 0; i < effects.size(); ++i) {
            ::RenderTexture* destination = i + 1 == effects.size() ? &target : (source == &impl_->scene ? &impl_->swap : &impl_->scene);
            BeginTextureMode(*destination);
            BeginShaderMode(impl_->shaders->impl_->effects.at(effects[i]));
            DrawTextureRec(source->texture, {0, 0, float(w), float(-h)}, {0, 0}, WHITE);
            EndShaderMode();
            EndTextureMode();
            ++stats.drawCalls;
            source = destination;
        }
    }
    if (options.canvas && frame.canvasBegin < frame.items.size()) {
        BeginTextureMode(target);
        status = impl_->pass(frame, w, h, options, false, true, stats);
        EndTextureMode();
        if (status) return *status;
    }
    return stats;
}

Result<Stats> Renderer::drawIds(const Frame& frame, ::RenderTexture& target, const Options& options) {
    Stats stats;
    const int w = target.texture.width, h = target.texture.height;
    BeginTextureMode(target);
    ClearBackground({0, 0, 0, 0});
    rlDisableColorBlend();
    Status status;
    if (options.threeD) status = impl_->pass(frame, w, h, options, true, false, stats);
    if (!status && options.canvas && frame.canvasBegin < frame.items.size()) status = impl_->pass(frame, w, h, options, true, true, stats);
    rlEnableColorBlend();
    EndTextureMode();
    if (status) return *status;
    return stats;
}

std::array<unsigned char, 4> readPixel(const ::RenderTexture& target, int x, int y) {
    ::Image image = LoadImageFromTexture(target.texture);
    const auto color = GetImageColor(image, x, target.texture.height - 1 - y);
    UnloadImage(image);
    return {color.r, color.g, color.b, color.a};
}
}
