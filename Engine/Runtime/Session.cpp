#include "ActionMap.hpp"
#include "InputCodec.hpp"
#include <haniya/runtime/UserFiles.hpp>
#include <haniya/net/Network.hpp>
#include "Placement.hpp"
#include <haniya/base/Paths.hpp>
#include <haniya/base/Sha256.hpp>
#include <haniya/content/Archive.hpp>
#include <haniya/content/Codec.hpp>
#include <haniya/runtime/Session.hpp>
#include <algorithm>
#include <bit>
#include <chrono>
#include <fstream>
#include <sstream>
#include <thread>
#include <utility>

namespace haniya::runtime {
namespace {
namespace fs = std::filesystem;

Result<std::string> readText(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    if (!in) return Error{ErrorCode::MissingInput, base::pathText(file), "cannot read file"};
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

bool insideRoot(const fs::path& root, const fs::path& target) {
    std::error_code ec;
    const auto cr = fs::weakly_canonical(root, ec);
    const auto ct = fs::weakly_canonical(target, ec);
    if (ec) return false;
    auto ri = cr.begin(), ti = ct.begin();
    for (; ri != cr.end(); ++ri, ++ti) {
        if (ti == ct.end() || *ri != *ti) return false;
    }
    return true;
}

std::vector<script::AssetFormat> formatsOf(const assets::Importers& table) {
    std::vector<script::AssetFormat> out;
    for (const auto& importer : table.all()) {
        if (!dynamic_cast<const importers::Decoder*>(importer.get())) continue;
        auto& format = out.emplace_back(script::AssetFormat{std::string(assets::kindName(importer->kind())), std::string(importer->name()), {}});
        for (const auto extension : importer->extensions()) format.extensions.emplace_back(extension);
    }
    return out;
}

}  // namespace

Status checkSettings(const script::RenderSettings& s, const DeviceLimits& device) {
    if (!std::has_single_bit(s.msaa) || !(device.sampleCounts & s.msaa)) {
        std::string known;
        for (std::uint32_t n = 1; n && n <= device.sampleCounts; n <<= 1)
            if (device.sampleCounts & n) known += (known.empty() ? "" : ", ") + std::to_string(n);
        return Error{ErrorCode::OutOfRange, "setRenderSettings.antialias.msaa",
                     std::to_string(s.msaa) + " samples are not available; this GPU has " + known + " (see ctx.input.msaa)"};
    }
    if (const auto wide = std::uint64_t(s.shadows.cascades) * s.shadows.resolution; s.shadows.enabled && wide > device.textureSize)
        return Error{ErrorCode::OutOfRange, "setRenderSettings.shadows",
                     "cascades * resolution is " + std::to_string(wide) + ", above the " + std::to_string(device.textureSize) +
                         " pixels a texture of this GPU holds"};
    return {};
}

static_assert(int(script::SoundControl::Kind::Bus) == int(systems::SoundControl::Kind::Bus) &&
              int(script::SoundControl::Kind::Set) == int(systems::SoundControl::Kind::Set));

Session::Session(ProjectManifest manifest) : manifest_(std::move(manifest)) {}
Session::~Session() = default;

Result<std::vector<script::Source>> Session::loadSources(const ProjectManifest& manifest, bool tests) {
    std::vector<script::Source> out;
    // Scenes alone need no script, but the game still runs on the same host.
    if (manifest.entry.empty()) return std::vector<script::Source>{{"haniya/scene.js", ""}};
    std::error_code ec;
    const fs::path modDir = manifest.root / base::pathOf(manifest.modulesDir);
    if (fs::is_directory(modDir, ec)) {
        std::vector<fs::path> files;
        for (const auto& entry : fs::recursive_directory_iterator(modDir, ec)) {
            if (!entry.is_regular_file(ec)) continue;
            if (entry.path().extension() != ".js" || (!tests && entry.path().stem().extension() == ".test")) continue;
            if (!insideRoot(manifest.root, entry.path()))
                return Error{ErrorCode::OutsideRoot, base::pathText(entry.path()), "module escapes project root"};
            files.push_back(entry.path());
        }
        std::sort(files.begin(), files.end());
        for (const auto& f : files) {
            auto text = readText(f);
            if (auto* err = std::get_if<Error>(&text)) return *err;
            const std::string rel = base::pathText(fs::relative(f, manifest.root, ec));
            script::Source source{rel, std::get<std::string>(std::move(text))};
            if (auto map = fs::path(f) += ".map"; fs::is_regular_file(map, ec)) {
                auto read = readText(map);
                if (auto* err = std::get_if<Error>(&read)) return *err;
                source.map = std::get<std::string>(std::move(read));
            }
            out.push_back(std::move(source));
        }
    }
    const bool hasEntry = std::any_of(out.begin(), out.end(), [&](const script::Source& s) { return s.path == manifest.entry; });
    if (!hasEntry) {
        const fs::path entryPath = manifest.root / base::pathOf(manifest.entry);
        if (!insideRoot(manifest.root, entryPath))
            return Error{ErrorCode::OutsideRoot, manifest.entry, "entry escapes project root"};
        if (!fs::is_regular_file(entryPath, ec))
            return Error{ErrorCode::MissingInput, manifest.entry, "entry JS module does not exist; haniya scripts writes it"};
        auto text = readText(entryPath);
        if (auto* err = std::get_if<Error>(&text)) return *err;
        out.push_back({manifest.entry, std::get<std::string>(std::move(text))});
    }
    return out;
}

Result<std::unique_ptr<Session>> Session::open(const fs::path& projectPath, std::uint64_t seed,
                                               HostCallbacks callbacks, std::optional<script::Budget> budget) {
    auto mRes = loadProject(projectPath);
    if (auto* err = std::get_if<Error>(&mRes)) return *err;
    auto manifest = std::get<ProjectManifest>(std::move(mRes));

    auto srcRes = loadSources(manifest, callbacks.tests);
    if (auto* err = std::get_if<Error>(&srcRes)) return *err;

    auto session = std::unique_ptr<Session>(new Session(std::move(manifest)));
    session->extensions_ = std::make_unique<extensions::ExtensionManager>();
    session->callbacks_ = std::move(callbacks);
    if (const auto& replay = session->callbacks_.replay) {  // Its controls apply, and those of the player stay.
        seed = replay->seed;
        session->clock_.plays = true;
        for (const auto& c : replay->changes)
            if (c.binding.kind == "input" && c.binding.name == "clock at start")
                if (!decodeClock(c.binding.value, session->clock_.said)) return Error{ErrorCode::Corrupt, "replay.clock", "expected numbers"};
        session->callbacks_.savedBindings.clear();
        session->callbacks_.saveBindings = nullptr;
    }
    session->budget_ = budget ? *budget : scriptBudget(session->manifest_.limits);
    session->actionMap_ = std::make_unique<ActionMap>(session->manifest_.actions);
    if (!session->callbacks_.savedBindings.empty()) session->restoreBindings();
    auto limits = resourceLimits(session->manifest_.limits, session->callbacks_.device);
    limits.shareEqual = session->manifest_.optimize.shareEqual;
    session->resources_.setLimits(limits);
    session->simulation_ = std::make_unique<world::Simulation>(session->world_, 1.0 / session->manifest_.tickHz);

    if (auto err = render::install(session->world_)) return *err;
    if (auto err = world::installOrigins(session->world_)) return *err;
    if (auto err = systems::installAudio(*session->simulation_)) return *err;
    if (session->callbacks_.installExtra) {
        if (auto err = session->callbacks_.installExtra(session->world_, session->resources_)) return *err;
    }
    if (auto err = session->simulation_->seed(seed)) return *err;

    script::Services services;
    services.resources = &session->resources_;
    services.clock = &session->clock_;
    services.levels = session->manifest_.optimize.levels && !session->manifest_.built;  // A release has them in its content.
    services.measureText = session->callbacks_.measureText;
    services.textOutline = session->callbacks_.textOutline;
    services.setLabel = session->callbacks_.setLabel;
    services.compileShader = session->callbacks_.compileShader;
    services.print = session->callbacks_.print;
    services.setAtmosphere = session->callbacks_.setAtmosphere;
    services.setRenderPipeline = session->callbacks_.setRenderPipeline;
    services.renderTextures = bool(session->callbacks_.renderTexture);
    Session* raw = session.get();
    if (session->callbacks_.setRenderSettings) services.setRenderSettings = [raw](const script::RenderSettings& s) -> Status {
        if (auto e = checkSettings(s, raw->callbacks_.device)) return e;
        return raw->callbacks_.setRenderSettings(s);
    };
    services.skipInterpolation = [raw](world::EntityHandle entity) { raw->skipInterpolation(entity); };
    services.playSound = [raw](const script::SoundPlay& s) -> Status {
        const auto& named = raw->manifest_.sounds;
        if (raw->callbacks_.addSound && !named.contains(s.cue) && !raw->sounds_.contains(s.cue) && !script::isMadeSound(s.cue)) {
            std::string all;
            for (const auto& [name, path] : named) all += (all.empty() ? "" : ", ") + name;
            for (const auto& name : raw->sounds_) all += (all.empty() ? "" : ", ") + name;
            return Error{ErrorCode::MissingInput, "playSound", "there is no sound \"" + s.cue + "\"; " + (all.empty() ? "the project has none" : "sounds are " + all)};
        }
        raw->pendingSounds_.push_back({s.cue, {}, s.gain, s.pan, s.id, s.rate, s.loop, s.bus, s.priority, s.fadeIn, s.startAt});
        return {};
    };
    services.controlSound = [raw](const script::SoundControl& c) -> Status {
        raw->pendingControls_.push_back({systems::SoundControl::Kind(c.kind), c.id, c.bus, c.gain, c.pan, c.rate, c.loop, c.paused, c.fade});
        return {};
    };
    services.setWindow = [raw](const script::WindowRequest& r) -> Status {
        return raw->callbacks_.setWindow ? raw->callbacks_.setWindow(r) : Status{};
    };
    services.rumble = [raw](const script::RumbleRequest& r) -> Status {
        return raw->callbacks_.rumble ? raw->callbacks_.rumble(r) : Status{};
    };
    services.actions = raw->actionMap_->names();
    services.actionBindings = [raw](std::string_view action) { return raw->actionMap_->bindings(action); };
    services.rebind = [raw](const std::string& action, std::optional<ActionMap::Bindings> bindings) -> Status {
        if (auto err = raw->actionMap_->rebind(action, std::move(bindings))) return err;
        raw->saveBindings();
        return {};
    };
    if (!session->callbacks_.replay) {
        session->files_ = std::make_unique<UserFiles>(session->callbacks_.userFolder);
        session->net_ = std::make_unique<net::Network>();
    }
    services.file = [raw](script::FileRequest request) {
        if (raw->files_) raw->files_->ask(std::move(request));
    };
    services.net = [raw](script::NetRequest request) {
        if (raw->net_) raw->net_->ask(std::move(request));
    };
    services.prepareGpu = session->callbacks_.prepareGpu;
    services.gpu = [raw](script::GpuRequest request) {
        if (raw->callbacks_.replay) return;
        if (raw->callbacks_.askGpu) raw->callbacks_.askGpu(std::move(request));
        else raw->refused_.push_back({request.id, script::Arrival::Kind::Failed, "unavailable", "this run draws no pictures"});
    };
    services.cancel = [raw](std::uint64_t id) {
        if (raw->files_) raw->files_->cancel(id);
        if (raw->net_) raw->net_->cancel(id);
    };
    services.debugLines = session->callbacks_.debugLines;
    services.partTime = session->callbacks_.partTime;
    services.tests = session->callbacks_.tests;
    services.warn = session->callbacks_.warn;
    services.loading = session->callbacks_.loading;
    services.opening = session->callbacks_.opening;
    if (session->callbacks_.addSound) services.addSound = [raw](const std::string& key, std::shared_ptr<const content::SoundAsset> sound) {
        if (sound) raw->sounds_.insert(key);
        else raw->sounds_.erase(key);
        raw->callbacks_.addSound(key, std::move(sound));
    };
    if (session->callbacks_.feedSound) services.feedSound = [raw](script::SoundFeed feed) { raw->pendingFeeds_.push_back(std::move(feed)); };
    services.prepareFont = session->callbacks_.prepareFont;
    if (!session->callbacks_.readFile) session->callbacks_.readFile = [raw](std::string_view rel) { return raw->readFile(rel); };
    services.readFile = [raw](std::string_view rel) { return raw->findFile(rel); };

    auto operators = content::Registry::standard();
    auto importers = std::make_shared<assets::Importers>(importers::standard());
    for (const auto& file : session->manifest_.extensions) {
        if (auto err = session->extensions_->load(file, *session->simulation_, operators, importers, services))
            return *err;
    }
    session->importers_ = std::move(importers);
    if (auto err = importers::addOperators(operators, session->importers_)) return *err;
    if (auto err = addSceneOperators(operators)) return *err;
    // Extensions are written for one thread, and they may read files too.
    if (!session->manifest_.extensions.empty())
        operators.keepHere([](const std::string& name, const content::Operator& op) { return !op.owner.empty() || name.starts_with("asset."); });
    if (auto err = content::addBakeContent(operators, session->callbacks_.painter)) return *err;
    services.shaderFolder = session->manifest_.shadersDir;
    if (session->manifest_.built)
        if (auto err = session->loadBuilt(services)) return *err;
    auto scene = startScene(session->manifest_);
    if (auto* err = std::get_if<Error>(&scene)) return *err;
    session->scene_ = std::get<std::optional<Scene>>(std::move(scene));
    if (session->scene_) {
        if (!session->manifest_.built) {  // A release has it.
            auto content = sceneContent(session->manifest_, *session->scene_, *session->importers_);
            if (auto* err = std::get_if<Error>(&content)) return *err;
            services.content = std::get<std::vector<content::Node>>(std::move(content));
        }
        services.extraBindings.push_back({"scene", session->scene_->path, session->scene_->digest});
        services.startContent = shownBy(session->manifest_, *session->scene_);
    }
    services.sceneObject = [raw](std::string_view object, std::string_view member) { return raw->sceneEntity(object, member); };
    services.uncompress = importers::uncompress;
    services.assetFormats = formatsOf(*session->importers_);
    services.registerOperators = [operators = std::move(operators)](content::Registry& reg) -> Status {
        reg = operators;
        return {};
    };
    if (auto err = session->loadSounds()) return *err;

    auto hostRes = script::Host::load(*session->simulation_, std::get<std::vector<script::Source>>(std::move(srcRes)),
                                      session->manifest_.entry.empty() ? "haniya/scene.js" : session->manifest_.entry, session->budget_, std::move(services));
    if (auto* err = std::get_if<Error>(&hostRes)) return *err;
    session->host_ = std::get<std::unique_ptr<script::Host>>(std::move(hostRes));
    session->extensions_->attach(*session->host_);
    session->placement_ = std::make_unique<Placement>(session->world_, session->resources_, *session->host_, session->manifest_, session->scene_, session->callbacks_.warn);
    if (auto err = session->placement_->place()) return *err;

    if (auto err = session->simulation_->start()) return *err;
    if (session->callbacks_.replay)
        if (auto err = session->playBack()) return *err;
    return session;
}

Result<std::string> Session::dumpDts(const std::filesystem::path& projectPath) {
    auto manifestRes = loadProject(projectPath);
    if (auto* err = std::get_if<Error>(&manifestRes)) return *err;
    return declarationsOf(&std::get<ProjectManifest>(manifestRes));
}
Result<std::string> Session::dumpDts() { return declarationsOf(nullptr); }

Result<std::string> Session::declarationsOf(const ProjectManifest* manifest) {
    extensions::ExtensionManager extMgr;
    std::string dts;
    {
        world::World w;
        world::Simulation sim(w, 1.0f / 60);
        auto reg = content::Registry::standard();
        auto table = std::make_shared<assets::Importers>(importers::standard());
        script::Services svc;
        if (manifest) svc.actions = ActionMap(manifest->actions).names();
        if (manifest) {
            auto files = manifest->extensions;
            for (const auto& p : manifest->packages)  // Also those that no script imports yet: whoever writes the import needs them.
                if (!p.library.empty() && !manifest->uses(p)) files.push_back({p.folder, p.library, p.name});
            for (const auto& file : files)
                if (auto err = extMgr.load(file, sim, reg, table, svc)) return *err;
        }
        if (auto err = importers::addOperators(reg, table)) return *err;
        dts = script::Host::generateDtsFor(reg, svc);
    }
    extMgr.unloadAll();
    return dts;
}

Result<std::vector<std::uint8_t>> readProjectFile(const fs::path& root, std::string_view rel, content::ByteLimit limit) {
    const std::string name(rel);
    const fs::path full = root / fs::path(std::u8string(rel.begin(), rel.end()));
    if (!isCleanRelativePath(rel) || !insideRoot(root, full))
        return Error{ErrorCode::OutsideRoot, name, "file path escapes project root"};
    std::ifstream in(full, std::ios::binary | std::ios::ate);
    if (!in) return Error{ErrorCode::MissingInput, name, "file not found"};
    const auto size = std::size_t(in.tellg());
    if (auto err = limit.check(name, double(size))) return *err;
    std::vector<std::uint8_t> bytes(size);
    in.seekg(0);
    if (!in.read(reinterpret_cast<char*>(bytes.data()), std::streamsize(size)))
        return Error{ErrorCode::MissingInput, name, "the file changed while it was read"};
    return bytes;
}

Result<render::TextureData> loadingImage(const ProjectManifest& manifest) {
    const auto wrong = [](const Error& err) { return Error{err.code, "window.loading.image", err.path + ": " + err.message}; };
    const auto& path = manifest.window.loading.image;
    auto bytes = readProjectFile(manifest.root, path, {std::size_t(1) << 30});
    if (auto* err = std::get_if<Error>(&bytes)) return wrong(*err);
    const auto& data = std::get<std::vector<std::uint8_t>>(bytes);
    const auto table = importers::standard();
    std::vector<content::Loss> losses;
    auto image = importers::load(table, {path, {reinterpret_cast<const char*>(data.data()), data.size()}, {}, &table}, assets::Kind::Image, {}, losses);
    if (auto* err = std::get_if<Error>(&image)) return wrong(*err);
    return std::move(std::get<content::ImageAsset>(std::get<content::Value>(image)).texture);
}

Result<std::vector<std::uint8_t>> Session::readFile(std::string_view rel) const {
    return readProjectFile(manifest_.root, rel, {std::size_t(resources_.limits().bytes)});
}

Result<std::vector<std::uint8_t>> Session::findFile(std::string_view rel) const {
    return importers::findFile(*importers_, callbacks_.readFile, rel);
}

Result<std::vector<std::uint8_t>> readBuiltFile(const content::FileReader& read, const std::string& path, const std::string& sha256) {
    auto bytes = read(path);
    if (auto* err = std::get_if<Error>(&bytes)) return Error{err->code, path, err->message};
    if (base::sha256(std::span<const std::uint8_t>(std::get<std::vector<std::uint8_t>>(bytes))) != sha256)
        return Error{ErrorCode::Corrupt, path, "differs from what the build wrote; build the project again"};
    return bytes;
}

Status Session::loadBuilt(script::Services& services) const {
    const auto& built = *manifest_.built;
    auto opened = content::Archive::open(manifest_.root / base::pathOf(built.content), built.content, built.sha256);
    if (auto* err = std::get_if<Error>(&opened)) return *err;
    const auto archive = std::get<0>(std::move(opened));
    services.packed = {archive, &archive->products()};
    services.readPacked = [archive](const content::Packed& packed) { return archive->load(packed); };
    for (const auto& m : built.modules) services.stripped.push_back({m.path, m.original, m.text});
    if (built.scripts && built.scripts->platform != platformName()) {
        if (callbacks_.warn) callbacks_.warn("the scripts of this release are compiled for " + built.scripts->platform + "; here they run interpreted, which is slower");
    } else if (built.scripts) {
        const auto& s = *built.scripts;
        auto code = readBuiltFile(callbacks_.readFile, s.file, s.sha256);
        if (auto* err = std::get_if<Error>(&code)) return *err;
        auto image = extensions::exportOf(manifest_.root, s.file, "haniyaScripts");
        if (auto* err = std::get_if<Error>(&image)) return *err;
        services.compiled = std::get<std::shared_ptr<const void>>(std::move(image));
    }
    return {};
}

Status Session::loadSounds() {
    if (!callbacks_.addSound) return {};
    for (const auto& [name, path] : manifest_.sounds) {
        const auto field = "sounds." + name;
        auto bytes = callbacks_.readFile(path);
        if (auto* err = std::get_if<Error>(&bytes)) return Error{err->code, field, path + ": " + err->message};
        const auto& data = std::get<std::vector<std::uint8_t>>(bytes);
        importers::Settings settings;
        settings.limit.bytes = std::size_t(resources_.limits().bytes);
        std::vector<content::Loss> losses;
        const importers::Source source{path, {reinterpret_cast<const char*>(data.data()), data.size()}, {}, importers_.get()};
        auto sound = importers::load(*importers_, source, assets::Kind::Sound, settings, losses);
        if (auto* err = std::get_if<Error>(&sound)) return Error{err->code, field, err->path + ": " + err->message};
        callbacks_.addSound(name, std::make_shared<const content::SoundAsset>(std::get<content::SoundAsset>(std::get<content::Value>(std::move(sound)))));
    }
    return {};
}

// What the player changed belongs to an earlier version of the game perhaps, so parts of it may not fit any more.
void Session::restoreBindings() {
    const auto warn = [&](const Error& e) {
        if (callbacks_.warn) callbacks_.warn("saved controls: " + e.path + ": " + e.message + "; the project's own are used instead");
    };
    auto saved = parseBindings(callbacks_.savedBindings, "bindings");
    if (const auto* err = std::get_if<Error>(&saved)) return warn(*err);
    for (const auto& err : actionMap_->restore(std::get<ActionMap::Map>(std::move(saved)))) warn(err);
}

void Session::saveBindings() {
    if (!callbacks_.saveBindings) return;
    bindingsError_.reset();
    if (const auto err = callbacks_.saveBindings(encodeBindings(actionMap_->changed()))) {
        bindingsError_ = err->path + ": " + err->message;
        if (callbacks_.warn) callbacks_.warn("controls are not saved: " + *bindingsError_);
    }
}

void Session::setInput(const script::InputState& input) {
    if (!playback_) host_->setInput(input);
}
const script::InputState& Session::input() const noexcept { return host_->input(); }

Status Session::syncLabels() {
    if (!callbacks_.updateLabels) return {};
    return callbacks_.updateLabels(world_);
}

Status Session::renderTextures() {
    for (auto& job : host_->drainTextureJobs()) {
        if (!resources_.texture(job.texture)) continue;  // Released again in the same step.
        auto pixels = callbacks_.renderTexture(job, resources_);
        if (auto* err = std::get_if<Error>(&pixels))
            return Error{err->code, job.location, "renderTexture: " + err->path + ": " + err->message};
        job.data.pixels = std::get<std::vector<std::uint8_t>>(std::move(pixels));
        auto tx = resources_.begin();
        if (auto err = tx.replace(job.texture, std::move(job.data))) return err;
        if (auto err = tx.commit()) return err;
    }
    return {};
}

Status Session::receive() {
    if (!files_) return {};
    if (callbacks_.waitForRequests) {
        files_->finish();
        net_->finish();
        // Others live in real time, so steps take as long as in a player while there is a connection to them.
        const auto now = std::chrono::steady_clock::now();
        const auto due = lastStep_ + std::chrono::nanoseconds(1000000000ull / manifest_.tickHz);
        if (net_->linked() && due > now) std::this_thread::sleep_until(due);
        lastStep_ = std::max(now, due);
    }
    auto arrived = files_->take();
    for (auto& news : net_->take()) arrived.push_back(std::move(news));
    for (auto& task : host_->finishedTasks(callbacks_.waitForRequests)) arrived.push_back(std::move(task));
    for (auto& refusal : std::exchange(refused_, {})) arrived.push_back(std::move(refusal));
    if (callbacks_.gpuAnswers)
        for (auto& answer : callbacks_.gpuAnswers(callbacks_.waitForRequests)) arrived.push_back(std::move(answer));
    if (callbacks_.soundLevels) {
        std::map<std::uint64_t, std::size_t> levels;
        for (const auto& [id, frames] : callbacks_.soundLevels()) {
            levels[id] = frames;
            if (const auto told = levels_.find(id); told == levels_.end() || told->second != frames)
                arrived.push_back({id, script::Arrival::Kind::News, "queued", std::to_string(frames)});
        }
        levels_ = std::move(levels);
    }
    if (arrived.empty()) return {};
    auto err = host_->deliver(arrived);
    if (recorder_) recorder_->change({"input", "arrived", encodeArrivals(arrived)});
    return err;
}

Result<world::StepReport> Session::step() {
    // Without a place to store them this is a replay, whose input says what the recorded game was told.
    if (callbacks_.saveBindings && host_->input().bindingsError != bindingsError_) {
        auto input = host_->input();
        input.bindingsError = bindingsError_;
        host_->setInput(input);
    }
    if (playback_) {
        if (playback_->over()) return Error{ErrorCode::Locked, "replay", "the recording is over"};
        if (!playback_->before()) return *playback_->finish().error;
    } else {
        if (recorder_) recordInput();
        else clock_ = {{}, false};
        if (auto err = receive()) return *err;
        for (auto& [action, value] : actionMap_->update(host_->input()))
            if (auto err = simulation_->actions().queue(simulation_->tick(), std::move(action), value)) return *err;
    }
    pendingSounds_.clear();
    pendingControls_.clear();
    jumped_.clear();
    const auto tick = simulation_->tick();
    auto rep = simulation_->step();
    if (recorder_ && !clock_.said.empty()) recorder_->change(tick, {"input", "clock", encodeClock(std::exchange(clock_.said, {}))});
    auto broken = std::holds_alternative<Error>(rep) ? Status(std::get<Error>(rep)) : syncLabels();
    if (!broken) broken = renderTextures();
    if (broken) {
        if (playback_) playback_->failed(*broken);
        return *broken;
    }
    if (playback_) playback_->after();
    if (callbacks_.interpolation) motion_.record(world_, jumped_);
    if (recorder_) recorder_->capture();

    // Samples before what plays them, and releases after it.
    const auto released = std::stable_partition(pendingFeeds_.begin(), pendingFeeds_.end(), [](const auto& f) { return f.kind != script::SoundFeed::Kind::Release; });
    for (auto feed = pendingFeeds_.begin(); feed != released; ++feed) callbacks_.feedSound(std::move(*feed));
    auto streamReqs = simulation_->read<systems::AudioRequest>();
    std::vector<systems::AudioRequest> all(streamReqs.begin(), streamReqs.end());
    all.insert(all.end(), pendingSounds_.begin(), pendingSounds_.end());
    pendingSounds_.clear();
    if (!all.empty()) {
        auto cues = audioQueue_.collect(std::get<world::StepReport>(rep).tick, all);
        for (const auto& c : cues) {
            if (callbacks_.keepSounds) drainedAudio_.push_back(c);
            if (callbacks_.onAudioCue) callbacks_.onAudioCue(c);
        }
    }
    // After the cues, so a sound can be adjusted in the step that starts it.
    for (auto& control : pendingControls_) {
        if (callbacks_.onSoundControl) callbacks_.onSoundControl(control);
        if (callbacks_.keepSounds) drainedControls_.push_back(std::move(control));
    }
    pendingControls_.clear();
    for (auto feed = released; feed != pendingFeeds_.end(); ++feed) callbacks_.feedSound(std::move(*feed));
    pendingFeeds_.clear();
    return rep;
}

Result<std::shared_ptr<const render::Frame>> Session::extract(std::uint64_t frameNumber, float alpha) {
    return extractor_.extract(world_, resources_, frameNumber, nullptr, simulation_->tick().value,
                              callbacks_.interpolation ? &motion_ : nullptr, alpha);
}

Status Session::reload(std::optional<std::vector<script::Source>> overrideSources) {
    if (!overrideSources) {
        auto src = loadSources(manifest_, callbacks_.tests);
        if (auto* err = std::get_if<Error>(&src)) return *err;
        overrideSources = std::get<std::vector<script::Source>>(std::move(src));
    }
    for (const auto& p : manifest_.packages) {  // Its library loads with the game.
        const bool loaded = p.library.empty() || std::ranges::any_of(manifest_.extensions, [&](const auto& file) { return file.package == p.name; });
        if (!loaded && std::ranges::any_of(*overrideSources, [&](const auto& s) { return s.path == manifest_.modulesDir + "/" + p.module(); }))
            return Error{ErrorCode::Locked, p.name, "the scripts use this package only now; open the game again"};
    }
    if (auto err = host_->reload(std::move(*overrideSources), manifest_.entry)) return err;
    return placement_->follow();
}

std::optional<world::EntityHandle> Session::sceneEntity(std::string_view object, std::string_view member) const {
    return placement_ ? placement_->find(object, member) : std::nullopt;
}

Result<Taken> Session::take(std::string_view object, std::string_view member) { return placement_->take(object, member); }
Result<FieldState> Session::field(std::string_view object, std::string_view member, const std::string& name) { return placement_->field(object, member, name); }
Result<PlacedThing> Session::thing(std::string_view object) const { return placement_->thing(object); }
Result<world::Transform> Session::placeOf(std::string_view object, std::string_view member) { return placement_->placeOf(object, member); }
Result<std::vector<PlacedThing>> Session::placed() { return placement_->placed(); }

Status Session::changeScene(std::optional<Scene> scene, std::vector<AssetEntry> assets) {
    const auto show = [this] {
        std::vector<content::Node> nodes;
        std::vector<world::Binding> bindings;
        if (scene_) {
            auto content = sceneContent(manifest_, *scene_, *importers_);
            if (auto* err = std::get_if<Error>(&content)) return Status{*err};
            nodes = std::get<std::vector<content::Node>>(std::move(content));
            bindings.push_back({"scene", scene_->path, scene_->digest});
        }
        if (host_->setSceneContent(std::move(nodes), scene_ ? shownBy(manifest_, *scene_) : std::vector<std::string>{}, std::move(bindings))) return reload();
        return placement_->follow();
    };
    std::swap(scene_, scene);
    std::swap(manifest_.assets, assets);
    auto error = show();
    if (!error) return {};
    std::swap(scene_, scene);
    std::swap(manifest_.assets, assets);
    if (auto again = show()) return again;
    return error;
}
const std::vector<EditState>& Session::edits() const noexcept { return placement_->edits(); }

std::vector<systems::AudioCue> Session::drainAudio() {
    std::vector<systems::AudioCue> out;
    out.swap(drainedAudio_);
    return out;
}

std::vector<systems::SoundControl> Session::drainSoundControls() { return std::exchange(drainedControls_, {}); }

}  // namespace haniya::runtime
