#include <haniya/world/Replay.hpp>
#include <haniya/base/Version.hpp>
#include <algorithm>
#include <cctype>
#include <charconv>
#include <cstdio>
#include <map>

namespace haniya::world {
namespace {
bool bySlot(EntityHandle a, EntityHandle b) { return a.slot < b.slot; }

void seal(StateDigest& d) {
    std::sort(d.parts.begin(), d.parts.end(), [](const Part& a, const Part& b) { return a.name < b.name; });
    base::Hasher h;
    for (const auto& p : d.parts) {
        h.text(p.name).u64(p.count).boolean(p.compared);
        if (p.compared) h.u64(p.hash);
    }
    d.total = h.value();
}

std::string number(double v) {
    char buffer[32];
    std::snprintf(buffer, sizeof buffer, "%.9g", v);
    return buffer;
}

// Names are percent-encoded so a line splits on spaces; "%" alone is the empty string.
std::string escape(std::string_view s) {
    if (s.empty()) return "%";
    std::string out;
    for (const unsigned char c : s) {
        if (std::isalnum(c) || c == '.' || c == '_' || c == '/' || c == ':' || c == '-') {
            out += char(c);
        } else {
            char buffer[4];
            std::snprintf(buffer, sizeof buffer, "%%%02X", c);
            out += buffer;
        }
    }
    return out;
}

std::optional<std::string> unescape(std::string_view s) {
    if (s == "%") return std::string{};
    std::string out;
    for (std::size_t i = 0; i < s.size(); ++i) {
        if (s[i] != '%') {
            out += s[i];
            continue;
        }
        unsigned value = 0;
        if (i + 2 >= s.size()) return {};  // Needs two hex digits after '%'.
        const auto [end, ec] = std::from_chars(s.data() + i + 1, s.data() + i + 3, value, 16);
        if (ec != std::errc{} || end != s.data() + i + 3) return {};
        out += char(value);
        i += 2;
    }
    return out;
}

template<class T> std::optional<T> parse(std::string_view s, int base = 10) {
    T value{};
    std::from_chars_result r;
    if constexpr (std::is_floating_point_v<T>) r = std::from_chars(s.data(), s.data() + s.size(), value);
    else r = std::from_chars(s.data(), s.data() + s.size(), value, base);
    if (r.ec != std::errc{} || r.ptr != s.data() + s.size()) return {};
    return value;
}

std::vector<std::string_view> split(std::string_view line) {
    std::vector<std::string_view> out;
    std::size_t start = 0;
    while (start <= line.size()) {
        const auto end = line.find(' ', start);
        out.push_back(line.substr(start, end == std::string_view::npos ? std::string_view::npos : end - start));
        if (end == std::string_view::npos) break;
        start = end + 1;
    }
    return out;
}

void diffSystems(const std::vector<std::string>& recorded, const std::vector<std::string>& current, std::vector<Mismatch>& out) {
    auto position = [](const std::vector<std::string>& list, const std::string& name) -> std::optional<std::size_t> {
        const auto it = std::find(list.begin(), list.end(), name);
        if (it == list.end()) return {};
        return std::size_t(it - list.begin());
    };
    bool membership = false;
    for (const auto& name : recorded)
        if (!position(current, name)) {
            out.push_back({"system", name, "at " + std::to_string(*position(recorded, name)), ""});
            membership = true;
        }
    for (const auto& name : current)
        if (!position(recorded, name)) {
            out.push_back({"system", name, "", "at " + std::to_string(*position(current, name))});
            membership = true;
        }
    if (membership || recorded == current) return;
    for (std::size_t i = 0; i < recorded.size(); ++i)
        if (recorded[i] != current[i]) {
            out.push_back({"system order", recorded[i], "at " + std::to_string(i), "at " + std::to_string(*position(current, recorded[i]))});
            return;
        }
}

void diffBindings(const std::vector<Binding>& recorded, const std::vector<Binding>& current, std::vector<Mismatch>& out) {
    std::map<std::pair<std::string, std::string>, std::pair<const Binding*, const Binding*>> all;
    for (const auto& b : recorded) all[{b.kind, b.name}].first = &b;
    for (const auto& b : current) all[{b.kind, b.name}].second = &b;
    for (const auto& [key, pair] : all) {
        const auto& [r, c] = pair;
        if (r && c && r->value == c->value) continue;
        out.push_back({key.first, key.second, r ? r->value : "", c ? c->value : ""});
    }
}
}

// ---------------------------------------------------------------- origins

void hashValue(base::Hasher& h, const Origin& o) noexcept {
    // Where the source of a placed object stands is not part of the game: a release does not know it.
    h.text(o.scene).text(o.object).text(o.member).text(o.module).text(o.system).text(o.scene.empty() ? std::string_view(o.location) : std::string_view{}).u64(o.tick.value);
}

Status installOrigins(World& world) { return world.registerComponent<Origin>("core.Origin"); }

const Origin* originOf(const World& world, EntityHandle handle) { return world.find<Origin>(handle); }

std::vector<EntityHandle> instancesOf(const World& world, std::string_view object, std::string_view member) {
    std::vector<EntityHandle> out;
    const auto type = world.typeNamed("core.Origin");
    if (!type || !world.componentName<Origin>()) return out;
    for (const auto h : world.pool(*type)->handles()) {
        const auto* o = world.find<Origin>(h);
        if (o && o->object == object && (member.empty() || o->member == member)) out.push_back(h);
    }
    std::sort(out.begin(), out.end(), bySlot);
    return out;
}

// ---------------------------------------------------------------- digests

const Part* StateDigest::part(std::string_view name) const {
    for (const auto& p : parts)
        if (p.name == name) return &p;
    return nullptr;
}

StateDigest digest(const World& world) {
    StateDigest d;
    base::Hasher entities;
    world.hashEntities(entities);
    d.parts.push_back({"entities", world.size(), entities.value(), true});
    std::vector<EntityHandle> handles;
    for (std::uint32_t type = 0; type < world.typeCount(); ++type) {
        const auto* pool = world.pool(type);
        if (!pool) continue;
        Part p{pool->name(), pool->size(), 0, pool->hashable()};
        if (p.compared) {
            handles.assign(pool->handles().begin(), pool->handles().end());
            std::sort(handles.begin(), handles.end(), bySlot);
            base::Hasher h;
            for (const auto e : handles) {
                hashValue(h, e);
                pool->hashSlot(e.slot, h);
            }
            p.hash = h.value();
        }
        d.parts.push_back(std::move(p));
    }
    seal(d);
    return d;
}

StateDigest digest(const Simulation& simulation) {
    auto d = digest(simulation.world());
    const auto ticks = simulation.tick().value;
    d.tick = Tick{ticks ? ticks - 1 : 0};
    for (const auto& [name, random] : simulation.randoms()) {
        base::Hasher h;
        hashValue(h, random);
        d.parts.push_back({"random:" + name, std::size_t(random.draws()), h.value(), true});
    }
    for (const auto& [name, count, hash] : simulation.queuedEvents()) d.parts.push_back({"event:" + name, count, hash, true});
    seal(d);
    return d;
}

std::vector<PartDifference> compare(const StateDigest& expected, const StateDigest& actual) {
    std::map<std::string_view, std::pair<const Part*, const Part*>> all;
    for (const auto& p : expected.parts) all[p.name].first = &p;
    for (const auto& p : actual.parts) all[p.name].second = &p;
    std::vector<PartDifference> out;
    for (const auto& [name, pair] : all) {
        const auto& [e, a] = pair;
        if (e && a && *e == *a) continue;
        PartDifference d{std::string(name), {}, {}};
        if (e) d.expected = *e;
        if (a) d.actual = *a;
        out.push_back(std::move(d));
    }
    return out;
}

std::vector<EntityDifference> differences(const World& expected, const World& actual, std::string_view part, std::size_t limit,
                                          const FieldNames& names) {
    std::vector<EntityDifference> out;
    const auto slots = std::max(expected.slotCount(), actual.slotCount());
    if (part == "entities") {
        for (std::uint32_t slot = 0; slot < slots && out.size() < limit; ++slot) {
            const auto e = expected.live(slot), a = actual.live(slot);
            bool same = e.has_value() == a.has_value();
            if (same && e) {
                const auto pe = expected.parent(*e), pa = actual.parent(*a);
                same = e->generation == a->generation && pe.has_value() == pa.has_value() &&
                       (!pe || (pe->slot == pa->slot && pe->generation == pa->generation));
            }
            if (!same) out.push_back({"entities", e ? *e : *a, e.has_value(), a.has_value(), {}});
        }
        return out;
    }
    const auto te = expected.typeNamed(part), ta = actual.typeNamed(part);
    const auto* pe = te ? expected.pool(*te) : nullptr;
    const auto* pa = ta ? actual.pool(*ta) : nullptr;
    for (std::uint32_t slot = 0; slot < slots && out.size() < limit; ++slot) {
        const bool he = pe && pe->contains(slot), ha = pa && pa->contains(slot);
        if (!he && !ha) continue;
        const auto handle = he ? *expected.live(slot) : *actual.live(slot);
        EntityDifference d{std::string(part), handle, he, ha, {}};
        if (he != ha || expected.live(slot)->generation != actual.live(slot)->generation) {
            out.push_back(std::move(d));
            continue;
        }
        if (pe->stride() && pe->stride() == pa->stride()) {
            const double* x = expected.record(*te, *expected.live(slot));
            const double* y = actual.record(*ta, *actual.live(slot));
            for (std::size_t i = 0; i < pe->stride(); ++i) {
                base::Hasher hx, hy;
                hx.f64(x[i]);
                hy.f64(y[i]);
                if (hx.value() == hy.value()) continue;
                auto name = names ? names(part, i) : std::string{};
                d.fields.push_back({name.empty() ? "#" + std::to_string(i) : std::move(name), x[i], y[i]});
            }
            if (!d.fields.empty()) out.push_back(std::move(d));
        } else if (pe->hashable() && pa->hashable()) {
            base::Hasher hx, hy;
            pe->hashSlot(slot, hx);
            pa->hashSlot(slot, hy);
            if (hx.value() != hy.value() || pe->stride() != pa->stride()) out.push_back(std::move(d));
        }
    }
    return out;
}

// ---------------------------------------------------------------- recordings

std::string encode(const Recording& r) {
    std::string out = "haniya-replay 1\n";
    out += "contract " + std::to_string(r.contract) + "\n";
    out += "dt " + number(r.dt) + "\n";
    out += "seed " + std::to_string(r.seed) + "\n";
    out += "ticks " + std::to_string(r.ticks) + "\n";
    for (const auto& s : r.systems) out += "system " + escape(s) + "\n";
    for (const auto& b : r.bindings) out += "binding " + escape(b.kind) + " " + escape(b.name) + " " + escape(b.value) + "\n";
    for (const auto& i : r.inputs) out += "input " + std::to_string(i.tick.value) + " " + escape(i.action) + " " + number(i.value) + "\n";
    for (const auto& c : r.changes)
        out += "change " + std::to_string(c.tick.value) + " " + escape(c.binding.kind) + " " + escape(c.binding.name) + " " +
               escape(c.binding.value) + "\n";
    for (const auto& d : r.digests) {
        out += "digest " + std::to_string(d.tick.value) + " " + base::hex(d.total) + " " + std::to_string(d.parts.size()) + "\n";
        for (const auto& p : d.parts)
            out += "part " + escape(p.name) + " " + std::to_string(p.count) + " " + (p.compared ? base::hex(p.hash) : "-") + "\n";
    }
    return out;
}

Result<Recording> decode(std::string_view text) {
    Recording r;
    std::size_t lineNumber = 0, partsLeft = 0;
    bool header = false;
    auto fail = [&](std::string message) { return Error{ErrorCode::InvalidValue, "replay:" + std::to_string(lineNumber), std::move(message)}; };
    while (!text.empty()) {
        const auto end = text.find('\n');
        const auto line = text.substr(0, end);
        text = end == std::string_view::npos ? std::string_view{} : text.substr(end + 1);
        ++lineNumber;
        if (line.empty()) continue;
        const auto t = split(line);
        const auto& key = t[0];
        if (!header) {
            if (line != "haniya-replay 1") return fail("expected 'haniya-replay 1'");
            header = true;
            continue;
        }
        if (partsLeft && key != "part") return fail("digest expects " + std::to_string(partsLeft) + " more part lines");
        auto expect = [&](std::size_t n) { return t.size() == n; };
        if (key == "contract" && expect(2)) {
            const auto v = parse<unsigned>(t[1]);
            if (!v) return fail("contract: expected an unsigned number");
            r.contract = *v;
        } else if (key == "dt" && expect(2)) {
            const auto v = parse<float>(t[1]);
            if (!v || !(*v > 0)) return fail("dt: expected a positive number");
            r.dt = *v;
        } else if ((key == "seed" || key == "ticks") && expect(2)) {
            const auto v = parse<std::uint64_t>(t[1]);
            if (!v) return fail(std::string(key) + ": expected an unsigned number");
            (key == "seed" ? r.seed : r.ticks) = *v;
        } else if (key == "system" && expect(2)) {
            const auto v = unescape(t[1]);
            if (!v) return fail("system: bad escape");
            r.systems.push_back(*v);
        } else if (key == "binding" && expect(4)) {
            const auto kind = unescape(t[1]), name = unescape(t[2]), value = unescape(t[3]);
            if (!kind || !name || !value) return fail("binding: bad escape");
            r.bindings.push_back({*kind, *name, *value});
        } else if (key == "input" && expect(4)) {
            const auto tick = parse<std::uint64_t>(t[1]);
            const auto action = unescape(t[2]);
            const auto value = parse<float>(t[3]);
            if (!tick || !action || !value) return fail("input: expected tick, action and value");
            if (!r.inputs.empty() && tick < r.inputs.back().tick.value) return fail("input: ticks must not decrease");
            r.inputs.push_back({Tick{*tick}, *action, *value});
        } else if (key == "change" && expect(5)) {
            const auto tick = parse<std::uint64_t>(t[1]);
            const auto kind = unescape(t[2]), name = unescape(t[3]), value = unescape(t[4]);
            if (!tick || !kind || !name || !value) return fail("change: expected tick, kind, name and value");
            if (!r.changes.empty() && *tick < r.changes.back().tick.value) return fail("change: ticks must not decrease");
            r.changes.push_back({Tick{*tick}, {*kind, *name, *value}});
        } else if (key == "digest" && expect(4)) {
            const auto tick = parse<std::uint64_t>(t[1]);
            const auto total = parse<std::uint64_t>(t[2], 16);
            const auto count = parse<std::size_t>(t[3]);
            if (!tick || !total || !count) return fail("digest: expected tick, total and part count");
            if (!r.digests.empty() && *tick <= r.digests.back().tick.value) return fail("digest: ticks must increase");
            r.digests.push_back({Tick{*tick}, *total, {}});
            partsLeft = *count;
        } else if (key == "part" && expect(4)) {
            if (!partsLeft) return fail("part outside a digest");
            const auto name = unescape(t[1]);
            const auto count = parse<std::size_t>(t[2]);
            const bool compared = t[3] != "-";
            const auto hash = compared ? parse<std::uint64_t>(t[3], 16) : std::optional<std::uint64_t>(0);
            if (!name || !count || !hash) return fail("part: expected name, count and hash");
            r.digests.back().parts.push_back({*name, *count, *hash, compared});
            --partsLeft;
        } else {
            return fail("unknown or malformed line '" + std::string(line.substr(0, 40)) + "'");
        }
    }
    if (!header) return fail("empty recording");
    if (partsLeft) return fail("recording ends inside a digest");
    std::sort(r.bindings.begin(), r.bindings.end());
    return r;
}

Recorder::Recorder(const Simulation& simulation, std::uint64_t every) : simulation_(&simulation), every_(std::max<std::uint64_t>(every, 1)) {
    recording_.contract = base::contractVersion();
    recording_.systems = simulation.order();
}

void Recorder::capture() {
    const auto ticks = simulation_->tick().value;
    if (!ticks || (ticks - 1) % every_) return;
    if (!recording_.digests.empty() && recording_.digests.back().tick.value == ticks - 1) return;
    recording_.digests.push_back(digest(*simulation_));
}

void Recorder::change(Binding binding) { change(simulation_->tick(), std::move(binding)); }
void Recorder::change(Tick tick, Binding binding) { recording_.changes.push_back({tick, std::move(binding)}); }

Recording Recorder::finish(std::vector<Binding> bindings) const {
    Recording r = recording_;
    r.dt = simulation_->dt();
    r.seed = simulation_->seed();
    r.ticks = simulation_->tick().value;
    const auto applied = simulation_->actions().applied();
    r.inputs.assign(applied.begin(), applied.end());
    if (r.ticks && (r.digests.empty() || r.digests.back().tick.value != r.ticks - 1)) r.digests.push_back(digest(*simulation_));
    std::sort(bindings.begin(), bindings.end());
    r.bindings = std::move(bindings);
    return r;
}

// ---------------------------------------------------------------- replay

Result<Playback> Playback::start(std::shared_ptr<const Recording> from, Simulation& simulation, ApplyChange apply) {
    const auto& recording = *from;
    if (!simulation.started()) return Error{ErrorCode::Locked, "replay", "start the simulation before replaying"};
    if (simulation.tick().value != 0) return Error{ErrorCode::Locked, "replay", "replay needs a simulation that has not stepped"};
    if (!recording.changes.empty() && !apply)
        return Error{ErrorCode::InvalidValue, "replay.changes",
                     "the recording changes " + recording.changes.front().binding.name + " before tick " +
                         std::to_string(recording.changes.front().tick.value) + "; pass a handler that applies it"};
    Playback out;
    auto& mismatches = out.report_.mismatches;
    if (recording.contract != base::contractVersion())
        mismatches.push_back({"contract", "", std::to_string(recording.contract), std::to_string(base::contractVersion())});
    if (recording.dt != simulation.dt()) mismatches.push_back({"dt", "", number(recording.dt), number(simulation.dt())});
    diffSystems(recording.systems, simulation.order(), mismatches);
    if (auto error = simulation.seed(recording.seed)) return *error;
    for (const auto& input : recording.inputs)
        if (auto error = simulation.actions().queue(input.tick, input.action, input.value))
            return Error{error->code, "replay.inputs", error->message};
    out.recording_ = std::move(from);
    out.simulation_ = &simulation;
    out.apply_ = std::move(apply);
    return out;
}

bool Playback::over() const noexcept { return report_.error || simulation_->tick().value >= recording_->ticks; }

bool Playback::before() {
    const auto& changes = recording_->changes;
    for (; change_ < changes.size() && changes[change_].tick == simulation_->tick(); ++change_) {
        const auto& c = changes[change_];
        auto applied = apply_(c);
        if (auto* error = std::get_if<Error>(&applied)) {
            failed({error->code, "replay.changes." + c.binding.name, "tick " + std::to_string(c.tick.value) + ": " + error->message});
            return false;
        }
        const auto& b = std::get<Binding>(applied);
        if (b.value != c.binding.value || b.kind != c.binding.kind || b.name != c.binding.name)
            report_.mismatches.push_back({"change", c.binding.name + "@" + std::to_string(c.tick.value), c.binding.value, b.value});
    }
    return true;
}

void Playback::after() {
    const auto& digests = recording_->digests;
    const auto done = simulation_->tick().value - 1;
    if (report_.divergedAt || digest_ >= digests.size() || digests[digest_].tick.value != done) return;
    const auto now = digest(*simulation_);
    ++report_.compared;
    if (now.total != digests[digest_].total) {
        report_.divergedAt = Tick{done};
        report_.parts = compare(digests[digest_], now);
    }
    ++digest_;
}

ReplayReport Playback::finish(std::vector<Binding> current) const {
    auto report = report_;
    std::sort(current.begin(), current.end());
    diffBindings(recording_->bindings, current, report.mismatches);
    return report;
}

Result<ReplayReport> replay(const Recording& recording, Simulation& simulation, const std::function<std::vector<Binding>()>& bindings,
                            const ApplyChange& apply, const std::function<Status()>& afterStep) {
    auto started = Playback::start({std::shared_ptr<const Recording>(), &recording}, simulation, apply);
    if (auto* error = std::get_if<Error>(&started)) return *error;
    auto& playback = std::get<Playback>(started);
    while (!playback.over() && !playback.differs()) {
        if (!playback.before()) break;
        auto step = simulation.step();
        auto error = std::holds_alternative<Error>(step) ? Status(std::get<Error>(step)) : afterStep ? afterStep() : Status{};
        if (error) playback.failed(std::move(*error));
        else playback.after();
    }
    return bindings ? playback.finish(bindings()) : playback.finish();
}

// ---------------------------------------------------------------- comparing two runs

Result<std::optional<Divergence>> compareRuns(Simulation& expected, Simulation& actual, std::span<const ActionInput> inputs,
                                              std::uint64_t ticks, const FieldNames& names) {
    for (auto* s : {&expected, &actual}) {
        if (!s->started()) return Error{ErrorCode::Locked, "compare", "start both simulations first"};
        if (s->tick().value != 0) return Error{ErrorCode::Locked, "compare", "both simulations must be unstepped"};
    }
    if (auto error = actual.seed(expected.seed())) return *error;
    for (const auto& input : inputs)
        for (auto* s : {&expected, &actual})
            if (auto error = s->actions().queue(input.tick, input.action, input.value))
                return Error{error->code, "compare.inputs", error->message};
    using Trace = std::vector<std::pair<std::string, StateDigest>>;
    Trace te, ta;
    expected.observeSystems([&](const System& s) { te.emplace_back(s.name, digest(expected)); });
    actual.observeSystems([&](const System& s) { ta.emplace_back(s.name, digest(actual)); });
    struct Detach {
        Simulation &a, &b;
        ~Detach() {
            a.observeSystems({});
            b.observeSystems({});
        }
    } detach{expected, actual};

    for (std::uint64_t t = 0; t < ticks; ++t) {
        te.clear();
        ta.clear();
        auto re = expected.step();
        auto ra = actual.step();
        const auto* ee = std::get_if<Error>(&re);
        const auto* ea = std::get_if<Error>(&ra);
        Divergence d;
        d.tick = Tick{t};
        if (ee || ea) {
            if (ee && ea && ee->path == ea->path && ee->message == ea->message) return *ee;
            d.system = "halt: " + (ee ? "expected " + ee->path + ": " + ee->message : "") + (ee && ea ? "; " : "") +
                       (ea ? "actual " + ea->path + ": " + ea->message : "");
            return std::optional<Divergence>(std::move(d));
        }
        const auto common = std::min(te.size(), ta.size());
        for (std::size_t i = 0; i < common && d.system.empty(); ++i) {
            if (te[i].first != ta[i].first) d.system = "systems";
            else if (te[i].second.total != ta[i].second.total) d.system = te[i].first;
            if (!d.system.empty()) d.parts = compare(te[i].second, ta[i].second);
        }
        if (d.system.empty() && te.size() != ta.size()) d.system = "systems";
        const auto end = compare(digest(expected), digest(actual));
        if (d.system.empty() && !end.empty()) {
            d.system = "commit";
            d.parts = end;
        }
        if (d.system.empty()) continue;
        // Entity detail is taken at the end of the tick: the state between systems is gone.
        for (const auto& p : d.parts.empty() ? end : d.parts) {
            if (p.name.starts_with("random:") || p.name.starts_with("event:")) continue;
            auto found = differences(expected.world(), actual.world(), p.name, 8, names);
            d.entities.insert(d.entities.end(), std::make_move_iterator(found.begin()), std::make_move_iterator(found.end()));
        }
        return std::optional<Divergence>(std::move(d));
    }
    return std::optional<Divergence>{};
}
}
