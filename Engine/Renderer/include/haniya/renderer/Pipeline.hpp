#pragma once
// The renderer takes the descriptions of haniya_render as they are.
#include <haniya/render/Pipeline.hpp>

namespace haniya::renderer {
using render::PassSlot;
using render::BufferAccess;
using render::StorageAccess;
using render::PassKind;
using render::RenderTargetDesc;
using render::PassTexture;
using render::PassStorageTexture;
using render::PassBuffer;
using render::PassDraw;
using render::PassCamera;
using render::RenderPassDesc;
using render::RenderPipelineDesc;
using render::ToneMap;
using render::SkyMode;
using render::BloomSettings;
using render::FogSettings;
using render::SkySettings;
using render::IblSettings;
using render::LutSettings;
using render::Atmosphere;
}
