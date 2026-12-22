#include "GlCompat.hpp"
#include <haniya/render/Device.hpp>
#include <haniya/render/ViewOrder.hpp>
#include <glad/glad.h>
#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <type_traits>
#include <unordered_map>

namespace haniya::glcompat {
using namespace render;
namespace {

constexpr const char* vertex = R"(#version 330 core
layout(location=0) in vec3 position;
layout(location=1) in vec3 normal;
layout(location=2) in vec2 uv;
layout(location=3) in vec4 color;
uniform mat4 projection, view, model;
out vec3 worldPosition, worldNormal;
out vec2 texCoord;
out vec4 vertexColor;
void main() {
    vec4 world = model * vec4(position, 1.0);
    worldPosition = world.xyz;
    worldNormal = transpose(inverse(mat3(model))) * normal;
    texCoord = uv;
    vertexColor = color;
    gl_Position = projection * view * world;
}
)";

// Match the reference's explicit gamma conversion and straight-alpha blending
// in display space, including SDF coverage computed from the unmodified red channel.
constexpr const char* fragment = R"(#version 330 core
in vec3 worldPosition, worldNormal;
in vec2 texCoord;
in vec4 vertexColor;
out vec4 finalColor;
uniform sampler2D image0;
uniform vec4 tint;
uniform vec3 emission;
uniform float cutoff;
uniform bool unlit, textured, srgb, sdf;
uniform int lightCount;
uniform vec4 lightVector[4], lightColor[4], lightSpot[4];
vec3 lighting(vec3 n) {
    vec3 sum = vec3(0.25, 0.25, 0.28);
    for (int i=0; i<lightCount; ++i) {
        vec3 l = -lightVector[i].xyz;
        float fade = 1.0;
        if (lightVector[i].w > 0.5) {
            vec3 delta = lightVector[i].xyz - worldPosition;
            float d = length(delta);
            l = delta / max(d, 1e-4);
            fade = clamp(1.0 - d / lightColor[i].w, 0.0, 1.0);
            if (lightVector[i].w > 1.5)
                fade *= smoothstep(lightSpot[i].w, min(lightSpot[i].w + 0.05, 1.0),
                                   dot(-l, lightSpot[i].xyz));
        }
        sum += lightColor[i].rgb * max(dot(n, l), 0.0) * fade;
    }
    return sum;
}
void main() {
    vec4 c = tint * vertexColor;
    if (textured) {
        vec4 t = texture(image0, texCoord);
        if (sdf)
            c.a *= clamp((t.r - 0.5) / max(fwidth(t.r), 1e-5) + 0.5, 0.0, 1.0);
        else {
            if (srgb) t.rgb = pow(t.rgb, vec3(2.2));
            c *= t;
        }
    }
    if (c.a < cutoff) discard;
    if (!unlit) c.rgb *= lighting(normalize(gl_FrontFacing ? worldNormal : -worldNormal));
    finalColor = vec4(pow(max(c.rgb + emission, vec3(0.0)), vec3(1.0 / 2.2)), c.a);
}
)";

void require(bool ok, const char* operation) {
    if (!ok) throw std::runtime_error(std::string(operation) + ": " + SDL_GetError());
}

void check(Status status) {
    if (status) throw std::runtime_error(status->path + ": " + status->message);
}

Status glStatus(const char* path) {
    if (const auto code = glGetError())
        return Error{ErrorCode::GpuFailure, path, "OpenGL error " + std::to_string(code)};
    return {};
}

// glad 1.x checks the version but not individual core function addresses.
const char* missing = nullptr;
void* resolveProc(const char* name) {
    const auto address = SDL_GL_GetProcAddress(name);
    if (!address && !missing) missing = name;
    return reinterpret_cast<void*>(address);
}

