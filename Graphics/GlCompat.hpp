#pragma once

#include <haniya/platform/Window.hpp>
#include <haniya/render/Frame.hpp>
#include <string_view>

namespace haniya::glcompat {
// Player-only standard GLSL 330 path. No shader substitution, Slang translation,
// custom effects, PBR, shadows or editor picking. Call before preparing uploads.
inline constexpr std::string_view capabilities =
    "Desktop OpenGL 3.3 core, RGB8, double buffer, depth >= 24; standard lit (4 lights), "
    "unlit, RGBA8/R8, SDF, opaque/mask/blend, canvas, perspective/orthographic. "
    "No custom shaders (including Slang), PBR, normal maps, shadows or effects.";
render::Status checkFrame(const render::Frame&);

// After platform::initialize(), before creating a WindowSurface::OpenGL window.
void requestContext();

// Owns the current context and its DeviceCache. One window, one render thread;
// the window must outlive the renderer. Errors are fatal to the player session.
class Renderer {
public:
    explicit Renderer(platform::Window&);
    ~Renderer();
    void draw(const render::Frame&, const render::Resources&);
    void present();
    // Before present, drawable pixels with a top-left origin.
    std::array<std::uint8_t, 4> pixel(int x, int y) const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}
