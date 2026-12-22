#pragma once
#include <haniya/renderer/Renderer.hpp>

namespace haniya {
// Draws one shader pass over a texture and waits for its pixels, laid out as `shape` describes.
// Textures and buffers of the pass come from `resources`. Meant for textures that are made once.
render::Result<std::vector<std::uint8_t>> bakeTexture(gpu::Device& device, renderer::Materials& materials,
                                                      const render::Resources& resources, const render::TextureData& shape,
                                                      renderer::RenderPassDesc pass);
}
