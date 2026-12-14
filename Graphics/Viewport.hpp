#pragma once

#include "Engine/Scene.hpp"
#include "RenderAssets.hpp"
#include "raylib.h"

#include <string>
#include <string_view>

namespace haniya {

Camera3D viewCamera(const CameraRig& rig);

struct DrawStats {
    std::size_t submitted2D = 0, culled2D = 0;
    std::size_t submitted3D = 0, culled3D = 0;
    std::size_t modelDraws = 0, triangles3D = 0;
    std::size_t shadows = 0;
};

// Call inside BeginDrawing or BeginTextureMode, with the active target's dimensions.
DrawStats drawScene(const Scene& scene, const RenderAssets& assets, Camera3D camera, int width, int height,
                    std::string_view selected = {}, bool cull = true);

// Unlit scene-only pass. Black is background. Use a single-sampled RGBA8 target.
DrawStats drawObjectIds(const Scene& scene, const RenderAssets& assets, Camera3D camera, int width, int height,
                        bool cull = true);
Color objectColor(std::size_t index);
// 0 means background; all other codes are entity index + 1.
unsigned objectCode(Color color);

// Top-left viewport coordinates, before any display scaling. Empty means no hit.
std::string pick(const Scene& scene, const RenderAssets& assets, Camera3D camera, int width, int height, Vector2 pixel);

} // namespace haniya
