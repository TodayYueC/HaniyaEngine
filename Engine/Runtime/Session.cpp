#include "InputCodec.hpp"
#include <haniya/runtime/Session.hpp>
#include <algorithm>
#include <fstream>
#include <sstream>

namespace haniya::runtime {
namespace {
namespace fs = std::filesystem;

Result<std::string> readText(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    if (!in) return Error{ErrorCode::MissingInput, file.string(), "cannot read file"};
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

static_assert(int(script::SoundControl::Kind::Bus) == int(systems::SoundControl::Kind::Bus) &&
              int(script::SoundControl::Kind::Set) == int(systems::SoundControl::Kind::Set));

Session::Session(ProjectManifest manifest) : manifest_(std::move(manifest)) {}
Session::~Session() = default;

Result<std::vector<script::Source>> Session::loadSources(const ProjectManifest& manifest) {
    std::vector<script::Source> out;
    std::error_code ec;
    const fs::path modDir = manifest.root / manifest.modulesDir;
    if (fs::is_directory(modDir, ec)) {
        std::vector<fs::path> files;
        for (const auto& entry : fs::recursive_directory_iterator(modDir, ec)) {
            if (!entry.is_regular_file(ec)) continue;
            if (entry.path().extension() != ".js") continue;
            if (!insideRoot(manifest.root, entry.path()))
                return Error{ErrorCode::OutsideRoot, entry.path().string(), "module escapes project root"};
            files.push_back(entry.path());
        }
        std::sort(files.begin(), files.end());
        for (const auto& f : files) {
            auto text = readText(f);
            if (auto* err = std::get_if<Error>(&text)) return *err;
            const std::string rel = fs::relative(f, manifest.root, ec).generic_string();
            out.push_back({rel, std::get<std::string>(std::move(text))});
        }
    }
    const bool hasEntry = std::any_of(out.begin(), out.end(), [&](const script::Source& s) { return s.path == manifest.entry; });
    if (!hasEntry) {
        const fs::path entryPath = manifest.root / manifest.entry;
        if (!insideRoot(manifest.root, entryPath))
            return Error{ErrorCode::OutsideRoot, manifest.entry, "entry escapes project root"};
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

    auto srcRes = loadSources(manifest);
    if (auto* err = std::get_if<Error>(&srcRes)) return *err;

    auto session = std::unique_ptr<Session>(new Session(std::move(manifest)));
    session->extensions_ = std::make_unique<extensions::ExtensionManager>();
    session->callbacks_ = std::move(callbacks);
    session->budget_ = budget ? *budget : scriptBudget(session->manifest_.limits);
    session->resources_.setLimits(resourceLimits(session->manifest_.limits, session->callbacks_.device));
    session->simulation_ = std::make_unique<world::Simulation>(session->world_, 1.0f / float(session->manifest_.tickHz));

    if (auto err = render::install(session->world_)) return *err;
    if (auto err = world::installOrigins(session->world_)) return *err;
    if (auto err = systems::installAudio(*session->simulation_)) return *err;
    if (session->callbacks_.installExtra) {
        if (auto err = session->callbacks_.installExtra(session->world_, session->resources_)) return *err;
    }
    if (auto err = session->simulation_->seed(seed)) return *err;

    script::Services services;
    services.resources = &session->resources_;
    services.measureText = session->callbacks_.measureText;
    services.textOutline = session->callbacks_.textOutline;
    services.setLabel = session->callbacks_.setLabel;
    services.compileShader = session->callbacks_.compileShader;
    services.setAtmosphere = session->callbacks_.setAtmosphere;
    services.setRenderPipeline = session->callbacks_.setRenderPipeline;
    services.renderTextures = bool(session->callbacks_.renderTexture);
    Session* raw = session.get();
    services.playSound = [raw](const script::SoundPlay& s) -> Status {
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
    services.addSound = session->callbacks_.addSound;
    services.prepareFont = session->callbacks_.prepareFont;
    if (!session->callbacks_.readFile) session->callbacks_.readFile = [raw](std::string_view rel) { return raw->readFile(rel); };
    services.readFile = [raw](std::string_view rel) { return raw->findFile(rel); };

    auto operators = content::Registry::standard();
    auto importers = importers::standard();
    for (const auto& extRel : session->manifest_.extensions) {
        if (auto err = session->extensions_->load(session->manifest_.root, extRel, *session->simulation_, operators, importers, services))
            return *err;
    }
    session->importers_ = std::make_shared<const assets::Importers>(std::move(importers));
    if (auto err = importers::addOperators(operators, session->importers_)) return *err;
    services.assetFormats = formatsOf(*session->importers_);
    services.registerOperators = [operators = std::move(operators)](content::Registry& reg) -> Status {
        reg = operators;
        return {};
    };
    if (auto err = session->loadSounds()) return *err;

    auto hostRes = script::Host::load(*session->simulation_, std::get<std::vector<script::Source>>(std::move(srcRes)),
                                      session->manifest_.entry, session->budget_, std::move(services));
    if (auto* err = std::get_if<Error>(&hostRes)) return *err;
    session->host_ = std::get<std::unique_ptr<script::Host>>(std::move(hostRes));
    session->extensions_->attach(*session->host_);

    if (auto err = session->simulation_->start()) return *err;
    return session;
}

Result<std::string> Session::dumpDts(const std::filesystem::path& projectPath) {
    auto manifestRes = loadProject(projectPath);
    if (auto* err = std::get_if<Error>(&manifestRes)) return *err;
    const auto manifest = std::get<ProjectManifest>(std::move(manifestRes));

    extensions::ExtensionManager extMgr;
    std::string dts;
    {
        world::World w;
        world::Simulation sim(w, 1.0f / float(manifest.tickHz));
        auto reg = content::Registry::standard();
        auto table = importers::standard();
        script::Services svc;
        for (const auto& extRel : manifest.extensions) {
            if (auto err = extMgr.load(manifest.root, extRel, sim, reg, table, svc)) return *err;
        }
        if (auto err = importers::addOperators(reg, std::make_shared<const assets::Importers>(std::move(table)))) return *err;
        dts = script::Host::generateDtsFor(reg, svc);
    }
    extMgr.unloadAll();
    return dts;
}

Result<std::vector<std::uint8_t>> Session::readFile(std::string_view rel) const {
    const std::string name(rel);
    const fs::path full = manifest_.root / fs::path(std::u8string(rel.begin(), rel.end()));
    if (!isCleanRelativePath(rel) || !insideRoot(manifest_.root, full))
        return Error{ErrorCode::OutsideRoot, name, "file path escapes project root"};
    std::ifstream in(full, std::ios::binary | std::ios::ate);
    if (!in) return Error{ErrorCode::MissingInput, name, "file not found"};
    const auto size = std::size_t(in.tellg());
    if (auto err = content::ByteLimit{std::size_t(resources_.limits().bytes)}.check(name, double(size))) return *err;
    std::vector<std::uint8_t> bytes(size);
    in.seekg(0);
    if (!in.read(reinterpret_cast<char*>(bytes.data()), std::streamsize(size)))
        return Error{ErrorCode::MissingInput, name, "the file changed while it was read"};
    return bytes;
}

// "Art/wall" is the one file of that name with an extension some importer reads.
Result<std::vector<std::uint8_t>> Session::findFile(std::string_view rel) const {
    const auto& read = callbacks_.readFile;
    auto exact = read(rel);
    const auto missing = [](const auto& result) {
        const auto* err = std::get_if<Error>(&result);
        return err && err->code == ErrorCode::MissingInput;
    };
    if (!missing(exact) || importers_->find(rel)) return exact;
    std::string found;
    for (const auto& importer : importers_->all()) {
        if (!dynamic_cast<const importers::Decoder*>(importer.get())) continue;
        for (const auto extension : importer->extensions()) {
            const auto name = std::string(rel) + std::string(extension);
            auto bytes = read(name);
            if (missing(bytes)) continue;
            if (!found.empty()) return Error{ErrorCode::InvalidValue, std::string(rel), "could be " + found + " or " + name + "; write the extension"};
            found = name;
            exact = std::move(bytes);
        }
    }
    return exact;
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

void Session::setInput(const script::InputState& input) { host_->setInput(input); }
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

Result<world::StepReport> Session::step() {
    if (recorder_) {
        std::string encoded = encodeInputState(host_->input());
        if (!lastRecordedInput_ || *lastRecordedInput_ != encoded) {
            recorder_->change(world::Binding{"input", "state", encoded});
            lastRecordedInput_ = std::move(encoded);
        }
    }
    pendingSounds_.clear();
    pendingControls_.clear();
    auto rep = simulation_->step();
    if (auto* err = std::get_if<Error>(&rep)) return *err;
    if (auto err = syncLabels()) return *err;
    if (auto err = renderTextures()) return *err;
    if (recorder_) recorder_->capture();

    auto streamReqs = simulation_->read<systems::AudioRequest>();
    std::vector<systems::AudioRequest> all(streamReqs.begin(), streamReqs.end());
    all.insert(all.end(), pendingSounds_.begin(), pendingSounds_.end());
    pendingSounds_.clear();
    if (!all.empty()) {
        auto cues = audioQueue_.collect(std::get<world::StepReport>(rep).tick, all);
        for (const auto& c : cues) {
            drainedAudio_.push_back(c);
            if (callbacks_.onAudioCue) callbacks_.onAudioCue(c);
        }
    }
    // After the cues, so a sound can be adjusted in the step that starts it.
    for (auto& control : pendingControls_) {
        if (callbacks_.onSoundControl) callbacks_.onSoundControl(control);
        drainedControls_.push_back(std::move(control));
    }
    pendingControls_.clear();
    return rep;
}

Result<std::shared_ptr<const render::Frame>> Session::extract(std::uint64_t frameNumber) {
    return extractor_.extract(world_, resources_, frameNumber, nullptr, simulation_->tick().value);
}

Status Session::reload(std::optional<std::vector<script::Source>> overrideSources) {
    if (overrideSources) return host_->reload(std::move(*overrideSources), manifest_.entry);
    auto src = loadSources(manifest_);
    if (auto* err = std::get_if<Error>(&src)) return *err;
    return host_->reload(std::get<std::vector<script::Source>>(std::move(src)), manifest_.entry);
}

std::vector<systems::AudioCue> Session::drainAudio() {
    std::vector<systems::AudioCue> out;
    out.swap(drainedAudio_);
    return out;
}

std::vector<systems::SoundControl> Session::drainSoundControls() { return std::exchange(drainedControls_, {}); }

Status Session::recordStart(std::uint64_t every) {
    if (simulation_->tick().value != 0)
        return Error{ErrorCode::Locked, "record", "recording must start before the first tick"};
    recorder_ = std::make_unique<world::Recorder>(*simulation_, every);
    lastRecordedInput_.reset();
    return {};
}

Result<world::Recording> Session::recordFinish() {
    if (!recorder_) return Error{ErrorCode::InvalidValue, "record", "recording is not active"};
    auto rec = recorder_->finish(host_->bindings());
    recorder_.reset();
    lastRecordedInput_.reset();
    return rec;
}

Result<world::ReplayReport> Session::verifyReplay(const world::Recording& recording, HostCallbacks callbacks) const {
    // What a script asks of the renderer or window never changes the simulation, so a replay
    // accepts those requests even when nothing carries them out.
    if (!callbacks.compileShader) callbacks.compileShader = [](const auto&) -> Status { return {}; };
    if (!callbacks.setAtmosphere) callbacks.setAtmosphere = [](const auto&) -> Status { return {}; };
    if (!callbacks.setRenderPipeline) callbacks.setRenderPipeline = [](const auto&) -> Status { return {}; };
    if (!callbacks.renderTexture)
        callbacks.renderTexture = [](const script::TextureJob& job, render::Resources&) -> Result<std::vector<std::uint8_t>> {
            return std::vector<std::uint8_t>(std::size_t(job.data.width) * job.data.height * render::bytesPerTexel(job.data.format));
        };
    callbacks.device = callbacks_.device;
    auto fresh = Session::open(manifest_.manifestPath, recording.seed, std::move(callbacks), budget_);
    if (auto* err = std::get_if<Error>(&fresh)) return *err;
    auto& s = *std::get<std::unique_ptr<Session>>(fresh);
    auto applyChange = [&](const world::Change& c) -> Result<world::Binding> {
        if (c.binding.kind == "input" && c.binding.name == "state") {
            auto decoded = decodeInputState(c.binding.value);
            if (auto* err = std::get_if<Error>(&decoded)) return *err;
            s.setInput(std::get<script::InputState>(decoded));
            return c.binding;
        }
        return Error{ErrorCode::Unsupported, "replay.change", "unsupported recorded change: " + c.binding.kind};
    };
    return world::replay(recording, s.simulation(), [&] { return s.host().bindings(); }, applyChange,
                         [&] { return s.syncLabels(); });
}

}  // namespace haniya::runtime
