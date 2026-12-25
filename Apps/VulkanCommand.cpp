#include "Command.hpp"
#include "ModuleCommand.hpp"
#include "V2Command.hpp"
#include "PixelCoverage.hpp"
#include "Png.hpp"
#include "VulkanObservation.hpp"
#include "Compatibility/V1/Presentation.hpp"
#include "Engine/Formats.hpp"
#ifdef HANIYA_VULKAN_EDITOR
#include "Engine/AssetPath.hpp"
#include "Engine/Document.hpp"
#include "Studio/FeedbackData.hpp"
#include "Studio/Inbox.hpp"
#include "Studio/VulkanEditor.hpp"
#endif
#include <haniya/base/Paths.hpp>
#include <haniya/renderer/Baked.hpp>
#include <haniya/runtime/UserFiles.hpp>
#include <stb_image_write.h>

#include <chrono>
#include <cstdio>
#include <cstring>
#include <unordered_map>

namespace {
using namespace haniya;
using Json = nlohmann::json;

template<class T> T get(base::Result<T> result) {
    if (auto* e = std::get_if<base::Error>(&result)) throw std::runtime_error(e->path + ": " + e->message);
    return std::get<T>(std::move(result));
}

}

void haniya::writePng(const std::vector<std::uint8_t>& image, const std::filesystem::path& path, int columns, int rows, bool overwrite) {
    if (columns <= 0 || rows <= 0 || image.size() != std::size_t(columns) * rows * 4)
        throw std::invalid_argument("invalid RGBA image");
    if (path.extension() != ".png") throw std::invalid_argument("choose a new .png output path");
    if (overwrite) {
        std::vector<std::uint8_t> bytes;
        const bool made = stbi_write_png_to_func([](void* context, void* data, int n) {
            const auto* from = static_cast<const std::uint8_t*>(data);
            static_cast<std::vector<std::uint8_t>*>(context)->insert(static_cast<std::vector<std::uint8_t>*>(context)->end(), from, from + n);
        }, &bytes, columns, rows, 4, image.data(), columns * 4);
        if (!made) throw std::runtime_error("PNG write failed");
        const auto whole = std::filesystem::absolute(path);
        if (std::error_code ec; !std::filesystem::is_directory(whole.parent_path(), ec)) throw std::runtime_error("cannot create " + base::pathText(path));
        if (const auto failed = runtime::replaceFile(whole, bytes)) throw std::runtime_error("cannot write " + base::pathText(path) + ": " + failed->message);
        return;
    }
    std::FILE* stream = nullptr;
#ifdef _WIN32
    _wfopen_s(&stream, path.c_str(), L"wbx");
#else
    stream = std::fopen(path.c_str(), "wbx");
#endif
    if (!stream) {
        std::error_code ec;
        throw std::runtime_error(std::filesystem::exists(path, ec) ? "the picture " + base::pathText(path) + " is there already; choose another path, or give the operation capture \"overwrite\": true" : "cannot create " + base::pathText(path));
    }
    const auto result = stbi_write_png_to_func([](void* context, void* data, int n) {
        std::fwrite(data, 1, n, static_cast<std::FILE*>(context));
    }, stream, columns, rows, 4, image.data(), columns * 4);
    const bool failed = !result || std::ferror(stream);
    if (std::fclose(stream) || failed) {
        std::filesystem::remove(path);
        throw std::runtime_error("PNG write failed");
    }
}