void loadContext(SDL_Window* window, SDL_GLContext context) {
    require(context != nullptr, "SDL_GL_CreateContext (desktop GL 3.3 core)");
    require(SDL_GL_MakeCurrent(window, context), "SDL_GL_MakeCurrent");
    // glad itself calls these while enumerating extensions.
    if (!SDL_GL_GetProcAddress("glGetIntegerv") || !SDL_GL_GetProcAddress("glGetStringi"))
        throw std::runtime_error("OpenGL 3.3 core query functions unavailable");
    missing = nullptr;
    if (!gladLoadGLLoader(resolveProc) || !GLAD_GL_VERSION_3_3)
        throw std::runtime_error("glad could not load desktop OpenGL 3.3 core");
    if (missing) throw std::runtime_error(std::string("Missing OpenGL function: ") + missing);
    GLint profile = 0;
    glGetIntegerv(GL_CONTEXT_PROFILE_MASK, &profile);
    auto attribute = [](SDL_GLAttr key) {
        int value{};
        require(SDL_GL_GetAttribute(key, &value), "SDL_GL_GetAttribute");
        return value;
    };
    if (!(profile & GL_CONTEXT_CORE_PROFILE_BIT) || attribute(SDL_GL_DEPTH_SIZE) < 24 ||
        !attribute(SDL_GL_DOUBLEBUFFER) || attribute(SDL_GL_RED_SIZE) < 8 ||
        attribute(SDL_GL_GREEN_SIZE) < 8 || attribute(SDL_GL_BLUE_SIZE) < 8)
        throw std::runtime_error("OpenGL requires a core profile, RGB8, 24-bit depth and double buffering");
    check(glStatus("GL context"));
    (void)SDL_GL_SetSwapInterval(1);
}

struct Program {
    GLuint id{};
    ~Program() {
        if (id) {
            glUseProgram(0);
            glDeleteProgram(id);
        }
    }
    void attach(GLenum type, const char* source) {
        const auto shader = glCreateShader(type);
        if (!shader) throw std::runtime_error("glCreateShader failed");
        glShaderSource(shader, 1, &source, nullptr);
        glCompileShader(shader);
        GLint ok{};
        glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
        if (!ok) {
            char log[4096]{};
            glGetShaderInfoLog(shader, sizeof log, nullptr, log);
            glDeleteShader(shader);
            throw std::runtime_error(std::string("GLSL 330 compilation failed: ") + log);
        }
        glAttachShader(id, shader);
        glDeleteShader(shader);
    }
    void link() {
        id = glCreateProgram();
        if (!id) throw std::runtime_error("glCreateProgram failed");
        attach(GL_VERTEX_SHADER, vertex);
        attach(GL_FRAGMENT_SHADER, fragment);
        glLinkProgram(id);
        GLint ok{};
        glGetProgramiv(id, GL_LINK_STATUS, &ok);
        if (!ok) {
            char log[4096]{};
            glGetProgramInfoLog(id, sizeof log, nullptr, log);
            throw std::runtime_error(std::string("GLSL 330 link failed: ") + log);
        }
        glUseProgram(id);
    }
    GLint uniform(const char* name) const {
        const auto loc = glGetUniformLocation(id, name);
        if (loc < 0) throw std::runtime_error(std::string("Missing GLSL uniform: ") + name);
        return loc;
    }
};

void matrix(GLint location, const Affine& a) {
    const auto& [x,y,z] = a.axis;
    const float m[]{x.x,x.y,x.z,0, y.x,y.y,y.z,0, z.x,z.y,z.z,0, a.origin.x,a.origin.y,a.origin.z,1};
    glUniformMatrix4fv(location, 1, GL_FALSE, m);
}

struct Vertex {
    Vec3 position, normal;
    Vec2 uv;
    Color color;
};

struct Object {
    GLuint vao{}, buffers[2]{}, texture{};
    bool srgb{};
    ~Object() {
        if (vao) glDeleteVertexArrays(1, &vao);
        if (buffers[0]) glDeleteBuffers(2, buffers);
        if (texture) glDeleteTextures(1, &texture);
    }
};
}

