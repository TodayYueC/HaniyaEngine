#include "V2Play.hpp"
#include "TextureBaker.hpp"
#include "V2Input.hpp"
#include "V2Pipeline.hpp"
#include "V2Shaders.hpp"
#include "V2Sound.hpp"
#include <algorithm>
#include <cstring>
#include <stdexcept>
#include <utility>

namespace haniya {
namespace {
using Clock = std::chrono::steady_clock;

void check(const std::optional<base::Error>& error) {
    if (error) throw std::runtime_error(error->path + ": " + error->message);
}
template<class T> T get(base::Result<T> result) {
    if (auto* error = std::get_if<base::Error>(&result)) check(*error);
    return std::get<T>(std::move(result));
}
}  // namespace

V2Play::Platform::Platform(const std::string& loader) {
    check(platform::initialize(true));
    if (!loader.empty()) check(platform::loadVulkan(loader));
}
V2Play::Platform::~Platform() { platform::shutdown(); }

V2Play::V2Play(const PlayOptions& options, std::unique_ptr<renderer::Materials> materials)
    : platform_(options.loader), options_(options), manifest_(get(runtime::loadProject(options.project))), materials_(std::move(materials)) {
    const auto& w = manifest_.window;
    window_ = get(platform::Window::create({w.title, options.width ? options.width : w.width, options.height ? options.height : w.height, w.resizable,
                                            options.hidden, platform::WindowSurface::Vulkan, w.fullscreen && !options.hidden}));
    gpu::InstanceOptions instance;
    instance.presentation = true;
    instance.validation = options.validation;
    instance.loader = options.loader;
    instance_ = get(gpu::Instance::create(instance));
    gpu::DeviceOptions device;
    device.adapter = v2pipeline::adapterNamed(*instance_, options.gpu);
    device.timing = options.timing;
    plan_ = get(native::plan(manifest_.root, manifest_.extensions, *instance_, device.adapter));
    device.needs = plan_.needs;
    if (!options.data.empty()) data_.emplace(options.data);
    else data_ = get(V2Data::forProject(manifest_.id.text()));
    device.pipelineCache = data_->pipelines();
    knownPipelines_ = device.pipelineCache.size();
    device_ = get(instance_->createDevice(device));
    // Blending and dark tones then match `haniya` screenshots to the last bit.
    swapchain_ = get(device_->createSwapchain(*window_, w.vsync, gpu::SwapchainColour::Shown));
    text_ = std::make_unique<V2TextBridge>(options.fonts / "NotoSans-Regular.ttf", options.fonts / "NotoSansSC-Regular.otf");
    input_.system.sampleCounts = v2pipeline::sampleCounts(device_->adapter());
    syncSystem(input_, *window_);
    syncWindowMetrics(input_, *window_);
}

V2Play::~V2Play() {
    stop();
    const auto cache = device_->pipelineCache();
    if (const auto* bytes = std::get_if<std::vector<std::byte>>(&cache); bytes && bytes->size() != knownPipelines_) data_->savePipelines(*bytes);
}

void V2Play::stop() {
    (void)device_->waitIdle();
    if (session_) retire();
    flights_.clear();
    reads_.reset();
    native_.reset();
    session_.reset();  // Its threads load into the stage.
    stage_.reset();
    audio_.reset();
}

world::Status V2Play::start() {
    stop();
    auto loaded = runtime::loadProject(options_.project);
    if (auto* error = std::get_if<base::Error>(&loaded)) return *error;
    const auto extensions = std::exchange(manifest_, std::get<runtime::ProjectManifest>(std::move(loaded))).extensions;
    if (manifest_.extensions != extensions) {
        auto plan = native::plan(manifest_.root, manifest_.extensions, *instance_, device_->adapter().index);
        if (auto* error = std::get_if<base::Error>(&plan)) return *error;
        plan_ = std::get<native::Plan>(std::move(plan));
        if (plan_.needs != device_->needs())
            return base::Error{base::ErrorCode::Unsupported, "project.extensions", "these extensions need another graphics device; close the window and open the game again"};
    }
    if (auto error = v2shaders::loadBuiltShaders(manifest_, *materials_)) return error;
    look_ = std::make_shared<Look>();
    shown_.reset();
    asked_ = {};
    alpha_ = 1;
    pacer_.limit(manifest_.window.maxFps);
    audio_ = V2SdlAudio::create(manifest_.limits.voices);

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
    if (extend) extend(callbacks);

    stage_ = std::make_unique<Stage>(*device_, *materials_);
    auto opened = runtime::Session::open(manifest_.manifestPath, 1, std::move(callbacks));
    if (auto* error = std::get_if<base::Error>(&opened)) {
        stage_.reset();
        audio_.reset();
        return *error;
    }
    session_ = std::get<std::unique_ptr<runtime::Session>>(std::move(opened));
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

bool V2Play::poll(const std::function<bool(const platform::Event&)>& take) {
    bool open = true;
    for (const auto& event : window_->poll()) {
        if (take && take(event)) continue;
        if (!pass(event)) open = false;
    }
    syncWindowMetrics(input_, *window_);
    if (session_) session_->setInput(input_);
    return open;
}

bool V2Play::pass(const platform::Event& event) {
    const auto seen = applyPlatformEvent(input_, event);
    if (seen.system) syncSystem(input_, *window_);
    return !seen.quit;
}

void V2Play::clearInput() {
    const bool focused = input_.focused;
    input_.clearOnFocusLost();
    input_.focused = focused;
}

void V2Play::releaseMouse() {
    holdMouse = false;
    if (!mouse_.mouseLocked) mouse_.mouseLocked = false;
    check(applyWindowRequest(mouse_, *window_, *swapchain_, pacer_, asked_));
}

world::Status V2Play::step() {
    if (beforeStep) beforeStep();
    session_->setInput(input_);
    auto done = session_->step();
    if (auto* error = std::get_if<base::Error>(&done)) return *error;
    input_.beginStep();
    if (std::exchange(asked_.clipboard, false)) input_.clipboard = platform::clipboard();
    return {};
}

world::Status V2Play::lastStep() {
    input_.closing = true;
    auto error = step();
    input_.closing = false;
    return error;
}

world::Status V2Play::advance() {
    const auto now = Clock::now();
    auto due = get(clock_->advance(std::chrono::duration_cast<std::chrono::nanoseconds>(now - last_)));
    if (!session_->simulation().tick().value) due.steps = std::max(due.steps, 1u);  // Games set up their look in the first one.
    audio_->pass(std::chrono::duration<double>(now - last_).count());
    last_ = now;
    for (std::uint32_t i = 0; i < due.steps && !asked_.quit; ++i)
        if (auto error = step()) return error;
    alpha_ = look_->settings.interpolate && session_->simulation().tick().value ? due.alpha : 1;
    return {};
}

void V2Play::rest() {
    last_ = Clock::now();
    alpha_ = 1;
}

void V2Play::retire() {
    while (!flights_.empty() && device_->done(flights_.front().ticket)) {
        const auto& flight = flights_.front();
        if (options_.timing)
            if (auto ms = device_->gpuTime(flight.ticket); auto* value = std::get_if<double>(&ms)) gpuMs_ = *value;
        if (flight.frame) stage_->cache.complete(flight.frame->key.frame, session_->resources());
        flights_.pop_front();
    }
}

V2Play::Look& V2Play::wish() {
    if (look_.use_count() > 1) look_ = std::make_shared<Look>(*look_);
    return *look_;
}

renderer::Options V2Play::steady(const render::Frame& frame, renderer::Options wanted) {
    auto& renderer = stage_->renderer;
    wanted.leaveUnready = true;
    if (!renderer.ready(frame, swapchain_->format(), wanted)) {
        if (shown_) {
            auto before = options(*shown_);
            before.leaveUnready = true;
            if (renderer::Renderer::standsIn(before, wanted)) return before;
        }
        renderer.finish();
    }
    shown_ = look_;
    return wanted;
}

renderer::Options V2Play::options(const Look& look) const {
    renderer::Options options;
    options.resources = &session_->resources();
    options.atmosphere = look.atmosphere;
    options.pipeline = look.pipeline;
    v2pipeline::apply(look.settings, options);
    options.mergeDraws = manifest_.optimize.mergeDraws;
    options.time = static_cast<float>((static_cast<double>(session_->simulation().tick().value) - 1 + alpha_) / manifest_.tickHz);
    options.canvas = canvas;
    if (native_) options.native = native_->recorder();
    return options;
}

renderer::Stats V2Play::record(gpu::CommandList& list, gpu::TextureHandle target, const render::Frame& frame) {
    return get(stage_->renderer.draw(frame, list, target, options(*look_)));
}

std::shared_ptr<const render::Frame> V2Play::frame() {
    auto frame = get(session_->extract(++frame_, alpha_));
    if (!aim) return frame;
    auto changed = std::make_shared<render::Frame>(*frame);
    aim(*changed);
    return changed;
}

std::optional<V2Play::Picked> V2Play::pick(std::uint32_t x, std::uint32_t y) {
    if (!session_ || x >= swapchain_->width() || y >= swapchain_->height()) return {};
    std::vector<render::MeshInstance*> shy;
    check(session_->world().each<render::MeshInstance>([&](world::EntityHandle, render::MeshInstance& m) {
        if (!m.pickable) shy.push_back(&m);
    }));
    for (auto* m : shy) m->pickable = true;
    auto seen = frame();
    for (auto* m : shy) m->pickable = false;
    check(stage_->cache.prepare(*seen));
    const auto ids = get(device_->createTexture({swapchain_->width(), swapchain_->height(), gpu::Format::R32Uint, gpu::RenderTarget | gpu::CopySource, "picked"}));
    auto commands = device_->commands();
    auto how = options(*look_);
    how.atmosphere.reset();
    how.pipeline = {};
    (void)get(stage_->renderer.drawIds(*seen, commands, ids, how));
    const auto ticket = get(device_->submit(std::move(commands)));
    check(device_->wait(ticket));
    const auto pixels = get(device_->read(ids));
    check(device_->destroy(ids));
    std::uint32_t id = 0;
    std::memcpy(&id, pixels.data() + 4 * (std::size_t(y) * swapchain_->width() + x), 4);
    const auto* item = seen->item(id);
    std::optional<Picked> out;
    if (item && !seen->views.empty()) {
        out = Picked{item->entity, {}};
        const float w = float(swapchain_->width()), h = float(swapchain_->height());
        for (const auto& hit : seen->pickAll(0, 2 * (float(x) + .5f) / w - 1, 1 - 2 * (float(y) + .5f) / h, w / h))
            if (hit.entity == item->entity && !out->place) out->place = hit.position;
    }
    flights_.push_back({ticket, std::move(seen)});
    return out;
}

std::optional<renderer::Stats> V2Play::draw() {
    if (session_) stage_->loader.pump();  // Even when nothing is visible, as with a minimized window.
    auto target = get(swapchain_->acquire());
    retire();
    if (!target) return {};
    auto commands = device_->commands();
    renderer::Stats stats;
    std::shared_ptr<const render::Frame> frame;
    if (session_) {
        frame = this->frame();
        check(stage_->cache.prepare(*frame));
        auto how = options(*look_);
        reads_->before(how);
        how = steady(*frame, std::move(how));
        stats = get(stage_->renderer.draw(*frame, commands, target, how));
        check(reads_->after(stage_->renderer, commands, frame, how, swapchain_->width(), swapchain_->height(), stats));
    } else {
        gpu::RenderPass pass;
        pass.colors.push_back({target, std::array<float, 4>{.08f, .09f, .11f, 1}});
        commands.beginPass(pass);
        commands.endPass();
    }
    if (overlay) check(overlay(commands, target, frame.get()));
    gpu::Ticket ticket;
    check(swapchain_->present(std::move(commands), &ticket));
    if (session_) reads_->submitted(ticket);
    flights_.push_back({ticket, std::move(frame)});
    return stats;
}

std::vector<std::uint8_t> V2Play::picture() {
    const auto color = get(device_->createTexture({swapchain_->width(), swapchain_->height(), gpu::Format::RGBA8Unorm, gpu::RenderTarget | gpu::CopySource, "picture"}));
    auto commands = device_->commands();
    std::shared_ptr<const render::Frame> frame = flights_.empty() ? nullptr : flights_.back().frame;
    if (frame) {
        (void)record(commands, color, *frame);
    } else {
        gpu::RenderPass pass;
        pass.colors.push_back({color, std::array<float, 4>{.08f, .09f, .11f, 1}});
        commands.beginPass(pass);
        commands.endPass();
    }
    if (overlay) check(overlay(commands, color, frame.get()));
    check(device_->wait(get(device_->submit(std::move(commands)))));
    auto pixels = get(device_->read(color));
    check(device_->destroy(color));
    return pixels;
}
}  // namespace haniya
