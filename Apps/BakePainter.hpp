#pragma once
// Draws what content::BakeJob describes, for builds and for hosts that load a project without building it.
#include <haniya/content/Bake.hpp>
#include <haniya/gpu/Gpu.hpp>
#include <memory>
#include <string>

namespace haniya {
class BakePainter {
public:
    // With a device it draws there; otherwise it opens the adapter, an index or part of a name, for the first image.
    explicit BakePainter(gpu::Device* device = nullptr, std::string adapter = {});
    ~BakePainter();
    // `folder` holds the project's shaders. One image at a time, whichever thread asks. The painter must outlive what it returns.
    content::Painter painter(std::string folder);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}