void requestContext() {
    auto set = [](SDL_GLAttr key, int value) {
        require(SDL_GL_SetAttribute(key, value), "SDL_GL_SetAttribute (desktop GL 3.3 core)");
    };
    set(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    set(SDL_GL_CONTEXT_MINOR_VERSION, 3);
    set(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    set(SDL_GL_RED_SIZE, 8);
    set(SDL_GL_GREEN_SIZE, 8);
    set(SDL_GL_BLUE_SIZE, 8);
    set(SDL_GL_DOUBLEBUFFER, 1);
    set(SDL_GL_DEPTH_SIZE, 24);
}

render::Status checkFrame(const render::Frame& frame) {
    if (!frame.skipped.empty()) return frame.skipped.front().error;
    if (frame.views.empty()) return Error{ErrorCode::MissingComponent, "GL", "missing camera"};
    for (const auto& view : frame.views) {
        if (auto e = validate(view.lens)) return e;
        if (!view.world.inverse()) return Error{ErrorCode::InvalidValue, "GL", "singular camera"};
    }
    if (frame.lights.size() > 4) return Error{ErrorCode::Unsupported, "GL", "at most four lights"};
    for (const auto& light : frame.lights) {
        if (auto e = validate(light.light)) return e;
        if (kindName(light.light.kind) == "unknown") return Error{ErrorCode::Unsupported, "GL", "unknown light"};
        if (light.light.castShadows) return Error{ErrorCode::Unsupported, "GL", "shadows unsupported"};
    }
    for (const auto& [handle, t] : frame.textures) {
        if (!t) return Error{ErrorCode::StaleHandle, "GL texture", "missing texture data"};
        if ((t->format != PixelFormat::RGBA8 && t->format != PixelFormat::R8) ||
            t->dimension != TextureDimension::Tex2D || t->pixels.empty() ||
            (t->filter != Filter::Nearest && t->filter != Filter::Linear) ||
            (t->wrap != Wrap::Clamp && t->wrap != Wrap::Repeat) || (t->wrapV && *t->wrapV != t->wrap))
            return Error{ErrorCode::Unsupported, "GL texture " + std::to_string(handle.slot), "unsupported format or sampler"};
    }
    if (!frame.buffers.empty())
        return Error{ErrorCode::Unsupported, "GL", "GPU buffers unsupported"};
    for (const auto& [handle, m] : frame.materials) {
        const auto path = "GL.material[" + std::to_string(handle.slot) + "]";
        if (!m.shader.empty()) return Error{ErrorCode::Unsupported, path, "unsupported shader: " + m.shader};
        if (m.alpha != AlphaMode::Opaque && m.alpha != AlphaMode::Mask && m.alpha != AlphaMode::Blend)
            return Error{ErrorCode::Unsupported, path, "unsupported alpha mode"};
        if (m.params != std::array<float, 4>{})
            return Error{ErrorCode::Unsupported, path, "custom material parameters unsupported"};
        if (m.normalTexture || m.metallic != 0 || m.roughness != 1 || m.normalScale != 1 ||
            m.metallicRoughnessTexture || m.occlusionTexture || m.occlusionStrength != 1 || m.emissiveTexture ||
            m.extended() || m.blend.has_value() || !m.depthTest || m.depthWrite.has_value() || m.cull.has_value() ||
            m.polygonOffset != PolygonOffset{} || m.displacementBounds != Vec3{} ||
            !m.uniforms.empty() || !m.textures.empty() || !m.buffers.empty())
            return Error{ErrorCode::Unsupported, path, "normal maps, PBR slots, custom pipeline state and bindings unsupported"};
        if (auto e = validate(m)) return e;
        if (m.baseTexture) {
            const auto it = std::find_if(frame.textures.begin(), frame.textures.end(),
                [&](const auto& entry) { return entry.first == m.baseTexture; });
            if (it == frame.textures.end() || !it->second)
                return Error{ErrorCode::StaleHandle, path, "missing base texture"};
            if (m.distanceField && it->second->srgb && it->second->format == PixelFormat::RGBA8)
                return Error{ErrorCode::Unsupported, path, "SDF requires a linear texture"};
        }
    }
    return {};
}

struct Renderer::Impl final : Device {
    platform::Window& window;
    SDL_Window* native;
    std::unique_ptr<std::remove_pointer_t<SDL_GLContext>, decltype(&SDL_GL_DestroyContext)> context;
    Program program;
    std::unordered_map<std::uint64_t, Object> objects;
    std::uint64_t next = 1;
    DeviceCache cache{*this};
    GLint maxTexture{};
    GLint model{}, tint{}, emission{}, unlit{}, sdf{}, textured{}, srgb{}, cutoff{};

    explicit Impl(platform::Window& w) : window(w), native(static_cast<SDL_Window*>(w.native())),
        context(SDL_GL_CreateContext(native), SDL_GL_DestroyContext) {
        loadContext(native, context.get());
        program.link();
        glGetIntegerv(GL_MAX_TEXTURE_SIZE, &maxTexture);
        glUniform1i(program.uniform("image0"), 0);
        model = program.uniform("model");
        tint = program.uniform("tint");
        emission = program.uniform("emission");
        unlit = program.uniform("unlit");
        sdf = program.uniform("sdf");
        textured = program.uniform("textured");
        srgb = program.uniform("srgb");
        cutoff = program.uniform("cutoff");
        glDisable(GL_FRAMEBUFFER_SRGB);
        glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
        glDepthFunc(GL_LEQUAL);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        check(glStatus("GL setup"));
    }

    void destroy(std::uint64_t id) override { objects.erase(id); }

    Result<std::uint64_t> finishUpload(std::uint64_t id) {
        if (auto e = glStatus("GL upload")) {
            destroy(id);
            return *e;
        }
        return id;
    }

    Result<std::uint64_t> upload(const MeshData& mesh) override {
        if (!mesh.layout.empty())
            return Error{ErrorCode::Unsupported, "GL mesh", "custom vertex layouts unsupported"};
        if (mesh.topology != Topology::Triangles || !mesh.uvs1.empty())
            return Error{ErrorCode::Unsupported, "GL mesh", "lines, points and a second set of texture coordinates are unsupported"};
        if (mesh.normals.empty()) {
            auto copy = mesh;
            if (auto e = computeNormals(copy)) return *e;
            return upload(copy);
        }
        if (mesh.indices.size() > std::size_t(std::numeric_limits<GLsizei>::max()))
            return Error{ErrorCode::OutOfRange, "GL mesh", "too many indices"};
        std::vector<Vertex> vertices(mesh.positions.size());
        for (std::size_t i = 0; i < vertices.size(); ++i) {
            vertices[i] = {mesh.positions[i], mesh.normals[i], mesh.uvs.empty() ? Vec2{} : mesh.uvs[i],
                           mesh.colors.empty() ? Color{} : mesh.colors[i]};
        }
        const auto id = next++;
        auto& obj = objects[id];
        glGenVertexArrays(1, &obj.vao);
        glBindVertexArray(obj.vao);
        glGenBuffers(2, obj.buffers);
        glBindBuffer(GL_ARRAY_BUFFER, obj.buffers[0]);
        glBufferData(GL_ARRAY_BUFFER, GLsizeiptr(vertices.size() * sizeof(Vertex)), vertices.data(), GL_STATIC_DRAW);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, obj.buffers[1]);
        glBufferData(GL_ELEMENT_ARRAY_BUFFER, GLsizeiptr(mesh.indices.size() * sizeof(std::uint32_t)),
                     mesh.indices.data(), GL_STATIC_DRAW);
        auto attribute = [](GLuint index, GLint size, std::size_t offset) {
            glEnableVertexAttribArray(index);
            glVertexAttribPointer(index, size, GL_FLOAT, GL_FALSE, sizeof(Vertex), reinterpret_cast<const void*>(offset));
        };
        attribute(0, 3, offsetof(Vertex, position));
        attribute(1, 3, offsetof(Vertex, normal));
        attribute(2, 2, offsetof(Vertex, uv));
        attribute(3, 4, offsetof(Vertex, color));
        glBindVertexArray(0);
        return finishUpload(id);
    }

    Result<std::uint64_t> upload(const TextureData& t) override {
        if (t.width > unsigned(maxTexture) || t.height > unsigned(maxTexture))
            return Error{ErrorCode::GpuFeature, "GL texture", "exceeds GL_MAX_TEXTURE_SIZE"};
        const auto id = next++;
        auto& obj = objects[id];
        const bool red = t.format == PixelFormat::R8;
        obj.srgb = t.srgb && !red;
        glGenTextures(1, &obj.texture);
        glBindTexture(GL_TEXTURE_2D, obj.texture);
        // Row zero is sampled at v=0; presentation and labels both use top-origin UVs.
        glTexImage2D(GL_TEXTURE_2D, 0, red ? GL_R8 : GL_RGBA8, GLsizei(t.width), GLsizei(t.height),
                     0, red ? GL_RED : GL_RGBA, GL_UNSIGNED_BYTE, t.pixels.data());
        if (red) {
            const GLint gray[]{GL_RED, GL_RED, GL_RED, GL_ONE};
            glTexParameteriv(GL_TEXTURE_2D, GL_TEXTURE_SWIZZLE_RGBA, gray);
        }
        const auto filter = t.filter == Filter::Nearest ? GL_NEAREST : GL_LINEAR;
        const auto wrap = t.wrap == Wrap::Clamp ? GL_CLAMP_TO_EDGE : GL_REPEAT;
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filter);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, wrap);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, wrap);
        return finishUpload(id);
    }

    void lights(const Frame& frame) {
        glUniform1i(program.uniform("lightCount"), GLint(frame.lights.size()));
        float vectors[16]{}, colors[16]{}, spots[16]{};
        unsigned i = 0;
        for (const auto& source : frame.lights) {
            const auto& l = source.light;
            const auto v = l.kind == LightKind::Directional ? source.direction : source.position;
            const auto c = l.color * l.intensity;
            vectors[i] = v.x; vectors[i+1] = v.y; vectors[i+2] = v.z; vectors[i+3] = float(l.kind);
            colors[i] = c.x; colors[i+1] = c.y; colors[i+2] = c.z; colors[i+3] = l.range;
            spots[i] = source.direction.x; spots[i+1] = source.direction.y;
            spots[i+2] = source.direction.z; spots[i+3] = std::cos(l.outer);
            i += 4;
        }
        glUniform4fv(program.uniform("lightVector[0]"), 4, vectors);
        glUniform4fv(program.uniform("lightColor[0]"), 4, colors);
        glUniform4fv(program.uniform("lightSpot[0]"), 4, spots);
    }

    void camera(const ViewItem& view) {
        const auto& lens = view.lens;
        const auto& rect = lens.viewport;
        const auto w = int(window.pixelWidth()), h = int(window.pixelHeight());
        const int width = int(std::lround(rect[2]*w)), height = int(std::lround(rect[3]*h));
        const int x = int(std::lround(rect[0]*w)), y = h - int(std::lround(rect[1]*h)) - height;
        glViewport(x, y, width, height);
        glScissor(x, y, width, height);
        const float aspect = rect[2]*w / (rect[3]*h);
        const float n = lens.nearPlane, f = lens.farPlane;
        float p[16]{};
        if (lens.orthographic) {
            p[5] = 2/lens.height;
            p[10] = 2/(n-f);
            p[14] = (f+n)/(n-f);
            p[15] = 1;
        } else {
            p[5] = 1/std::tan(lens.fovY*.5f);
            p[10] = (f+n)/(n-f);
            p[11] = -1;
            p[14] = 2*f*n/(n-f);
        }
        p[0] = p[5]/aspect;
        glUniformMatrix4fv(program.uniform("projection"), 1, GL_FALSE, p);
        matrix(program.uniform("view"), *view.world.inverse());
    }

    void drawItem(const Frame& frame, const ViewItem& view, std::uint32_t index) {
        const auto& item = frame.items[index];
        if (!(item.layers & view.lens.layers)) return;
        const auto& m = frame.materials.at(item.materialIndex).second;
        const auto& mesh = objects.at(cache.object(item.mesh, item.meshVersion));
        const auto* tex = m.baseTexture ? &objects.at(cache.object(m.baseTexture)) : nullptr;
        glBindTexture(GL_TEXTURE_2D, tex ? tex->texture : 0);
        glUniform1i(textured, tex != nullptr);
        glUniform1i(srgb, tex && tex->srgb);
        glUniform1i(sdf, m.distanceField);
        glUniform1i(unlit, m.unlit);
        glUniform1f(cutoff, m.alpha == AlphaMode::Mask ? m.cutoff : -1.f);
        glUniform3f(emission, m.emissive.x, m.emissive.y, m.emissive.z);
        const auto& c = m.baseColor;
        glUniform4f(tint, c.r*item.tint.r, c.g*item.tint.g, c.b*item.tint.b, c.a*item.tint.a);
        matrix(model, item.world);
        m.doubleSided ? glDisable(GL_CULL_FACE) : glEnable(GL_CULL_FACE);
        glBindVertexArray(mesh.vao);
        glDrawElements(GL_TRIANGLES, GLsizei(item.count), GL_UNSIGNED_INT,
                       reinterpret_cast<const void*>(item.first * sizeof(std::uint32_t)));
    }

    void draw(const Frame& frame, const Resources& resources) {
        check(checkFrame(frame));
        if (!window.pixelWidth() || !window.pixelHeight()) throw std::runtime_error("GL drawable is empty");
        check(cache.prepare(frame));
        lights(frame);
        glClearColor(defaultClear.r, defaultClear.g, defaultClear.b, defaultClear.a);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glEnable(GL_SCISSOR_TEST);
        glEnable(GL_DEPTH_TEST);
        for (const auto& view : frame.views) {
            camera(view);
            glDepthMask(GL_TRUE);
            glDisable(GL_BLEND);
            glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
            for (std::uint32_t i = 0; i < frame.blendedBegin; ++i) drawItem(frame, view, i);
            glDepthMask(GL_FALSE);
            glEnable(GL_BLEND);
            if (needsBlendOrder(frame, view)) {
                for (auto entry : blendOrderForView(frame, view)) drawItem(frame, view, entry.index);
            } else {
                for (auto i = frame.blendedBegin; i < frame.canvasBegin; ++i) drawItem(frame, view, i);
            }
        }
        glDisable(GL_DEPTH_TEST);
        // Masked canvas sprites still blend partially transparent pixels, as does the HUD.
        if (frame.canvasBegin < frame.items.size()) {
            for (const auto& view : frame.views) {
                camera(view);
                for (auto i = frame.canvasBegin; i < frame.items.size(); ++i) drawItem(frame, view, i);
            }
        }
        glDisable(GL_SCISSOR_TEST);
        glDepthMask(GL_TRUE);
        glBindVertexArray(0);
        glBindTexture(GL_TEXTURE_2D, 0);
        // Synchronous candidate: do not retire a snapshot merely because it was submitted.
        glFinish();
        check(glStatus("GL frame"));
        cache.complete(frame.key.frame, resources);
    }
};

Renderer::Renderer(platform::Window& window) : impl_(std::make_unique<Impl>(window)) {}
Renderer::~Renderer() = default;
void Renderer::draw(const Frame& frame, const Resources& resources) { impl_->draw(frame, resources); }
void Renderer::present() { require(SDL_GL_SwapWindow(impl_->native), "SDL_GL_SwapWindow"); }
std::array<std::uint8_t, 4> Renderer::pixel(int x, int y) const {
    std::array<std::uint8_t, 4> value{};
    glReadPixels(x, int(impl_->window.pixelHeight()) - 1 - y, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, value.data());
    check(glStatus("GL readback"));
    return value;
}
}
