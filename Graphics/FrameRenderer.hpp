#pragma once
// raylib (OpenGL 3.3) backend for render frames: device objects, the standard lit shader, custom
// material shaders, post effects, the 2D canvas pass and the pick ID pass. All raylib types stay
// in this file pair; callers use haniya::render descriptions only.
#include <haniya/render/Device.hpp>
#include <array>
#include <map>
#include <string>
#include <vector>

struct Mesh;
struct Texture;
struct RenderTexture;

namespace haniya::gfx {
using render::Error;
using render::ErrorCode;
using render::Status;
template<class T> using Result = render::Result<T>;

class RaylibDevice final : public render::Device {
public:
    RaylibDevice();
    ~RaylibDevice() override;
    Result<std::uint64_t> upload(const render::MeshData& mesh) override;
    Result<std::uint64_t> upload(const render::TextureData& texture) override;
    void destroy(std::uint64_t object) override;
    // One raylib mesh per submesh range, found by the range's first index.
    const ::Mesh* mesh(std::uint64_t object, std::uint32_t first) const;
    const ::Texture* texture(std::uint64_t object) const;
    bool srgb(std::uint64_t texture) const;  // Decoded to linear before shading.
    std::size_t live() const;

private:
    ::Mesh uploadPart(const render::MeshData& part);
    struct Impl;
    Impl* impl_;
};

// A custom material shader: GLSL that defines `vec4 shade(Surface s)`. Up to four named
// parameters map onto materialParams.xyzw and become macros of the same name.
struct ShaderSource {
    std::string name, code;
    std::vector<std::string> params;
};

// A post effect: GLSL that defines `vec4 effect(vec2 uv)` and may sample `source`.
struct EffectSource {
    std::string name, code;
};

// Compiled programs by name. A failed compile reports the user's line and keeps the last good
// program of that name, so a typo never blanks the picture.
class Shaders {
public:
    Shaders();
    ~Shaders();
    Shaders(const Shaders&) = delete;
    Shaders& operator=(const Shaders&) = delete;
    Status compile(const ShaderSource& source);
    Status compile(const EffectSource& source);
    bool has(std::string_view name) const;
    std::size_t compilations() const;

private:
    friend class Renderer;
    struct Impl;
    Impl* impl_;
};

struct Options {
    bool threeD = true, canvas = true;
    std::vector<std::string> effects;  // Post effects in order; applied to 3D before the canvas.
    render::Color clear = render::defaultClear;
    render::Vec3 ambient{.25f, .25f, .28f};
    // The caller owns the GL clip convention and matching top-down target.
    bool upperLeftZeroToOne = false;
};

struct Stats {
    std::size_t drawCalls{}, instances{};
    // Material shaders drawn with the standard program and effects left out, because they are not
    // compiled. The picture stays complete; callers show these names.
    std::vector<std::string> fallbacks;
};

class Renderer {
public:
    Renderer(RaylibDevice& device, render::DeviceCache& cache, Shaders& shaders);
    ~Renderer();
    Renderer(const Renderer&) = delete;
    Renderer& operator=(const Renderer&) = delete;
    // Color image of the frame. The frame must have been prepared in the cache.
    Result<Stats> draw(const render::Frame& frame, ::RenderTexture& target, const Options& options = {});
    // Pick ids as 24-bit colors, nearest pickable surface per pixel, canvas on top; 0 is empty.
    Result<Stats> drawIds(const render::Frame& frame, ::RenderTexture& target, const Options& options = {});
    static std::uint32_t decode(unsigned char r, unsigned char g, unsigned char b);

private:
    struct Impl;
    Impl* impl_;
};

// Reads one pixel of a render texture, x and y from the top-left.
std::array<unsigned char, 4> readPixel(const ::RenderTexture& target, int x, int y);
}
