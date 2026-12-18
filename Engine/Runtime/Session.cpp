#include <haniya/runtime/Session.hpp>
#include <algorithm>
#include <charconv>
#include <cstdio>
#include <cstring>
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

std::string hexFloat(float f) {
    std::uint32_t bits = 0;
    std::memcpy(&bits, &f, sizeof(bits));
    char buf[16];
    std::snprintf(buf, sizeof(buf), "%08x", bits);
    return buf;
}

bool parseHexFloat(std::string_view s, float& out) {
    std::uint32_t bits = 0;
    const auto [p, ec] = std::from_chars(s.data(), s.data() + s.size(), bits, 16);
    if (ec != std::errc{} || p != s.data() + s.size()) return false;
    std::memcpy(&out, &bits, sizeof(bits));
    return true;
}

std::string hexBytes(std::string_view s) {
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out;
    out.reserve(s.size() * 2);
    for (unsigned char c : s) {
        out.push_back(kHex[c >> 4]);
        out.push_back(kHex[c & 0xF]);
    }
    return out;
}

bool parseHexBytes(std::string_view s, std::string& out) {
    if (s.size() % 2 != 0) return false;
    out.clear();
    out.reserve(s.size() / 2);
    for (std::size_t i = 0; i < s.size(); i += 2) {
        unsigned v = 0;
        const auto [p, ec] = std::from_chars(s.data() + i, s.data() + i + 2, v, 16);
        if (ec != std::errc{} || p != s.data() + i + 2) return false;
        out.push_back(static_cast<char>(v));
    }
    return true;
}

template<std::size_t N>
void appendBits(std::string& out, const char* key, const std::array<std::uint8_t, N>& arr) {
    bool any = false;
    for (std::size_t i = 0; i < N; ++i) {
        if (!arr[i]) continue;
        if (!any) { out += ';'; out += key; out += '='; any = true; }
        else out += ',';
        out += std::to_string(i);
    }
}

template<std::size_t N>
bool parseBits(std::string_view val, std::array<std::uint8_t, N>& arr) {
    arr.fill(0);
    if (val.empty()) return true;
    std::size_t pos = 0;
    while (pos <= val.size()) {
        const auto comma = val.find(',', pos);
        const auto tok = val.substr(pos, comma == std::string_view::npos ? val.size() - pos : comma - pos);
        std::size_t idx = 0;
        const auto [p, ec] = std::from_chars(tok.data(), tok.data() + tok.size(), idx);
        if (ec != std::errc{} || p != tok.data() + tok.size() || idx >= N) return false;
        arr[idx] = 1;
        if (comma == std::string_view::npos) break;
        pos = comma + 1;
    }
    return true;
}

std::string encodeInputState(const script::InputState& in) {
    std::string out;
    out.reserve(160);
    out += "w=" + std::to_string(in.width) + ";h=" + std::to_string(in.height);
    out += ";lw=" + std::to_string(in.logicalWidth) + ";lh=" + std::to_string(in.logicalHeight);
    out += ";dpi=" + hexFloat(in.dpiScale) + ";f=" + (in.focused ? "1" : "0");
    out += ";mx=" + hexFloat(in.mouseX) + ";my=" + hexFloat(in.mouseY);
    out += ";mdx=" + hexFloat(in.mouseDx) + ";mdy=" + hexFloat(in.mouseDy);
    out += ";wx=" + hexFloat(in.wheelX) + ";wy=" + hexFloat(in.wheelY);
    appendBits(out, "kd", in.keysDown);
    appendBits(out, "kp", in.keysPressed);
    appendBits(out, "kr", in.keysReleased);
    appendBits(out, "md", in.mouseDown);
    appendBits(out, "mp", in.mousePressed);
    appendBits(out, "mr", in.mouseReleased);
    if (!in.text.empty()) out += ";txt=" + hexBytes(in.text);
    return out;
}

