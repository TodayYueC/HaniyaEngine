#pragma once
#include "Window.hpp"

namespace haniya {
struct Target {
    RenderTexture2D texture;
    explicit Target(int w = width, int h = height) : texture(LoadRenderTexture(w,h)) {
        if (!IsRenderTextureValid(texture)) throw std::runtime_error("render target unavailable");
    }
    ~Target() { UnloadRenderTexture(texture); }
    Target(const Target&) = delete;
};

struct Pass {
    explicit Pass(RenderTexture2D texture) { BeginTextureMode(texture); }
    ~Pass() { EndTextureMode(); }
    Pass(const Pass&) = delete;
};
}
