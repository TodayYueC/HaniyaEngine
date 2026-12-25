#pragma once
// A v2 game in a window. The player and the preview run it through this same code.
#include "GpuLoader.hpp"
#include "GpuReads.hpp"
#include "LoadingPicture.hpp"
#include "Seed.hpp"
#include "V2Data.hpp"
#include "V2Text.hpp"
#include "V2Window.hpp"
#include "Audio/V2SdlAudio.hpp"
#include <haniya/native/Native.hpp>
#include <haniya/renderer/Renderer.hpp>
#include <haniya/runtime/Session.hpp>
#include <haniya/world/Clock.hpp>
#include <atomic>
#include <chrono>
#include <deque>
#include <filesystem>

namespace haniya {
struct PlayOptions {
    std::filesystem::path project;
    std::filesystem::path data;  // For the player's settings, instead of the user's own folder.
    std::filesystem::path fonts;
    std::string loader;  // A Vulkan loader library instead of the system's.
    std::string gpu;  // An adapter's index or part of its name; empty for the usual choice.
    std::shared_ptr<const world::Recording> replay;  // What the player does comes from it; see runtime::HostCallbacks::replay.
    std::uint32_t width = 0, height = 0;  // Instead of the project's.
    std::uint64_t seed = newSeed();
    std::string scene{};  // The one to start with, by name; otherwise what project.haniya says.
    bool hidden = false, validation = false, timing = false;
};

class V2Play {
public:
    V2Play(const PlayOptions& options, std::unique_ptr<renderer::Materials> materials);
    ~V2Play();

    // What the preview adds. The player leaves these empty.
    std::function<void(runtime::HostCallbacks&)> extend;
    std::function<void()> beforeStep;
    std::function<void(render::Frame&)> aim;  // Changes a copy of the frame before it is drawn.
    std::function<render::Status(gpu::CommandList&, gpu::TextureHandle, const render::Frame*)> overlay;
    bool canvas = true;  // Whether 2D is drawn over a 3D view.
    bool holdMouse = false;  // The game's wishes for mouse and cursor wait for releaseMouse.

    std::function<bool()> mayClose;  // Whether closing the window while a game opens gives it up; so it does without this.

    // A new game in place of the running one. The window shows window.loading until it is there. There is no session
    // when the window was closed meanwhile, which poll() tells then too.
    world::Status start();
    void stop();
    // Does something that takes long on another thread and returns when it is done. The window answers meanwhile and
    // shows window.loading. `part` is how far the work is, if anybody knows; giveUp is called when the window is closed.
    void aside(const std::function<void()>& work, const std::function<std::optional<double>()>& part = {}, const std::function<void()>& giveUp = {});
    runtime::Session* session() { return session_.get(); }
    const runtime::ProjectManifest& manifest() const { return manifest_; }
    const V2SdlAudio& audio() const { return *audio_; }

    // Passes on what happened to the window; events that `take` accepts do not reach the game. False when it was closed.
    bool poll(const std::function<bool(const platform::Event&)>& take = {});
    // What a window event does to the game's input. False for the one that closes the window.
    bool pass(const platform::Event& event);
    world::Status step();
    world::Status lastStep();  // The game hears that it ends now.
    world::Status advance();  // As many steps as the time since the last call calls for.
    void rest();             // Time passes without steps.
    bool quit() const { return asked_.quit; }
    void clearInput();
    void releaseMouse();

    // The running game as it is now; nothing when the window has no image to draw into.
    std::optional<renderer::Stats> draw();
    std::vector<std::uint8_t> picture();  // The same as RGBA8, without the window.
    // What is drawn at a pixel of the window, also what the game does not let players pick.
    struct Picked {
        world::EntityHandle entity;
        std::optional<base::Vec3> place;  // None where a shader moved the surface away from its mesh.
    };
    std::optional<Picked> pick(std::uint32_t x, std::uint32_t y);
    void pace() { pacer_.wait(); }
    double gpuMs() const { return gpuMs_; }  // Of the last finished frame; needs PlayOptions::timing.

    gpu::Instance& instance() { return *instance_; }
    gpu::Device& device() { return *device_; }
    renderer::Materials& materials() { return *materials_; }
    platform::Window& window() { return *window_; }
    script::InputState& input() { return input_; }

private:
    struct Flight {
        gpu::Ticket ticket;
        std::shared_ptr<const render::Frame> frame;
    };
    struct Stage {  // Belongs to one session's resources.
        renderer::GpuDevice objects;
        render::DeviceCache cache;
        renderer::Renderer renderer;
        GpuLoader loader;
        Stage(gpu::Device& device, renderer::Materials& materials)
            : objects(device), cache(objects), renderer(device, objects, cache, materials), loader(objects, cache, renderer) {}
    };
    struct Look {
        std::optional<renderer::Atmosphere> atmosphere;
        renderer::RenderPipelineDesc pipeline;
        script::RenderSettings settings;
    };
    struct Platform {
        explicit Platform(const std::string& loader);
        ~Platform();
    } platform_;

    void retire();
    runtime::HostCallbacks callbacks();
    void meanwhile(const std::atomic<bool>& over, const std::function<std::optional<double>()>& part, const std::function<void()>& giveUp);
    void awaitFirst();
    renderer::Options options(const Look& look) const;
    std::shared_ptr<const render::Frame> frame();
    renderer::Stats record(gpu::CommandList& list, gpu::TextureHandle target, const render::Frame& frame);

    PlayOptions options_;
    runtime::ProjectManifest manifest_;
    std::optional<V2Data> data_;      // Of the person playing.
    std::size_t knownPipelines_ = 0;  // Bytes of the cache the device started with.
    std::unique_ptr<platform::Window> window_;
    std::unique_ptr<gpu::Instance> instance_;
    std::unique_ptr<gpu::Device> device_;
    std::unique_ptr<gpu::Swapchain> swapchain_;
    std::unique_ptr<renderer::Materials> materials_;
    std::unique_ptr<V2TextBridge> text_;
    std::unique_ptr<V2SdlAudio> audio_;
    std::unique_ptr<runtime::Session> session_;
    native::Plan plan_;  // What the device was made with for the extensions.
    std::unique_ptr<native::Parts> native_;
    std::unique_ptr<GpuReads> reads_;  // What the game asks about its pictures.
    std::unique_ptr<Stage> stage_;
    std::deque<Flight> flights_;
    std::optional<world::FixedClock> clock_;
    std::chrono::steady_clock::time_point last_ = std::chrono::steady_clock::now();
    FramePacer pacer_;
    LoopRequests asked_;
    script::WindowRequest mouse_;  // Held back by holdMouse.
    script::InputState input_;
    Look& wish();  // The look the game asks for, to change it.
    // Or, while pipelines for it are made, the last one that had all of its own.
    renderer::Options steady(const render::Frame& frame, renderer::Options wanted);
    std::shared_ptr<Look> look_ = std::make_shared<Look>();
    std::shared_ptr<const Look> shown_;
    std::unique_ptr<LoadingPicture> picture_;  // Until the first picture of the game.
    std::chrono::steady_clock::time_point since_{};  // The last start().
    double part_ = 0;
    bool pictured_ = false;  // The window shows a game.
    bool closed_ = false;
    std::uint64_t frame_ = 0;
    float alpha_ = 1;  // Between the last two steps; 1 shows the present state.
    double gpuMs_ = 0;
};
}  // namespace haniya