Result<script::InputState> decodeInputState(std::string_view s) {
    script::InputState in{};
    std::size_t pos = 0;
    auto parseU32 = [](std::string_view v, std::uint32_t& dst) {
        const auto [p, ec] = std::from_chars(v.data(), v.data() + v.size(), dst);
        return ec == std::errc{} && p == v.data() + v.size();
    };
    while (pos <= s.size()) {
        const auto semi = s.find(';', pos);
        const auto item = s.substr(pos, semi == std::string_view::npos ? s.size() - pos : semi - pos);
        if (!item.empty()) {
            const auto eq = item.find('=');
            if (eq == std::string_view::npos)
                return Error{ErrorCode::Corrupt, "replay.input", "malformed input token"};
            const auto k = item.substr(0, eq), v = item.substr(eq + 1);
            bool ok = true;
            if (k == "w") ok = parseU32(v, in.width);
            else if (k == "h") ok = parseU32(v, in.height);
            else if (k == "lw") ok = parseU32(v, in.logicalWidth);
            else if (k == "lh") ok = parseU32(v, in.logicalHeight);
            else if (k == "dpi") ok = parseHexFloat(v, in.dpiScale);
            else if (k == "f") { ok = (v == "0" || v == "1"); in.focused = (v == "1"); }
            else if (k == "mx") ok = parseHexFloat(v, in.mouseX);
            else if (k == "my") ok = parseHexFloat(v, in.mouseY);
            else if (k == "mdx") ok = parseHexFloat(v, in.mouseDx);
            else if (k == "mdy") ok = parseHexFloat(v, in.mouseDy);
            else if (k == "wx") ok = parseHexFloat(v, in.wheelX);
            else if (k == "wy") ok = parseHexFloat(v, in.wheelY);
            else if (k == "kd") ok = parseBits(v, in.keysDown);
            else if (k == "kp") ok = parseBits(v, in.keysPressed);
            else if (k == "kr") ok = parseBits(v, in.keysReleased);
            else if (k == "md") ok = parseBits(v, in.mouseDown);
            else if (k == "mp") ok = parseBits(v, in.mousePressed);
            else if (k == "mr") ok = parseBits(v, in.mouseReleased);
            else if (k == "txt") ok = parseHexBytes(v, in.text);
            else ok = false;
            if (!ok) return Error{ErrorCode::Corrupt, "replay.input." + std::string(k), "invalid encoded input state"};
        }
        if (semi == std::string_view::npos) break;
        pos = semi + 1;
    }
    return in;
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
    session->extensions_ = std::make_unique<extensions::ExtensionManager>();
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
    services.compileShader = session->callbacks_.compileShader;
    services.setAtmosphere = session->callbacks_.setAtmosphere;
    services.setRenderPipeline = session->callbacks_.setRenderPipeline;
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

    if (!session->manifest_.extensions.empty()) {
        auto extReg = content::Registry::standard();
        for (const auto& extRel : session->manifest_.extensions) {
            if (auto err = session->extensions_->load(session->manifest_.root, extRel,
                                                      *session->simulation_, extReg, services))
                return *err;
        }
        services.registerOperators = [extReg = std::move(extReg)](content::Registry& reg) -> Status {
            for (const auto& [name, op] : extReg.operators()) {
                if (!reg.operators().contains(name)) {
                    if (auto err = reg.add(name, op)) return err;
                }
            }
            return {};
        };
    }

    auto hostRes = script::Host::load(*session->simulation_, std::get<std::vector<script::Source>>(std::move(srcRes)),
                                      session->manifest_.entry, budget, std::move(services));
    if (auto* err = std::get_if<Error>(&hostRes)) return *err;
    session->host_ = std::get<std::unique_ptr<script::Host>>(std::move(hostRes));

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
        script::Services svc;
        for (const auto& extRel : manifest.extensions) {
            if (auto err = extMgr.load(manifest.root, extRel, sim, reg, svc)) return *err;
        }
        dts = script::Host::generateDtsFor(reg, svc);
    }
    extMgr.unloadAll();
    return dts;
}

void Session::setInput(const script::InputState& input) { host_->setInput(input); }
const script::InputState& Session::input() const noexcept { return host_->input(); }

Status Session::syncLabels() {
    if (!callbacks_.updateLabels) return {};
    return callbacks_.updateLabels(world_);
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
