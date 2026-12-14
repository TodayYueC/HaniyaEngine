#include "Feedback.hpp"
#include "Apps/Offscreen.hpp"

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <memory>
#include <random>
#include <system_error>
#ifdef __linux__
#include <fcntl.h>
#include <linux/fs.h>
#include <sys/syscall.h>
#include <unistd.h>
#endif

namespace haniya::studio {
namespace {
namespace fs = std::filesystem;
using Json = nlohmann::json;

std::string utf8(const fs::path& path) {
    const auto bytes = path.u8string();
    return {reinterpret_cast<const char*>(bytes.data()), bytes.size()};
}

class Package {
    fs::path final_;
public:
    fs::path dir;
    explicit Package(fs::path path) : final_(std::move(path)) {
        if (final_.empty()) throw std::invalid_argument("missing feedback destination");
        if (!final_.has_filename()) final_ = final_.parent_path();
        if (fs::exists(fs::symlink_status(final_)))
            throw std::invalid_argument("feedback destination already exists");
        const auto parent = final_.parent_path();
        if (!parent.empty()) fs::create_directories(parent);
        std::random_device random;
        for (int i = 0; i < 16; ++i) {
            dir = parent / (".feedback-" + std::to_string(random()) + ".tmp");
            if (dir != final_ && fs::create_directory(dir)) return;
        }
        throw std::runtime_error("cannot create feedback staging directory");
    }
    Package(const Package&) = delete;
    ~Package() {
        std::error_code ignored;
        if (!dir.empty()) fs::remove_all(dir, ignored);
    }
    void publish() {
        // A second writer can win after the existence check. POSIX rename
        // alone could replace an empty directory created by that writer.
#ifdef _WIN32
        const auto result = _wrename(dir.c_str(), final_.c_str());
#elif defined(__linux__) && defined(SYS_renameat2)
        const auto result = syscall(SYS_renameat2, AT_FDCWD, dir.c_str(),
                                    AT_FDCWD, final_.c_str(), RENAME_NOREPLACE);
#elif defined(__APPLE__)
        const auto result = renamex_np(dir.c_str(), final_.c_str(), RENAME_EXCL);
#else
        const int result = -1;
        errno = ENOTSUP;
#endif
        if (result != 0) {
            const std::error_code error(errno, std::generic_category());
            throw fs::filesystem_error("cannot publish feedback", dir, final_, error);
        }
        dir.clear();
    }
};

void write(const fs::path& path, const char* data, std::streamsize size) {
    std::ofstream out;
    out.exceptions(std::ios::failbit | std::ios::badbit);
    out.open(path, std::ios::binary);
    out.write(data, size);
    out.close();
}

void document(const fs::path& path, const Json& value) {
    const auto text = value.dump(2) + '\n';
    write(path, text.data(), static_cast<std::streamsize>(text.size()));
}

struct Frame {
    int w, h;
    std::vector<Color> pixels;
    explicit Frame(int columns = width, int rows = height) : w(columns), h(rows), pixels(w*h, BLACK) {}