namespace {
struct Host {
    std::unique_ptr<gpu::Instance> instance = get(gpu::Instance::create({}));
    std::unique_ptr<gpu::Device> device = get(instance->createDevice());
    std::unique_ptr<renderer::Materials> materials = get(renderer::bakedMaterials());
    v1::Presentation scene;
    VulkanObservation service{*device, *materials, scene.resources(), width, height};
    std::uint64_t number{};
    Host(const Simulation& sim, const char* path) : scene(sim.world(), path) {}
    ObservedFrame draw(const Simulation& sim, bool culling = true, std::vector<double>* timings = nullptr) {
        auto snapshot = scene.frame(sim, ++number);
        const auto start = std::chrono::steady_clock::now();
        if (auto e = service.enqueue(snapshot, culling)) throw std::runtime_error(e->path + ": " + e->message);
        if (timings) timings->push_back(std::chrono::duration<double,std::micro>(std::chrono::steady_clock::now()-start).count());
        return get(service.read(snapshot->key));
    }
};

// Encode source entity indices, not transient draw order, in the public mask.
std::vector<unsigned> sources(const Host& host, const Simulation& sim, const ObservedFrame& image) {
    const auto& entities = sim.world().entities;
    std::unordered_map<std::string, unsigned> index;
    for (unsigned i = 0; i < entities.size(); ++i) index.emplace(entities[i].id, i + 1);
    std::vector<unsigned> codes(image.frame->items.size() + 1);
    for (const auto& item : image.frame->items)
        if (item.pick) codes.at(item.pick) = index.at(host.scene.entityId(item.entity));
    return codes;
}

Json source(const ObservedFrame& image, std::size_t pixel) {
    const auto* item = image.frame->item(image.ids.at(pixel));
    if (!item) return nullptr;
    return {{"pick",item->pick}, {"depth",image.depth.at(pixel)}, {"mesh",image.frame->meshes.at(item->meshIndex).second},
            {"version",item->meshVersion}, {"material",image.frame->materialNames.at(item->materialIndex)},
            {"slot",item->slot}, {"first",item->first}, {"count",item->count},
            {"entitySlot",item->entity.slot}, {"generation",item->entity.generation}};
}

#ifdef HANIYA_VULKAN_EDITOR
Json editorCommand(int argc, char** argv) {
    if (std::string_view(argv[1]) != "feedback") return studio::vulkanEditor(argc,argv);
    if (argc != 4 && argc != 5) throw std::invalid_argument("feedback scene note.json [directory]");
    const std::filesystem::path path = argv[2];
    auto request = readDocument(argv[3]);
    request["unsaved"] = false;
    request.erase("context");
    const auto initial = load(path);
    Simulation sim(initial);
    if (request.contains("replay")) {
        const auto replay = request.at("replay").get<std::string>();
        const auto tape = InputTape::load(initial,resolveAsset(std::filesystem::canonical(path).parent_path(),replay));
        const auto tick = request.value("tick",Json(tape.size()));
        if (!tick.is_number_integer() || tick < 0 || tick > tape.size())
            throw std::invalid_argument("feedback tick outside replay");
        tape.play(sim,tick.get<std::size_t>());
        request["context"] = {{"mode","demo"},{"tick",tick},{"replay",replay},
                              {"metrics",sim.metrics()},{"poses",spritePoses(sim.world())}};
    } else if (request.contains("tick")) throw std::invalid_argument("feedback tick requires replay");
    Host host(sim,argv[2]);
    auto image = host.draw(sim);
    const auto codes = sources(host,sim,image);
    for (auto& id : image.ids) id = codes.at(id);
    const auto destination = argc == 5 ? std::filesystem::absolute(argv[4]) : studio::Inbox(path).newTask();
    auto result = studio::exportFeedbackData(initial,sim.world(),path,destination,request,image.rgba,image.ids);
    const auto file = (destination/"request.json").generic_u8string();
    result["requestFile"] = std::string(file.begin(),file.end());
    return result;
}
#else
constexpr auto editorCommand = nullptr;
#endif

Json renderCommand(int argc, char** argv, const Simulation& sim) {
    const std::string_view cmd = argv[1];
    if ((cmd == "capture" && argc != 4 && argc != 5) || (cmd == "pick" && argc != 5 && argc != 6) ||
        (cmd == "observe" && argc > 5) || (cmd == "profile" && argc != 4 && argc != 5))
        throw std::invalid_argument("wrong argument count");
    Host host(sim, argv[2]);
    const int frames = cmd == "profile" ? commandInteger(argv[3], 1001) : 1;
    if (!frames) throw std::invalid_argument("profile expects 1..1000 frames");
    std::vector<double> times;
    ObservedFrame image;
    for (int i = 0; i < frames; ++i) image = host.draw(sim,true,&times);
    const auto& key = image.frame->key;
    Json result{{"ticks",key.tick}, {"revision",sim.world().revision}, {"viewport",{width,height}},
                {"frameKey",{{"world",key.world},{"frame",key.frame},{"tick",key.tick}}},
                {"render",{{"backend","vulkan"},{"device",host.device->adapter().name},{"draws",image.stats.drawCalls},
                           {"instances",image.stats.instances},{"fallbacks",image.stats.fallbacks}}}};
    if (cmd == "profile") {
        std::vector<double> baselineTimes;
        ObservedFrame baseline;
        for (int i = 0; i < frames; ++i) baseline = host.draw(sim,false,&baselineTimes);
        auto report = [&](const ObservedFrame& sample, std::vector<double>& measures) {
            std::sort(measures.begin(), measures.end());
            unsigned models = 0;
            for (auto i : sample.stats.batchItems) {
                const auto& item = sample.frame->items.at(i);
                if (!modelFormat(sample.frame->meshes.at(item.meshIndex).second).empty()) ++models;
            }
            return Json{{"render",{{"modelDraws",models},{"draws",sample.stats.drawCalls}}},
                        {"cpuSubmitUs",{{"p50",measures[measures.size()/2]},{"p95",measures[measures.size()*95/100]}}}};
        };
        unsigned differentColor = 0, differentIds = 0;
        for (std::size_t i = 0; i < image.ids.size(); ++i) {
            differentIds += image.ids[i] != baseline.ids[i];
            differentColor += std::memcmp(image.rgba.data()+4*i,baseline.rgba.data()+4*i,4) != 0;
        }
        result["frames"] = frames;
        result["culled"] = report(image,times);
        result["baseline"] = report(baseline,baselineTimes);
        result["differentColorPixels"] = differentColor;
        result["differentIdPixels"] = differentIds;
        return result;
    }
    if (cmd == "capture") {
        writePng(image.rgba, argv[3],width,height);
        result["image"] = argv[3];
        result["game"] = gameState(sim);
    } else if (cmd == "pick") {
        const auto offset = commandInteger(argv[4],height) * width + commandInteger(argv[3],width);
        auto* item = image.frame->item(image.ids.at(offset));
        result["id"] = item ? Json(host.scene.entityId(item->entity)) : Json(nullptr);
        result["source"] = source(image,offset);
        return result;
    } else {
        const auto& entities = sim.world().entities;
        const auto codes = sources(host,sim,image);
        std::vector<PixelCoverage> coverage(entities.size() + 1);
        for (int y = 0; y < height; ++y) {
            for (int x = 0; x < width;) {
                const int first = x;
                auto code = codes.at(image.ids[y * width + x++]);
                while (x < width && codes.at(image.ids[y * width + x]) == code) ++x;
                coverage.at(code).add(first,x,y);
            }
        }
        auto rgb = [](unsigned code) {
            const auto c = code * 0x9e3779u;
            return std::array<std::uint8_t,3>{std::uint8_t(c >> 16),std::uint8_t(c >> 8),std::uint8_t(c)};
        };
        result["objects"] = Json::array();
        for (unsigned i = 0; i < entities.size(); ++i) {
            const auto& c = coverage[i+1];
            Json member{{"id",entities[i].id},{"position",entities[i].position},{"rgb",rgb(i+1)},
                        {"pixels",c.pixels},{"sample",nullptr},{"bounds",nullptr},{"source",nullptr}};
            if (c.pixels) {
                member["sample"] = {c.sampleX,c.sampleY};
                member["bounds"] = {c.left,c.top,c.right-c.left+1,c.bottom-c.top+1};
                member["source"] = source(image,c.sampleY*width+c.sampleX);
            }
            result["objects"].push_back(std::move(member));
        }
        result["camera"] = cameraJson(sim.world().camera);
        result["backgroundPixels"] = coverage[0].pixels;
        result["layer"] = "scene";
        if (argc >= 4 && std::string_view(argv[3]) != "-") {
            for (std::size_t i = 0; i < image.ids.size(); ++i) {
                const auto color = rgb(codes.at(image.ids[i]));
                std::copy(color.begin(), color.end(), image.rgba.begin() + 4*i);
                image.rgba[4*i + 3] = 255;
            }
            writePng(image.rgba, argv[3],width,height);
            result["mask"] = argv[3];
        }
    }
    result["poses"] = spritePoses(sim.world());
    result["metrics"] = sim.metrics();
    return result;
}
}

int main(int argc, char** argv) {
    // Pure commands never instantiate the device, video subsystem or audio stream.
    const haniya::DesktopCommands commands{editorCommand, renderCommand, [&](const haniya::Simulation& sim) {
        Host host(sim, argv[2]);
        auto image = host.draw(sim);
        const auto codes = sources(host,sim,image);
        std::vector<std::size_t> counts(sim.world().entities.size());
        for (auto id : image.ids)
            if (auto code = codes.at(id)) ++counts.at(code-1);
        return counts;
    }, haniya::moduleCommand, haniya::v2Command, haniya::isV2Command, helpFor};
    return haniya::commandMain(argc, argv, &commands);
}
