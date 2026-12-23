#pragma once
// Pure CPU math behind the renderer's views, cascades and instance records.
#include "RendererInternal.hpp"

namespace haniya::renderer::detail {
render::Vec3 normalized(render::Vec3 v);  // (0, 0, -1) for a zero vector
CascadeGpu fitCascade(const render::ViewItem& view, float aspect, float near, float far, render::Vec3 forward,
                      const render::Bounds* casters, std::uint32_t size);
Rect pixels(const render::Lens& lens, std::uint32_t w, std::uint32_t h);
void invert(const float in[4][4], double out[4][4]);  // of a matrix that has an inverse, as every camera's
void viewRows(const render::ViewItem& view, float aspect, float out[4][4]);
Instance instanceOf(const render::DrawItem& item);
void planesOf(const float m[4][4], float out[6][4]);
}  // namespace haniya::renderer::detail
