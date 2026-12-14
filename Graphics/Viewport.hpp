#pragma once

#include "Engine/Scene.hpp"
#include "RenderAssets.hpp"
#include "raylib.h"

#include <string>
#include <string_view>

namespace haniya {

Camera3D viewCamera(const CameraRig& rig);

// Call inside BeginDrawing or BeginTextureMode, with the active target's dimensions.
void drawScene(const Scene& scene, const RenderAssets& assets, Camera3D camera, int width, int height,
               std::string_view selected = {});

// Unlit scene-only pass. Black is background. Use a single-sampled RGBA8 target.
void drawObjectIds(const Scene& scene, const RenderAssets& assets, Camera3D camera, int width, int height);
Color objectColor(std::size_t index);
// 0 means background; all other codes are entity index + 1.
unsigned objectCode(Color color);

// Top-left viewport coordinates, before any display scaling. Empty means no hit.
std::string pick(const Scene& scene, const RenderAssets& assets, Camera3D camera, int width, int height, Vector2 pixel);

} // namespace haniya
