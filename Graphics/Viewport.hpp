#pragma once

#include "Engine/Scene.hpp"
#include "raylib.h"

#include <string>
#include <string_view>

namespace haniya {

Camera3D defaultCamera();

// Call inside BeginDrawing or BeginTextureMode, with the active target's dimensions.
void drawScene(const Scene& scene, Camera3D camera, int width, int height,
               std::string_view selected = {});

// Top-left viewport coordinates, before any display scaling. Empty means no hit.
std::string pick(const Scene& scene, Camera3D camera, int width, int height, Vector2 pixel);

} // namespace haniya
