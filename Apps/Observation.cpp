#include "Observation.hpp"
#include "Offscreen.hpp"
#include <algorithm>
#include <cstdio>
#include <memory>

namespace haniya {
namespace {
using Json = nlohmann::json;

class Frame {
    Image image_{};
public:
    DrawStats stats{};
    Frame(const Simulation& sim, const RenderAssets& assets, bool ids) {
        Target target;
        {
            Pass pass(target.texture);
            if (ids) stats = drawObjectIds(sim.world(), assets, viewCamera(sim.world().camera), width, height);
            else drawGame(sim, assets);
        }
        read(target);
    }
    explicit Frame(const Target& target) { read(target); }
private:
    void read(const Target& target) {
        image_ = LoadImageFromTexture(target.texture.texture);
        if (!IsImageValid(image_)) throw std::runtime_error("GPU readback failed");
        if (image_.format != PIXELFORMAT_UNCOMPRESSED_R8G8B8A8) {
            UnloadImage(image_);
            throw std::runtime_error("expected RGBA8 render target");
        }
        ImageFlipVertical(&image_);
    }
public:
    Frame(const Frame&) = delete;
    ~Frame() { UnloadImage(image_); }
    unsigned code(int x, int y) const {
        return objectCode(static_cast<const Color*>(image_.data)[y * width + x]);
    }
    void save(const char* path) const {
        if (std::filesystem::path(path).extension() != ".png")
            throw std::invalid_argument("choose a new .png output path");
        int size = 0;
        std::unique_ptr<unsigned char, decltype(&MemFree)> png(
            ExportImageToMemory(image_, ".png", &size), MemFree);
        if (!png || size <= 0) throw std::runtime_error("PNG encoding failed");
#ifdef _WIN32
        std::FILE* file = nullptr;
        fopen_s(&file, path, "wbx");
#else
        auto* file = std::fopen(path, "wbx");
#endif
        if (!file) throw std::runtime_error("cannot create PNG; choose a new writable path");
        const bool written = std::fwrite(png.get(), size, 1, file) == 1;
        if (std::fclose(file) != 0 || !written) throw std::runtime_error("PNG write failed");
    }
};

struct Coverage {
    int pixels = 0;
    int left = width, top = height, right = -1, bottom = -1;
    int sampleX = 0, sampleY = 0;
    int longest = 0;
    void add(int start, int end, int y) {
        pixels += end - start;
        left = std::min(left, start);
        right = std::max(right, end - 1);
        top = std::min(top, y);
        bottom = y;
        // Midpoint of a visible run is always on the object, unlike a bounding-box center.
        if (end - start > longest) {
            longest = end - start;
            sampleX = (start + end) / 2;
            sampleY = y;
        }
    }
};
}

void saveTarget(const Target& target, const char* path) {
    Frame(target).save(path);
}

void capture(const Simulation& sim, const RenderAssets& assets, const char* path) {
    Frame(sim, assets, false).save(path);
}

std::string pixelId(const Simulation& sim, const RenderAssets& assets, int x, int y) {
    if (x < 0 || x >= width || y < 0 || y >= height)
        throw std::out_of_range("pixel outside viewport");
    const unsigned code = Frame(sim, assets, true).code(x, y);
    return code ? sim.world().entities.at(code - 1).id : std::string{};
}

std::vector<std::size_t> visiblePixels(const Simulation& sim, const RenderAssets& assets) {
    Frame frame(sim,assets,true);
    std::vector<std::size_t> pixels(sim.world().entities.size());
    for (int y=0;y<height;++y) for (int x=0;x<width;++x) {
        const auto code = frame.code(x,y);
        if (code) ++pixels.at(code-1);
    }
    return pixels;
}

Json observe(const Simulation& sim, const RenderAssets& assets, const char* maskPath) {
    Frame frame(sim, assets, true);
    const auto& entities = sim.world().entities;
    std::vector<Coverage> stats(entities.size() + 1);
    for (int y = 0; y < height; ++y) {
        int x = 0;
        while (x < width) {
            const int start = x;
            const unsigned code = frame.code(x++, y);
            if (code >= stats.size()) throw std::runtime_error("invalid object ID readback");
            while (x < width && frame.code(x, y) == code) ++x;
            stats[code].add(start, x, y);
        }
    }
    Json objects = Json::array();
    for (std::size_t i = 0; i < entities.size(); ++i) {
        const auto& s = stats[i+1];
        const auto c = objectColor(i);
        Json item = {{"id",entities[i].id}, {"rgb",{c.r,c.g,c.b}}, {"pixels",s.pixels},
                     {"bounds",nullptr}, {"sample",nullptr}, {"position",entities[i].position}};
        if (s.pixels) {
            item["bounds"] = {s.left,s.top,s.right-s.left+1,s.bottom-s.top+1};
            item["sample"] = {s.sampleX,s.sampleY};
        }
        objects.push_back(std::move(item));
    }
    Json report = {{"viewport",{width,height}}, {"revision",sim.world().revision},
                   {"ticks",sim.ticks()}, {"camera",cameraJson(sim.world().camera)}, {"backgroundPixels",stats[0].pixels},
                   {"objects",std::move(objects)}, {"layer","scene"}, {"render",drawStats(frame.stats)},
                   {"poses",spritePoses(sim.world())}, {"metrics",sim.metrics()}};
    if (maskPath) {
        frame.save(maskPath);
        report["mask"] = maskPath;
    }
    return report;
}
}
