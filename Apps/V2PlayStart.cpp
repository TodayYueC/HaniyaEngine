// Opens games. Another thread does the work, so that the window answers and shows how far it is.
#include "TextureBaker.hpp"
#include "V2Input.hpp"
#include "V2Pipeline.hpp"
#include "V2Play.hpp"
#include "V2Shaders.hpp"
#include "V2Sound.hpp"
#include <haniya/script/Thread.hpp>
#include <SDL3/SDL_timer.h>
#include <atomic>
#include <stdexcept>
#include <utility>

namespace haniya {
namespace {
using Clock = std::chrono::steady_clock;
using std::chrono::milliseconds;
constexpr double opened = .7, sent = .95;  // Of the whole bar.

void check(const std::optional<base::Error>& error) {
    if (error) throw std::runtime_error(error->path + ": " + error->message);
}
template<class T> T get(base::Result<T> result) {
    if (auto* error = std::get_if<base::Error>(&result)) check(*error);
    return std::get<T>(std::move(result));
}
double part(const script::Opening& of) { return std::min(1., double(of.there) / double(std::max<std::size_t>(of.all, 1))); }
}  // namespace

runtime::HostCallbacks V2Play::callbacks() {
    auto callbacks = text_->callbacks(manifest_);
    callbacks.device = v2pipeline::deviceLimits(device_->adapter());
    connect(callbacks, audio_->mixer());
    callbacks.setWindow = [this](script::WindowRequest request) {
        if (request.mouseLocked) mouse_.mouseLocked = request.mouseLocked;
        if (request.cursor) mouse_.cursor = request.cursor;
        if (holdMouse) {
            request.mouseLocked.reset();
            request.cursor.reset();
        }
        return applyWindowRequest(request, *window_, *swapchain_, pacer_, asked_);
    };
    callbacks.rumble = [](const script::RumbleRequest& r) -> world::Status {
        // A controller can leave between the script's look at it and this call; that is not an error.
        (void)platform::rumble(r.gamepad, {r.low, r.high, r.leftTrigger, r.rightTrigger, r.seconds});
        return {};
    };
    const auto& data = *data_;
    callbacks.replay = options_.replay;
    callbacks.savedBindings = data.controls();
    callbacks.userFolder = data.files();
    callbacks.saveBindings = [data](const std::string& json) { return data.saveControls(json); };
    callbacks.warn = [](const std::string& message) { std::fprintf(stderr, "%s\n", message.c_str()); };
    callbacks.interpolation = true;
    reads_ = std::make_unique<GpuReads>(*device_);
    callbacks.askGpu = [this](script::GpuRequest request) { reads_->ask(std::move(request)); };
    callbacks.gpuAnswers = [this](bool wait) { return reads_->take(wait); };
    callbacks.setRenderSettings = [this](const script::RenderSettings& s) -> world::Status {
        wish().settings = s;
        return {};
    };
    callbacks.setAtmosphere = [this](const std::optional<script::AtmosphereDesc>& desc) -> world::Status {
        wish().atmosphere = desc;
        return {};
    };
    callbacks.setRenderPipeline = [this](const script::RenderPipelineDesc& desc) -> world::Status {
        wish().pipeline = desc;
        return {};
    };
    callbacks.compileShader = [this](const script::ShaderCompileRequest& request) { return materials_->compile(request); };
    callbacks.renderTexture = [this](const script::TextureJob& job, render::Resources& resources) { return bakeTexture(*device_, *materials_, resources, job.data, job.pass); };
    callbacks.prepareGpu = [this](const script::Arriving& what, const std::function<bool()>& stopped) { stage_->loader.load(what, stopped); };
    callbacks.scene = options_.scene;
    if (extend) extend(callbacks);
    return callbacks;
}

world::Status V2Play::start() {
    stop();
    auto loaded = runtime::loadProject(options_.project);
    if (auto* error = std::get_if<base::Error>(&loaded)) return *error;
    const auto extensions = std::exchange(manifest_, std::get<runtime::ProjectManifest>(std::move(loaded))).extensions;
    if (manifest_.extensions != extensions) {
        auto plan = native::plan(manifest_.extensions, *instance_, device_->adapter().index);
        if (auto* error = std::get_if<base::Error>(&plan)) return *error;
        plan_ = std::get<native::Plan>(std::move(plan));
        if (plan_.needs != device_->needs())
            return base::Error{base::ErrorCode::Unsupported, "project.extensions", "these extensions need another graphics device; close the window and open the game again"};
    }
    if (auto error = v2shaders::loadBuiltShaders(manifest_, *materials_)) return error;
    look_ = std::make_shared<Look>();
    shown_.reset();
    asked_ = {};
    since_ = Clock::now();
    part_ = 0;
    alpha_ = 1;
    pacer_.limit(manifest_.window.maxFps);
    audio_ = V2SdlAudio::create(manifest_.limits.voices);

    stage_ = std::make_unique<Stage>(*device_, *materials_);
    if (!picture_ || picture_->settings() != manifest_.window.loading) picture_ = std::make_unique<LoadingPicture>(*device_, manifest_);
    const auto opening = std::make_shared<script::Opening>();
    script::Opening sending;
    std::optional<base::Result<std::unique_ptr<runtime::Session>>> result;
    auto with = callbacks();
    with.opening = opening;
    aside([&] {
        result = runtime::Session::open(manifest_.manifestPath, options_.seed, std::move(with));
        if (const auto* session = std::get_if<std::unique_ptr<runtime::Session>>(&*result); session && !options_.hidden)
            stage_->loader.bring((*session)->resources(), *device_, sending);
    }, [&]() -> std::optional<double> {
        if (!opening->all) return {};  // Its scripts still say what there is.
        return opened * part(*opening) + (sent - opened) * part(sending);
    }, [&] { opening->stop = sending.stop = true; });
    const auto fail = [&](world::Status error) {
        stop();
        return error;
    };
    if (closed_) return fail({});
    if (auto* error = std::get_if<base::Error>(&*result)) return fail(std::move(*error));
    session_ = std::get<std::unique_ptr<runtime::Session>>(std::move(*result));
    if (auto error = session_->host().moveHere()) return fail(std::move(error));
    if (auto error = picture_->problem()) return fail(std::move(error));
    input_.beginStep();  // What was pressed before the game was there is not for it.
    auto native = native::Parts::start(*device_, session_->extensions(), plan_);
    if (auto* error = std::get_if<base::Error>(&native)) {
        stop();
        return *error;
    }
    native_ = std::get<std::unique_ptr<native::Parts>>(std::move(native));
    input_.system.native = native_ ? native_->problems() : std::map<std::string, std::string>{};
    session_->setInput(input_);
    clock_ = get(world::FixedClock::make(manifest_.tickHz, std::max(8u, manifest_.tickHz / 8)));
    last_ = Clock::now();
    return {};
}

void V2Play::aside(const std::function<void()>& work, const std::function<std::optional<double>()>& part, const std::function<void()>& giveUp) {
    std::atomic<bool> over{};
    std::exception_ptr broken;
    {
        const script::Thread helper(runtime::scriptBudget(manifest_.limits).threadStack(), [&] {
            try {
                work();
            } catch (...) {
                broken = std::current_exception();
            }
            over = true;
        });
        if (!helper.started()) throw std::runtime_error("limits.scriptStackKiB: there is no memory for another thread with a stack of this size; lower it in project.haniya");
        try {
            meanwhile(over, part, giveUp);
        } catch (...) {
            if (giveUp) giveUp();
            throw;
        }
    }
    if (broken) std::rethrow_exception(broken);
}

void V2Play::meanwhile(const std::atomic<bool>& over, const std::function<std::optional<double>()>& part, const std::function<void()>& giveUp) {
    if (options_.hidden) return;
    if (!picture_) picture_ = std::make_unique<LoadingPicture>(*device_, manifest_), since_ = Clock::now();
    auto next = Clock::now();
    while (!over) {
        for (const auto& event : window_->poll())
            if (!pass(event) && (!mayClose || mayClose())) {
                closed_ = true;
                if (giveUp) giveUp();
            }
        syncWindowMetrics(input_, *window_);
        const auto now = Clock::now();
        const auto waited = now - since_;
        // The last picture of the game before stays for a moment, and short waits need no bar.
        if (now >= next && (!pictured_ || waited > milliseconds(400))) {
            next = now + milliseconds(16);
            if (waited > milliseconds(400)) pictured_ = false;
            if (const auto target = get(swapchain_->acquire())) {
                auto commands = device_->commands();
                std::optional<LoadingPicture::Bar> bar;
                if (waited > milliseconds(400)) bar = {std::chrono::duration<double>(waited).count(), part ? part() : std::nullopt};
                if (bar && bar->part) bar->part = part_ = std::max(part_, *bar->part);
                picture_->draw(commands, target, swapchain_->format(), swapchain_->width(), swapchain_->height(), bar);
                check(swapchain_->present(std::move(commands), nullptr));
            }
        }
        SDL_Delay(1);
    }
}

// What the first picture takes that is not there yet: pipelines, and shaders that are not compiled together with others so far.
void V2Play::awaitFirst() {
    const auto frame = this->frame();
    auto how = options(*look_);
    how.leaveUnready = true;
    aside([&] {
        check(stage_->cache.prepare(*frame));
        if (!stage_->renderer.ready(*frame, swapchain_->format(), how)) stage_->renderer.finish();
    }, [] { return sent; });
    stage_->cache.complete(frame->key.frame, session_->resources());
    picture_.reset();
    last_ = Clock::now();
}
}  // namespace haniya