    void read(const Target& target) {
        const Image image = LoadImageFromTexture(target.texture.texture);
        struct Release {
            Image image;
            ~Release() { UnloadImage(image); }
        } release{image};
        if (!IsImageValid(image) || image.width != w || image.height != h ||
            image.format != PIXELFORMAT_UNCOMPRESSED_R8G8B8A8)
            throw std::runtime_error("expected RGBA8 feedback readback");
        const auto* data = static_cast<const Color*>(image.data);
        for (int y = 0; y < h; ++y)
            std::copy_n(data + (h-1-y)*w, w, pixels.data() + y*w);
    }
    void save(const fs::path& path) {
        Image image{pixels.data(), w, h, 1, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8};
        int size = 0;
        std::unique_ptr<unsigned char, decltype(&MemFree)> png(
            ExportImageToMemory(image, ".png", &size), MemFree);
        if (!png || size <= 0) throw std::runtime_error("feedback PNG encoding failed");
        write(path, reinterpret_cast<const char*>(png.get()), size);
    }
};

struct Bounds {
    int left = width, top = height, right = 0, bottom = 0;
    void add(int x, int y, int endX, int endY) {
        left = std::min(left,x);
        top = std::min(top,y);
        right = std::max(right,endX);
        bottom = std::max(bottom,endY);
    }
    Json json() const { return {left,top,right-left,bottom-top}; }
};

Bounds rasterize(const Json& polygon, Frame& mask) {
    if (!polygon.is_array() || (!polygon.empty() && polygon.size() < 3) || polygon.size() > 1024)
        throw std::invalid_argument("expected an empty polygon or 3..1024 points");
    if (polygon.empty()) {
        std::fill(mask.pixels.begin(),mask.pixels.end(),WHITE);
        return {0,0,width,height};
    }
    struct Point { double x, y; };
    std::vector<Point> points;
    Bounds box;
    for (const auto& p : polygon) {
        if (!p.is_array() || p.size() != 2 || !p[0].is_number() || !p[1].is_number())
            throw std::invalid_argument("expected polygon point [x,y]");
        const double x = p[0].get<double>(), y = p[1].get<double>();
        if (!(x >= 0 && x <= width && y >= 0 && y <= height))
            throw std::invalid_argument("polygon outside viewport");
        points.push_back({x,y});
        box.add(int(std::floor(x)),int(std::floor(y)),int(std::ceil(x)),int(std::ceil(y)));
    }

    // Intersect pixel centers with half-open edges so shared vertices count once.
    std::vector<double> cuts;
    cuts.reserve(points.size());
    bool filled = false;
    for (int y = box.top; y < box.bottom; ++y) {
        cuts.clear();
        const double scan = y + 0.5;
        auto previous = points.back();
        for (auto point : points) {
            auto a = previous, b = point;
            previous = point;
            if (a.y > b.y) std::swap(a,b);
            if (a.y <= scan && scan < b.y)
                cuts.push_back(a.x + (b.x-a.x)*(scan-a.y)/(b.y-a.y));
        }
        std::sort(cuts.begin(),cuts.end());
        for (std::size_t i = 1; i < cuts.size(); i += 2) {
            const int start = int(std::ceil(cuts[i-1]-0.5));
            const int end = int(std::ceil(cuts[i]-0.5));
            if (start == end) continue;
            std::fill(mask.pixels.begin()+y*width+start, mask.pixels.begin()+y*width+end, WHITE);
            filled = true;
        }
    }
    if (!filled) throw std::invalid_argument("polygon covers no pixels");
    return box;
}

void saveViews(Frame& view, const Frame& mask, const Bounds& box, const fs::path& dir) {
    view.save(dir/"view.png");
    Frame crop(box.right-box.left,box.bottom-box.top);
    for (int y = 0; y < crop.h; ++y)
        std::copy_n(view.pixels.data()+(y+box.top)*width+box.left,crop.w,crop.pixels.data()+y*crop.w);
    crop.save(dir/"crop.png");

    // Stroke inside the mask, including edges coincident with the viewport.
    const auto inside = [&](int x, int y) {
        return x >= 0 && x < width && y >= 0 && y < height && mask.pixels[y*width+x].r;
    };
    for (int y = box.top; y < box.bottom; ++y) for (int x = box.left; x < box.right; ++x) {
        if (!inside(x,y)) continue;
        for (int d = 1; d <= 3; ++d) {
            if (!inside(x-d,y) || !inside(x+d,y) || !inside(x,y-d) || !inside(x,y+d)) {
                view.pixels[y*width+x] = d == 3 ? BLACK : Color{255,76,32,255};
                break;
            }
        }
    }
    view.save(dir/"annotated.png");
}

Json visibleObjects(const Scene& world, const Json& before, const Frame& ids, const Frame& mask) {
    struct Coverage {
        int pixels = 0, total = 0;
        Bounds bounds, overlap;
    };
    std::vector<Coverage> stats(world.entities.size());
    for (int y = 0; y < height; ++y) for (int x = 0; x < width; ++x) {
        const int index = y*width+x;
        const auto code = objectCode(ids.pixels[index]);
        if (!code) continue;
        auto& s = stats.at(code-1);
        ++s.total;
        s.bounds.add(x,y,x+1,y+1);
        if (mask.pixels[index].r) {
            ++s.pixels;
            s.overlap.add(x,y,x+1,y+1);
        }
    }
    Json objects = Json::array();
    const auto& local = before.at("entities");
    for (std::size_t i = 0; i < stats.size(); ++i) {
        const auto& s = stats[i];
        if (!s.pixels) continue;
        const auto& e = world.entities[i];
        if (local.at(i).at("id") != e.id) throw std::invalid_argument("scene/world entity mismatch");
        const auto c = objectColor(i);
        objects.push_back({{"id",e.id},{"pixels",s.pixels},{"totalPixels",s.total},
                           {"rgb",{c.r,c.g,c.b}},{"bounds",s.bounds.json()},
                           {"overlapBounds",s.overlap.json()},{"worldPosition",e.position},{"worldRotation",e.rotation},
                           {"worldVelocity",e.velocity},{"renderColor",e.color},{"entity",local.at(i)}});
    }
    std::stable_sort(objects.begin(),objects.end(),[](const Json& a, const Json& b) {
        return a.at("pixels") > b.at("pixels");
    });
    return objects;
}
} // namespace

Json exportFeedback(const Scene& scene, const Scene& world, const RenderAssets& assets,
                    const fs::path& sceneFile, const fs::path& destination, const Json& request) {
    const auto text = request.at("text").get<std::string>();
    if (text.empty() || text.size()>16384 || text.find_first_not_of(" \t\r\n")==std::string::npos)
        throw std::invalid_argument("feedback needs a nonempty request of at most 16384 bytes");
    const auto selected = request.value("selected",std::string{});
    const bool unsaved = request.value("unsaved",false);
    const auto polygon = request.value("polygon",Json::array());
    Frame mask;
    const auto box = rasterize(polygon,mask);
    const auto before = serialize(scene);
    Package package(destination);
    const auto& dir = package.dir;
    document(dir/"before.scene.json",before);
    mask.save(dir/"mask.png");

    Target target;
    const auto camera = viewCamera(world.camera);
    Frame frame;
    {
        Pass pass(target.texture);
        drawScene(world,assets,camera,width,height);
    }
    frame.read(target);
    saveViews(frame,mask,box,dir);
    {
        // ID rendering uses binary alpha and an unlit shader, not game materials.
        RenderAssets masks(world,sceneFile,RenderAssets::Usage::IdMask);
        Pass pass(target.texture);
        drawObjectIds(world,masks,camera,width,height);
    }
    frame.read(target);
    frame.save(dir/"objects.png");
    auto objects = visibleObjects(world,before,frame,mask);
    auto id = objects.empty() ? selected : objects.front().at("id").get<std::string>();
    for (const auto& object : objects) if (object.at("id")==selected) id = selected;
    const Json example = {{"revision",scene.revision},{"actions",Json::array({
        {{"op","select"},{"id",id.empty() ? "<entity id>" : id}},
        {{"op","set"},{"changes",{{"color","#FFBE86"}}}}
    })}};
    Json report = {
        {"version",1},{"text",text},{"scene",utf8(sceneFile.filename())},{"scenePath",utf8(fs::absolute(sceneFile))},
        {"images",{{"full","view.png"},{"marked","annotated.png"},{"crop","crop.png"},
                   {"selection","mask.png"},{"ids","objects.png"}}},
        {"coordinates","Top-left pixels. bounds=[left,top,width,height]. pixels counts visible pixels inside the selection. RGB IDs are per frame."},
        {"revision",scene.revision},{"polygon",polygon},{"bounds",box.json()},{"selected",selected},
        {"unsaved",unsaved},{"viewport",{width,height}},{"camera",cameraJson(world.camera)},
        {"context",request.value("context",Json{{"mode","edit"},{"tick",0}})},
        {"objects",std::move(objects)},
        {"reply",{{"file","proposal.json"},{"example",example},
                  {"instructions","Write only proposal.json in this directory. Do not edit the scene. "
                                  "Use the supplied revision, select an entity by id, then set changed "
                                  "local fields from before.scene.json."}}}
    };
    document(dir/"request.json",report);
    package.publish();
    return report;
}

} // namespace haniya::studio
