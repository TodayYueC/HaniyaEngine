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
}  // namespace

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
                                               HostCallbacks callbacks, script::Budget budget) {
    auto mRes = loadProject(projectPath);
    if (auto* err = std::get_if<Error>(&mRes)) return *err;
    auto manifest = std::get<ProjectManifest>(std::move(mRes));

    auto srcRes = loadSources(manifest);
    if (auto* err = std::get_if<Error>(&srcRes)) return *err;

    auto session = std::unique_ptr<Session>(new Session(std::move(manifest)));
    session->callbacks_ = std::move(callbacks);
    session->budget_ = budget;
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
    services.setLabel = session->callbacks_.setLabel;
    Session* raw = session.get();
    services.playSound = [raw](const script::SoundPlay& s) -> Status {
        raw->pendingSounds_.push_back({s.cue, s.source, s.gain, s.pan});
        return {};
    };
    services.readFile = [root = session->manifest_.root](std::string_view rel) -> Result<std::vector<std::uint8_t>> {
        if (!isCleanRelativePath(rel))
            return Error{ErrorCode::OutsideRoot, std::string(rel), "file path escapes project root"};
        const fs::path full = root / fs::path(std::string(rel));
        if (!insideRoot(root, full))
            return Error{ErrorCode::OutsideRoot, std::string(rel), "file path escapes project root"};
        std::ifstream in(full, std::ios::binary);
        if (!in) return Error{ErrorCode::MissingInput, std::string(rel), "file not found"};
        return std::vector<std::uint8_t>((std::istreambuf_iterator<char>(in)), {});
    };

    auto hostRes = script::Host::load(*session->simulation_, std::get<std::vector<script::Source>>(std::move(srcRes)),
                                      session->manifest_.entry, budget, std::move(services));
    if (auto* err = std::get_if<Error>(&hostRes)) return *err;
    session->host_ = std::get<std::unique_ptr<script::Host>>(std::move(hostRes));

    if (auto err = session->simulation_->start()) return *err;
    return session;
}

void Session::setInput(const script::InputState& input) { host_->setInput(input); }
const script::InputState& Session::input() const noexcept { return host_->input(); }

Status Session::syncLabels() {
    if (!callbacks_.updateLabels) return {};
    return callbacks_.updateLabels(world_);
}

Result<world::StepReport> Session::step() {
    pendingSounds_.clear();
    auto rep = simulation_->step();
    if (auto* err = std::get_if<Error>(&rep)) return *err;
    if (auto err = syncLabels()) return *err;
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

Status Session::recordStart(std::uint64_t every) {
    if (simulation_->tick().value != 0)
        return Error{ErrorCode::Locked, "record", "recording must start before the first tick"};
    recorder_ = std::make_unique<world::Recorder>(*simulation_, every);
    return {};
}

Result<world::Recording> Session::recordFinish() {
    if (!recorder_) return Error{ErrorCode::InvalidValue, "record", "recording is not active"};
    auto rec = recorder_->finish(host_->bindings());
    recorder_.reset();
    return rec;
}

Result<world::ReplayReport> Session::verifyReplay(const world::Recording& recording, HostCallbacks callbacks) const {
    auto fresh = Session::open(manifest_.manifestPath, recording.seed, std::move(callbacks), budget_);
    if (auto* err = std::get_if<Error>(&fresh)) return *err;
    auto& s = *std::get<std::unique_ptr<Session>>(fresh);
    return world::replay(recording, s.simulation(), [&] { return s.host().bindings(); }, {},
                         [&] { return s.syncLabels(); });
}

}  // namespace haniya::runtime
