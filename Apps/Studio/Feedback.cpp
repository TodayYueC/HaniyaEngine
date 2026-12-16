#include "Feedback.hpp"
#include "Apps/Offscreen.hpp"

#include <algorithm>
#include <cstring>
#include <stdexcept>
#include <vector>

namespace haniya::studio {
namespace {

template<class CopyRow>
void readRows(const Target& target, CopyRow copyRow) {
    const Image image = LoadImageFromTexture(target.texture.texture);
    struct Release {
        Image image;
        ~Release() { UnloadImage(image); }
    } release{image};
    if (!IsImageValid(image) || image.width != width || image.height != height ||
        image.format != PIXELFORMAT_UNCOMPRESSED_R8G8B8A8)
        throw std::runtime_error("expected RGBA8 feedback readback");
    static_assert(sizeof(Color) == 4);
    const auto* data = static_cast<const Color*>(image.data);
    for (int y = 0; y < height; ++y)
        copyRow(y*width, data + (height-1-y)*width);
}

} // namespace

nlohmann::json exportFeedback(const Scene& scene, const Scene& world, const RenderAssets& assets,
                              const std::filesystem::path& sceneFile,
                              const std::filesystem::path& destination,
                              const nlohmann::json& request) {
    std::vector<std::uint8_t> rgba(width*height*4);
    std::vector<std::uint32_t> ids(width*height);
    Target target;
    const auto camera = viewCamera(world.camera);
    {
        Pass pass(target.texture);
        drawScene(world,assets,camera,width,height);
    }
    readRows(target,[&](int offset, const Color* row) {
        std::memcpy(rgba.data()+offset*4,row,width*4);
    });
    {
        // ID rendering uses binary alpha and an unlit shader, not game materials.
        RenderAssets masks(world,sceneFile,RenderAssets::Usage::IdMask);
        Pass pass(target.texture);
        drawObjectIds(world,masks,camera,width,height);
    }
    readRows(target,[&](int offset, const Color* row) {
        std::transform(row,row+width,ids.data()+offset,objectCode);
    });
    return exportFeedbackData(scene,world,sceneFile,destination,request,rgba,ids);
}

} // namespace haniya::studio
