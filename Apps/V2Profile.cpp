// The profile operation: where each frame's time goes, on the CPU by stage, system and script part, and on the GPU by pass.
#include "ProcessMemory.hpp"
#include "V2Host.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <numeric>

namespace haniya {
namespace {
using Json = nlohmann::json;
using Clock = std::chrono::steady_clock;

double since(Clock::time_point start) { return std::chrono::duration<double, std::milli>(Clock::now() - start).count(); }
double rounded(double v) { return std::round(v * 1000) / 1000; }
std::string shown(double ms) {
    char out[32];
    std::snprintf(out, sizeof out, "%.2f ms", ms);
    return out;
}

// One column of the frame table; frames it did not run in count 0.
struct Series {
    std::string name, kind, source;
    std::vector<double> values;
    double average() const { return values.empty() ? 0 : std::accumulate(values.begin(), values.end(), 0.0) / double(values.size()); }
    Json json(double total) const {
        auto sorted = values;
        std::sort(sorted.begin(), sorted.end());
        const auto at = [&](double part) { return sorted.empty() ? 0 : sorted[std::size_t(part * double(sorted.size() - 1))]; };
        Json out = {{"averageMs", rounded(average())}, {"medianMs", rounded(at(.5))}, {"p95Ms", rounded(at(.95))}, {"worstMs", rounded(at(1))}};
        if (!name.empty()) out["name"] = name;
        if (!source.empty()) out["source"] = source;
        if (total > 0) out["share"] = rounded(average() / total);
        return out;
    }
};

class Table {
public:
    explicit Table(std::size_t frames) : frames_(frames) {}
    void add(std::size_t frame, const std::string& kind, const std::string& name, double value) {
        for (auto& s : series_)
            if (s.kind == kind && s.name == name) {
                s.values[frame] += value;
                return;
            }
        auto& s = series_.emplace_back(Series{name, kind, {}, std::vector<double>(frames_)});
        s.values[frame] = value;
    }
    std::vector<Series>& all() { return series_; }
    // Slowest first.
    std::vector<const Series*> of(std::string_view kind) const {
        std::vector<const Series*> out;
        for (const auto& s : series_)
            if (s.kind == kind) out.push_back(&s);
        std::stable_sort(out.begin(), out.end(), [](const auto* a, const auto* b) { return a->average() > b->average(); });
        return out;
    }

private:
    std::size_t frames_;
    std::vector<Series> series_;
};
}  // namespace

Json V2Host::profile(const Json& op) {
    if (!measuring) throw std::runtime_error("profile: this device was made without timing");
    const auto count = op.value("steps", std::uint64_t{120}), warmup = op.value("warmup", std::uint64_t{0});
    if (!count) throw std::invalid_argument("profile.steps must be at least 1");

    Table table(count);
    std::size_t row = 0;
    bool on = false;
    Json frames = {{"columns", {"step", "cpuMs", "gpuMs", "draws", "dispatches", "triangles", "instances", "processBytes", "gpuBytes", "scriptBytes"}}, {"rows", Json::array()}};
    double partsOfScripts = 0;
    auto& simulation = session->simulation();
    simulation.timeSystems([&](const world::System& system, double ms) {
        if (on) table.add(row, "system", system.name, ms);
        partsOfScripts += ms;
    });
    onPart = [&](std::string_view system, std::string_view part, double ms) {
        if (on) table.add(row, "part", std::string(system) + " / " + std::string(part), ms);
    };
    struct Off {
        V2Host& host;
        ~Off() {
            host.session->simulation().timeSystems({});
            host.onPart = {};
        }
    } off{*this};

    renderer::Stats last;
    std::uint64_t lost = 0;
    for (std::uint64_t i = 0; i < warmup + count && !quit(); ++i) {
        on = i >= warmup;
        row = on ? std::size_t(i - warmup) : 0;
        partsOfScripts = 0;
        const auto tick = simulation.tick().value;
        const auto start = Clock::now();
        step();
        const double stepMs = since(start);
        const auto extracting = Clock::now();
        auto frame = v2host::require(session->extract(++sequence, 1));
        const double extractMs = since(extracting);
        observation->setEnvironment(skyShader_, fogShader_, timeAt(1));
        auto drawn = v2host::require(observation->measure(*frame));
        if (!on) continue;
        ++lost;
        table.add(row, "stage", "game step without its systems", std::max(0.0, stepMs - partsOfScripts));
        table.add(row, "stage", "collecting what to draw", extractMs);
        table.add(row, "stage", "recording and submitting draws", drawn.recordMs);
        for (const auto& pass : drawn.passes) table.add(row, "pass", pass.name, pass.milliseconds);
        const double cpu = stepMs + extractMs + drawn.recordMs;
        table.add(row, "total", "cpu", cpu);
        table.add(row, "total", "gpu", drawn.gpuMs);
        const auto& s = drawn.stats;
        frames["rows"].push_back({tick, rounded(cpu), rounded(drawn.gpuMs), s.drawCalls, s.dispatches, s.inputTriangles, s.instances,
                                  processMemory(), gpuBytes(), session->host().scriptBytes()});
        last = std::move(drawn.stats);
    }
    image = {};
    const auto ran = std::size_t(lost);
    if (!ran) throw std::runtime_error("profile: the game quit before the first measured step");
    for (auto& s : table.all()) s.values.resize(ran);

    const auto systems = session->host().systems();
    for (auto& s : table.all()) {
        if (s.kind != "system") continue;
        const auto it = std::find_if(systems.begin(), systems.end(), [&](const auto& d) { return d.name == s.name; });
        s.source = it == systems.end() ? "native code" : it->location;
    }
    const auto* cpu = table.of("total").front();
    const auto* gpu = cpu;
    for (const auto* s : table.of("total")) (s->name == "cpu" ? cpu : gpu) = s;
    const double cpuMs = cpu->average(), gpuMs = gpu->average(), budget = 1000.0 / session->manifest().tickHz;
    const auto list = [&](const char* kind, double total) {
        Json out = Json::array();
        for (const auto* s : table.of(kind)) out.push_back(s->json(total));
        return out;
    };
    // The time of every part per frame, with the same rows as frames.
    Json detail = {{"columns", Json::array()}, {"rows", Json::array()}};
    std::vector<const Series*> columns;
    for (const char* kind : {"system", "part", "stage", "pass"})
        for (const auto* s : table.of(kind)) {
            columns.push_back(s);
            detail["columns"].push_back(std::string(kind) + ": " + s->name);
        }
    for (std::size_t f = 0; f < ran; ++f) {
        Json values = Json::array();
        for (const auto* s : columns) values.push_back(rounded(s->values[f]));
        detail["rows"].push_back(std::move(values));
    }

    // In words, for whoever has to fix it.
    Json findings = Json::array();
    const auto verdict = [&](const char* what, double ms) {
        findings.push_back(std::string(what) + ": " + shown(ms) + " per frame of the " + shown(budget) + " that " + std::to_string(session->manifest().tickHz) +
                           " steps per second allow" + (ms > budget ? ", too slow" : ""));
    };
    verdict("CPU", cpuMs);
    std::vector<const Series*> cpuParts = table.of("system");
    const auto stages = table.of("stage");
    cpuParts.insert(cpuParts.end(), stages.begin(), stages.end());
    std::stable_sort(cpuParts.begin(), cpuParts.end(), [](const auto* a, const auto* b) { return a->average() > b->average(); });
    if (!cpuParts.empty()) {
        const auto& s = *cpuParts.front();
        auto line = "slowest on the CPU: " + s.kind + " " + s.name + (s.source.empty() ? "" : " (" + s.source + ")") + ", " + shown(s.average()) + " of " + shown(cpuMs);
        for (const auto* part : table.of("part"))
            if (part->name.starts_with(s.name + " / ")) {
                line += ", most of it measured as '" + part->name.substr(s.name.size() + 3) + "' with " + shown(part->average());
                break;
            }
        findings.push_back(line);
    }
    if (const auto compiled = session->host().compiled(); compiled.stopped)
        findings.push_back("a script replaced something built in, such as Math.sin: " + std::to_string(compiled.stopped) + " compiled functions run interpreted since");
    verdict("GPU", gpuMs);
    if (const auto passes = table.of("pass"); !passes.empty())
        findings.push_back("slowest on the GPU: pass " + passes.front()->name + ", " + shown(passes.front()->average()) + " of " + shown(gpuMs));
    const auto& rows = frames["rows"];
    const auto grown = [&](int column) { return rows.back()[column].get<double>() - rows.front()[column].get<double>(); };
    return {{"device", device->adapter().name}, {"viewport", {width, height}}, {"steps", ran}, {"budgetMs", rounded(budget)}, {"findings", std::move(findings)},
            {"cpu", cpu->json(0)}, {"gpu", gpu->json(0)},
            {"systems", list("system", cpuMs)}, {"parts", list("part", cpuMs)}, {"stages", list("stage", cpuMs)}, {"passes", list("pass", gpuMs)},
            {"draws", {{"calls", last.drawCalls}, {"dispatches", last.dispatches}, {"triangles", last.inputTriangles}, {"instances", last.instances}}},
            {"memory", {{"processBytes", rows.back()[7]}, {"gpuBytes", rows.back()[8]}, {"scriptBytes", rows.back()[9]},
                        {"grown", {{"processBytes", grown(7)}, {"gpuBytes", grown(8)}, {"scriptBytes", grown(9)}}}}},
            {"frames", std::move(frames)}, {"detail", std::move(detail)}};
}
}  // namespace haniya
