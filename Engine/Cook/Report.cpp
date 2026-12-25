// What a build did, as JSON: whole for the next build, and as much as was asked for on the way out.
#include "Internal.hpp"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cmath>
#include <set>
#include <sstream>

namespace haniya::cook {
namespace {
using Json = nlohmann::json;
constexpr int format = 1;

Json errorJson(const Error& e) { return {{"code", base::codeName(e.code)}, {"path", e.path}, {"message", e.message}}; }
std::string utf8(const std::filesystem::path& path) {
    const auto text = path.generic_u8string();
    return {text.begin(), text.end()};
}
double rounded(double ms) { return std::round(ms * 100) / 100; }

Json nodeJson(const NodeReport& n) {
    const auto& o = n.outcome;
    Json inputs = Json::array();
    for (const auto& [name, value] : o.inputs) inputs.push_back({{"name", name}, {"value", value}});
    Json out{{"id", n.id}, {"kind", n.kind}, {"tool", n.tool}, {"version", n.version}, {"state", stateName(o.state)}, {"reused", o.state == State::Reused},
             {"key", o.key}, {"product", o.product}, {"bytes", o.bytes}, {"milliseconds", rounded(o.milliseconds)}, {"inputs", std::move(inputs)}};
    if (!n.place.empty()) out["place"] = n.place;
    if (!o.reason.empty()) out["reason"] = o.reason;
    if (!o.note.empty()) out["note"] = o.note;
    if (o.error) out["error"] = errorJson(*o.error);
    if (o.cacheError) out["notKept"] = errorJson(*o.cacheError);
    return out;
}
std::optional<Error> errorOf(const Json& j, const char* name) {
    if (!j.contains(name)) return {};
    const auto& e = j.at(name);
    const auto word = e.at("code").get<std::string>();
    int code = 0;
    while (ErrorCode(code) != ErrorCode::Unknown && base::codeName(ErrorCode(code)) != word) ++code;
    return Error{ErrorCode(code), e.at("path").get<std::string>(), e.at("message").get<std::string>()};
}
NodeReport nodeOf(const Json& j) {
    NodeReport n{j.at("id"), j.at("kind"), j.at("tool"), j.at("version"), j.value("place", ""), {}};
    auto& o = n.outcome;
    const auto state = j.at("state").get<std::string>();
    for (const auto each : {State::Reused, State::Built, State::Failed, State::Blocked, State::Cancelled})
        if (state == stateName(each)) o.state = each;
    o.key = j.at("key");
    o.product = j.at("product");
    o.bytes = j.at("bytes");
    o.milliseconds = j.at("milliseconds");
    for (const auto& input : j.at("inputs")) o.inputs.emplace_back(input.at("name"), input.at("value"));
    o.reason = j.value("reason", "");
    o.note = j.value("note", "");
    o.error = errorOf(j, "error");
    o.cacheError = errorOf(j, "notKept");
    return n;
}

Json valueJson(const schema::Value& value) { return Json::parse(runtime::valueText(value)); }
Json editJson(const runtime::EditState& e) {
    constexpr const char* states[]{"applied", "codeChanged", "gone"};
    Json out{{"object", e.name}, {"member", e.member}, {"field", e.field}, {"state", states[int(e.state)]}, {"byHand", valueJson(e.edited)}, {"codeBefore", valueJson(e.base)}};
    if (e.code) out["code"] = valueJson(*e.code);
    if (!e.location.empty()) out["source"] = e.location;
    if (!e.why.empty()) out["why"] = e.why;
    return out;
}

Json packageJson(const Packed& p) {
    auto out = Json::parse(checkedJson(p.checked));
    out["zip"] = utf8(p.zip), out["zipBytes"] = p.zipBytes;
    return out;
}

Json summary(const Report& r) {
    std::map<std::string, std::array<std::size_t, 2>> kinds;
    std::uint64_t bytes = 0;
    for (const auto& n : r.nodes) {
        ++kinds[n.kind][n.outcome.state == State::Reused ? 0 : 1];
        bytes += n.outcome.bytes;
    }
    Json byKind = Json::object();
    for (const auto& [kind, counts] : kinds) byKind[kind] = {{"reused", counts[0]}, {"other", counts[1]}};
    Json out{{"ok", !r.error && !r.cancelled}, {"project", r.project}, {"root", utf8(r.root)}, {"platform", r.platform}, {"quality", r.quality},
             {"milliseconds", rounded(r.milliseconds)},
             {"count", {{"nodes", r.nodes.size()}, {"reused", r.count(State::Reused)}, {"built", r.count(State::Built)}, {"failed", r.count(State::Failed)},
                        {"blocked", r.count(State::Blocked)}, {"cancelled", r.count(State::Cancelled)}}},
             {"kinds", std::move(byKind)}, {"productBytes", bytes},
             {"cache", {{"folder", utf8(r.cache)}, {"limitMiB", r.cacheMiB}, {"bytes", r.reclaimed.after}, {"removedFiles", r.reclaimed.files},
                        {"removedBytes", r.reclaimed.before - r.reclaimed.after}, {"inUseElsewhere", r.reclaimed.busy}}}};
    std::set<std::string> told;
    for (const auto& n : r.nodes)
        for (std::istringstream lines(n.outcome.note); !lines.eof();)
            if (std::string line; std::getline(lines, line) && !line.empty()) told.insert(std::move(line));
    if (!told.empty()) out["warnings"] = told;
    if (r.released) {
        const auto& d = *r.released;
        const auto counts = [](const auto& list) { return Json{{"static", list[0]}, {"load", list[1]}, {"dynamic", list[2]}}; };
        out["released"] = {{"folder", utf8(d.folder)}, {"map", utf8(d.map)}, {"files", d.files}, {"bytes", d.bytes}, {"decoders", d.decoders}, {"staticAssets", d.packed}, {"contentBytes", d.contentBytes},
                           {"removedModules", d.removedModules}, {"notes", d.notes}, {"onLoad", {{"generators", counts(d.work.generators)}, {"evaluated", counts(d.work.evaluated)}}}};
    }
    if (r.released) {
        out["released"]["shaders"] = r.released->shaders;
        out["released"]["scripts"] = r.released->compiler.empty() ? Json("interpreted") : Json{{"compiler", r.released->compiler}, {"compiledFunctions", r.released->compiledFunctions}, {"interpreted", r.released->interpreted}, {"bytes", r.released->scriptBytes}};
        if (!r.released->scenes.empty()) out["released"]["scenes"] = r.released->scenes;
        Json packages = Json::object();
        for (const auto& [name, version] : r.released->packages) packages[name] = version;
        if (!packages.empty()) out["released"]["packages"] = std::move(packages);
        if (r.released->package) out["released"]["package"] = packageJson(*r.released->package);
        // Every change by hand that the code does not agree with, and how many it does.
        Json edits = Json::array();
        std::size_t applied = 0;
        for (const auto& e : r.released->edits)
            if (e.state == runtime::EditState::State::Applied) ++applied;
            else edits.push_back(editJson(e));
        if (applied || !edits.empty()) out["released"]["byHand"] = {{"applied", applied}, {"differFromCode", std::move(edits)}};
        Json standing = Json::array();
        for (const auto& s : r.released->standing) standing.push_back({{"source", s.location}, {"count", s.count}});
        if (!standing.empty()) out["released"]["createdAtStartAndNeverChanged"] = std::move(standing);
    }
    if (r.cancelled) out["cancelled"] = true;
    if (r.error) out["error"] = errorJson(*r.error);
    if (!r.unbuilt.empty()) out["unbuilt"] = r.unbuilt;
    return out;
}
}  // namespace

std::string checkedJson(const Checked& c) {
    Json out{{"name", c.name}, {"program", c.program}, {"files", c.files}, {"bytes", c.bytes}, {"notes", c.notes}};
    if (c.ran) out["start"] = {{"readyMs", rounded(c.readyMs)}, {"firstPictureMs", rounded(c.firstPictureMs)}};
    return out.dump(-1, ' ', false, Json::error_handler_t::replace);
}

std::string reportJson(const Report& report, const std::string& which) {
    auto out = summary(report);
    out["nodes"] = Json::array();
    for (const auto& node : report.nodes)
        if (which == "all" || which == node.kind || which == node.id || (which == "changed" && node.outcome.state != State::Reused))
            out["nodes"].push_back(nodeJson(node));
    return out.dump(2, ' ', false, Json::error_handler_t::replace);
}

std::string writeReport(const Report& report) {
    auto out = summary(report);
    out["format"] = format;
    out["nodes"] = Json::array();
    for (const auto& node : report.nodes) out["nodes"].push_back(nodeJson(node));
    return out.dump(-1, ' ', false, Json::error_handler_t::replace);
}

std::optional<Report> readReport(const std::string& text) {
    const auto j = Json::parse(text, nullptr, false);
    if (!j.is_object() || j.value("format", 0) != format) return {};
    try {
        const auto root = j.at("root").get<std::string>(), cache = j.at("cache").at("folder").get<std::string>();
        Report out{j.at("project"), std::filesystem::path(std::u8string(root.begin(), root.end())), std::filesystem::path(std::u8string(cache.begin(), cache.end())),
                   j.at("platform"), j.at("quality"), j.at("cache").at("limitMiB")};
        for (const auto& node : j.at("nodes")) out.nodes.push_back(nodeOf(node));
        if (j.contains("unbuilt")) out.unbuilt = j.at("unbuilt").get<std::vector<std::string>>();
        out.milliseconds = j.at("milliseconds");
        out.error = errorOf(j, "error");
        out.cancelled = j.value("cancelled", false);
        return out;
    } catch (const Json::exception&) {
        return {};  // Of another version: the next build says "first build".
    }
}
}
