#include "Observation.hpp"
#include "Offscreen.hpp"
#include <external/glad.h>
#include <algorithm>
#include <chrono>

namespace haniya {
using Json = nlohmann::json;

Json drawStats(const DrawStats& s) {
    return {{"submitted2D",s.submitted2D}, {"culled2D",s.culled2D},
            {"submitted3D",s.submitted3D}, {"culled3D",s.culled3D},
            {"modelDraws",s.modelDraws}, {"triangles3D",s.triangles3D}, {"shadows",s.shadows}};
}

namespace {
using Clock = std::chrono::steady_clock;

struct Timer {
    GLuint query = 0;
    Timer() {
        GLint bits = 0;
        if (glGetQueryObjectui64v && glGetQueryiv)
            glGetQueryiv(GL_TIME_ELAPSED, GL_QUERY_COUNTER_BITS, &bits);
        if (bits) glGenQueries(1, &query);
    }
    ~Timer() { if (query) glDeleteQueries(1, &query); }
    Timer(const Timer&) = delete;
};

struct Samples {
    DrawStats stats;
    std::vector<double> cpu, gpu;
    static Json summarize(std::vector<double>& values) {
        if (values.empty()) return nullptr;
        std::sort(values.begin(),values.end());
        return {{"p50",values[(values.size()-1)/2]}, {"p95",values[(values.size()*95-1)/100]}};
    }
    Json report() {
        return {{"render",drawStats(stats)}, {"cpuSubmitUs",summarize(cpu)}, {"gpuElapsedUs",summarize(gpu)}};
    }
};

struct Readback {
    Image image;
    explicit Readback(const Target& target) : image(LoadImageFromTexture(target.texture.texture)) {
        if (!IsImageValid(image)) throw std::runtime_error("profile readback failed");
        if (image.format != PIXELFORMAT_UNCOMPRESSED_R8G8B8A8) {
            UnloadImage(image);
            throw std::runtime_error("profile requires RGBA8");
        }
    }
    ~Readback() { UnloadImage(image); }
    Readback(const Readback&) = delete;
};

int compare(const Target& a, const Target& b) {
    Readback first(a), second(b);
    auto* x = static_cast<const unsigned char*>(first.image.data);
    auto* y = static_cast<const unsigned char*>(second.image.data);
    int differences = 0;
    for (int i = 0; i < width * height * 4; i += 4)
        if (!std::equal(x+i, x+i+4, y+i)) ++differences;
    return differences;
}
}

Json profile(const Simulation& sim, const std::filesystem::path& path, int frames) {
    if (frames < 1 || frames > 1000) throw std::invalid_argument("profile expects 1..1000 frames");
    const auto& scene = sim.world();
    const auto camera = viewCamera(scene.camera);
    Target reference, optimized;
    Samples baseline, culled;
    Timer timer;
    int colorDiff = 0;
    {
        RenderAssets assets(scene,path,RenderAssets::Usage::Game);
        auto measure = [&](Target& target, Samples& samples, bool cull, bool record) {
            if (timer.query) glBeginQuery(GL_TIME_ELAPSED, timer.query);
            const auto start = Clock::now();
            {
                Pass pass(target.texture);
                samples.stats = drawScene(scene, assets, camera, width, height, {}, cull);
            }
            const double elapsed = std::chrono::duration<double,std::micro>(Clock::now()-start).count();
            // Resolve outside the CPU submission interval. Do not let queued frames
            // from the previous variant spill into the next measurement.
            if (timer.query) {
                glEndQuery(GL_TIME_ELAPSED);
                GLuint64 ns = 0;
                glGetQueryObjectui64v(timer.query, GL_QUERY_RESULT, &ns);
                if (record) samples.gpu.push_back(double(ns)/1000);
            } else glFinish();
            if (record) samples.cpu.push_back(elapsed);
        };
        for (int i = -4; i < frames; ++i) {
            if (i % 2 == 0) measure(reference, baseline, false, i >= 0);
            measure(optimized, culled, true, i >= 0);
            if (i % 2 != 0) measure(reference, baseline, false, i >= 0);
        }
        colorDiff = compare(reference,optimized);
    }
    RenderAssets masks(scene,path,RenderAssets::Usage::IdMask);
    {
        Pass pass(reference.texture);
        drawObjectIds(scene,masks,camera,width,height,false);
    }
    {
        Pass pass(optimized.texture);
        drawObjectIds(scene,masks,camera,width,height,true);
    }
    const int idDiff = compare(reference,optimized);
    return {{"renderer",reinterpret_cast<const char*>(glGetString(GL_RENDERER))},
            {"framesPerVariant",frames}, {"ticks",sim.ticks()}, {"viewport",{width,height}},
            {"baseline",baseline.report()}, {"culled",culled.report()},
            {"differentColorPixels",colorDiff}, {"differentIdPixels",idDiff}};
}
}
