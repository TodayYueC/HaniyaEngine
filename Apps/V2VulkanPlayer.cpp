#include "V2VulkanPlayer.hpp"
#include "V2Input.hpp"
#include "V2Pipeline.hpp"
#include "V2Sound.hpp"
#include "V2Text.hpp"
#include "V2Window.hpp"
#include "Audio/V2SdlAudio.hpp"
#include <haniya/gpu/Gpu.hpp>
#include <haniya/platform/Window.hpp>
#include <haniya/renderer/Baked.hpp>
#include <haniya/renderer/Renderer.hpp>
#include <haniya/runtime/Session.hpp>
#include <haniya/world/Clock.hpp>
#include <SDL3/SDL.h>
#include <algorithm>
#include <charconv>
#include <chrono>
#include <cstdio>
#include <deque>
#include <filesystem>
#include <stdexcept>
#include <string_view>

namespace haniya {
namespace {
namespace fs = std::filesystem;

void check(const std::optional<base::Error>& error) {
    if (error) throw std::runtime_error(error->path + ": " + error->message);
}
template<class T> T get(base::Result<T> result) {
    if (auto* error = std::get_if<base::Error>(&result)) check(*error);
    return std::get<T>(std::move(result));
}

fs::path exeDirectory() {
    const auto* path = SDL_GetBasePath();
    if (!path) return fs::current_path();
    return fs::path(reinterpret_cast<const char8_t*>(path));
}

bool parseWxH(std::string_view s, std::uint32_t& w, std::uint32_t& h) {
    const auto x = s.find('x');
    if (x == std::string_view::npos) return false;
    const auto a = s.substr(0, x), b = s.substr(x + 1);
    auto r1 = std::from_chars(a.data(), a.data() + a.size(), w);
    auto r2 = std::from_chars(b.data(), b.data() + b.size(), h);
    return r1.ec == std::errc{} && r1.ptr == a.data() + a.size() &&
           r2.ec == std::errc{} && r2.ptr == b.data() + b.size() &&
           w > 0 && h > 0 && w <= 16384 && h <= 16384;
}
}  // namespace

bool shouldRunV2Player(int argc, char** argv) {
    for (int i = 1; i < argc; ++i) {
        const std::string_view a = argv[i];
        if (a == "--v2") return true;
        if (!a.starts_with("--") && runtime::isV2Project(fs::path(a))) return true;
    }
    if (argc == 1 && runtime::isV2Project(exeDirectory() / "project.haniya")) return true;
    return false;
}

int runV2VulkanPlayer(int argc, char** argv) try {
    using Clock = std::chrono::steady_clock;
    const auto startTime = Clock::now();
    bool smoke = false, startup = false, hidden = false;
    std::uint64_t maxTicks = 0;
    std::uint32_t resizeW = 0, resizeH = 0;
    fs::path projectPath;

    for (int i = 1; i < argc; ++i) {
        const std::string_view a = argv[i];
        if (a == "--v2") continue;
        if (a == "--smoke") { smoke = true; hidden = true; }
        else if (a == "--startup") { startup = true; smoke = true; hidden = true; }
        else if (a == "--hidden") { hidden = true; }
        else if (a == "--ticks" && i + 1 < argc) {
            const std::string_view v = argv[++i];
            auto r = std::from_chars(v.data(), v.data() + v.size(), maxTicks);
            if (r.ec != std::errc{} || r.ptr != v.data() + v.size() || maxTicks == 0)
                throw std::invalid_argument("--ticks expects a positive integer");
        } else if (a == "--resize" && i + 1 < argc) {
            if (!parseWxH(argv[++i], resizeW, resizeH))
                throw std::invalid_argument("--resize expects WxH (e.g. 640x360)");
        } else if (a.starts_with("--")) {
            throw std::invalid_argument("unknown v2 player option: " + std::string(a));
        } else {
            projectPath = fs::path(a);
        }
    }
    if (projectPath.empty()) projectPath = exeDirectory() / "project.haniya";

    struct PlatformGuard {
        PlatformGuard() { check(platform::initialize()); }
        ~PlatformGuard() { platform::shutdown(); }
    } platformGuard;

    const auto manifest = get(runtime::loadProject(projectPath));
    auto window = get(platform::Window::create({
        manifest.window.title, manifest.window.width, manifest.window.height,
        manifest.window.resizable, hidden, platform::WindowSurface::Vulkan,
        manifest.window.fullscreen && !hidden}));
    auto instance = get(gpu::Instance::create({false, true}));
    auto device = get(instance->createDevice());
    auto swapchain = get(device->createSwapchain(*window, manifest.window.vsync));
    auto materials = get(renderer::bakedMaterials());
    renderer::GpuDevice objects(*device);
    render::DeviceCache cache(objects);
    renderer::Renderer renderer(*device, objects, cache, *materials);

    const fs::path exeDir = exeDirectory();
    V2TextBridge textBridge(exeDir / "fonts/NotoSans-Regular.ttf", exeDir / "fonts/NotoSansSC-Regular.otf");
    auto audio = V2SdlAudio::create(manifest.limits.voices);
    auto callbacks = textBridge.callbacks(manifest);
    callbacks.device = v2pipeline::deviceLimits(device->adapter());
    callbacks.addSound = [&](const std::string& name, const auto& sound) { audio->mixer().add(name, clipOf(sound)); };
    callbacks.onAudioCue = [&](const systems::AudioCue& cue) { audio->mixer().play(cue); };
    callbacks.onSoundControl = [&](const systems::SoundControl& control) { audio->mixer().control(control); };
    FramePacer pacer;
    pacer.limit(manifest.window.maxFps);
    callbacks.setWindow = [&](const script::WindowRequest& request) { return applyWindowRequest(request, *window, *swapchain, pacer); };
    callbacks.rumble = [](const script::RumbleRequest& r) -> world::Status {
        // A controller can leave between the script's look at it and this call; that is not an error.
        (void)platform::rumble(r.gamepad, {r.low, r.high, r.leftTrigger, r.rightTrigger, r.seconds});
        return {};
    };
    std::optional<renderer::Atmosphere> atmosphere;
    renderer::RenderPipelineDesc pipeline;
    callbacks.setAtmosphere = [&](const std::optional<script::AtmosphereDesc>& desc) -> world::Status {
        atmosphere = desc ? std::optional<renderer::Atmosphere>(v2pipeline::toRendererAtmosphere(*desc)) : std::nullopt;
        return {};
    };
    callbacks.setRenderPipeline = [&](const script::RenderPipelineDesc& desc) -> world::Status {
        pipeline = v2pipeline::toRendererPipeline(desc);
        return {};
    };

    auto session = get(runtime::Session::open(manifest.manifestPath, 1, std::move(callbacks)));
    auto fixedClock = get(world::FixedClock::make(manifest.tickHz, std::max(8u, manifest.tickHz / 8)));

    struct Flight {
        gpu::Ticket ticket;
        std::shared_ptr<const render::Frame> snapshot;
    };
    std::deque<Flight> flights;
    auto retire = [&] {
        while (!flights.empty() && device->done(flights.front().ticket)) {
            cache.complete(flights.front().snapshot->key.frame, session->resources());
            flights.pop_front();
        }
    };

    script::InputState input;
    syncWindowMetrics(input, *window);
    session->setInput(input);

    const auto readyTime = Clock::now();
    auto lastTime = readyTime;
    std::uint64_t frameNum = 0;
    bool didResize = false;

    for (;;) {
        bool quit = false;
        for (const auto& ev : window->poll()) {
            const auto p = applyPlatformEvent(input, ev);
            quit |= p.quit;
        }
        if (quit && !smoke) break;
        syncWindowMetrics(input, *window);
        session->setInput(input);

        if (smoke || maxTicks > 0) {
            (void)get(session->step());
            input.beginStep();
        } else {
            const auto now = Clock::now();
            const auto adv = get(fixedClock.advance(std::chrono::duration_cast<std::chrono::nanoseconds>(now - lastTime)));
            lastTime = now;
            for (std::uint32_t s = 0; s < adv.steps; ++s) {
                session->setInput(input);
                (void)get(session->step());
                input.beginStep();
            }
        }

        auto target = get(swapchain->acquire());
        retire();
        if (!target) {
            if (hidden) throw std::runtime_error("no drawable swapchain image");
            SDL_Delay(16);
            continue;
        }
        auto frame = get(session->extract(++frameNum));
        check(cache.prepare(*frame));
        auto commands = device->commands();
        renderer::Options drawOpt;
        drawOpt.resources = &session->resources();
        drawOpt.atmosphere = atmosphere;
        drawOpt.pipeline = pipeline;
        drawOpt.time = static_cast<float>(session->simulation().tick().value) /
                       static_cast<float>(std::max<std::uint32_t>(manifest.tickHz, 1u));
        auto stats = get(renderer.draw(*frame, commands, target, drawOpt));
        if (!stats.fallbacks.empty())
            throw std::runtime_error("missing player shader: " + stats.fallbacks.front());
        gpu::Ticket ticket;
        check(swapchain->present(std::move(commands), &ticket));
        flights.push_back({ticket, std::move(frame)});
        if (!smoke) pacer.wait();

        if (startup) {
            const auto presented = Clock::now();
            std::printf("{\"readyMs\":%.3f,\"firstPresentMs\":%.3f}\n",
                        std::chrono::duration<double, std::milli>(readyTime - startTime).count(),
                        std::chrono::duration<double, std::milli>(presented - startTime).count());
        }
        if (!didResize && resizeW > 0 && resizeH > 0 && session->simulation().tick().value >= 1) {
            window->setSize(resizeW, resizeH);
            didResize = true;
        }
        if (smoke || (maxTicks > 0 && session->simulation().tick().value >= maxTicks)) break;
    }

    if (didResize && !startup) {
        (void)window->poll();
        syncWindowMetrics(input, *window);
        std::printf("{\"logical\":[%u,%u],\"pixel\":[%u,%u]}\n",
                    input.logicalWidth, input.logicalHeight, input.width, input.height);
    }
    (void)device->waitIdle();
    retire();
    return 0;
} catch (const std::exception& error) {
    std::fprintf(stderr, "%s\n", error.what());
    return 1;
}

}  // namespace haniya
