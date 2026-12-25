#include <haniya/runtime/Packages.hpp>
#include "ManifestFields.hpp"
#include <haniya/ext_abi.h>
#include <haniya/import/Import.hpp>
#include <array>
#include <charconv>

namespace haniya::runtime {
namespace fs = std::filesystem;
namespace {
using Json = nlohmann::json;
using Version = std::array<std::uint32_t, 3>;
constexpr const char* fileName = "package.haniya";

// "1.2" gives two numbers. None when it is anything else.
std::size_t numbersOf(std::string_view text, Version& out) {
    std::size_t count = 0;
    for (const char* at = text.data(), *const end = at + text.size(); count < 3;) {
        const auto [next, wrong] = std::from_chars(at, end, out[count]);
        if (wrong != std::errc{}) return 0;
        ++count;
        if (next == end) return count;
        if (*next != '.') return 0;
        at = next + 1;
    }
    return 0;
}

struct Range { Version from{}, below{UINT32_MAX, UINT32_MAX, UINT32_MAX}; };
std::optional<Range> rangeOf(std::string_view text) {
    if (text == "*") return Range{};
    char kind = 0;
    if (text.starts_with(">=")) kind = '>', text.remove_prefix(2);
    else if (text.starts_with('^') || text.starts_with('~')) kind = text[0], text.remove_prefix(1);
    Range out;
    const auto count = numbersOf(text, out.from);
    if (!count) return {};
    if (kind == '>') return out;
    // The number that goes up by one is where the range ends; "^0.2" ends at 0.3, since anything may change before 1.0.
    std::size_t last = count - 1;
    if (kind == '~') last = std::min<std::size_t>(last, 1);
    if (kind == '^') for (last = 0; last + 1 < count && !out.from[last];) ++last;
    out.below = {};
    std::copy_n(out.from.begin(), last + 1, out.below.begin());
    ++out.below[last];
    return out;
}

bool isPackageName(std::string_view name) {
    if (name.starts_with('@')) {
        const auto slash = name.find('/');
        return slash != name.npos && slash > 1 && name.find('/', slash + 1) == name.npos && name.find('@', 1) == name.npos && isPackageName(name.substr(1, slash - 1)) && isPackageName(name.substr(slash + 1));
    }
    return !name.empty() && name.front() != '.' && std::ranges::all_of(name, [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.'; });
}

Result<Package> readPackage(const fs::path& folder) {
    const auto file = folder / fileName;
    auto text = readTextFile(file);
    if (auto* error = std::get_if<Error>(&text)) return *error;
    const auto doc = Json::parse(std::get<std::string>(text), nullptr, false);
    const auto wrong = [&](const std::string& field, std::string what, ErrorCode code = ErrorCode::InvalidValue) {
        return Error{code, base::pathText(file) + (field.empty() ? "" : ": " + field), std::move(what)};
    };
    if (!doc.is_object()) return wrong("", "is no JSON object", ErrorCode::Corrupt);
    if (auto error = onlyKnown(doc, "", {"format", "name", "version", "summary", "use", "abi", "library", "entry", "dependencies", "license", "licenses"}))
        return wrong(error->path, error->message, error->code);
    if (doc.value("format", Json()) != 1) return wrong("format", "expected 1", ErrorCode::Unsupported);
    Package out;
    out.folder = folder;
    for (const auto& [key, to] : {std::pair{"name", &out.name}, std::pair{"version", &out.version}, std::pair{"summary", &out.summary}, std::pair{"license", &out.license}}) {
        if (!doc.contains(key) || !doc.at(key).is_string() || doc.at(key).get<std::string>().empty()) return wrong(key, "a text is needed");
        *to = doc.at(key).get<std::string>();
    }
    if (!isPackageName(out.name) || out.name == "@haniya/engine") return wrong("name", "expected small letters, digits, - _ and ., such as \"my-kit\" or \"@me/my-kit\"");
    if (Version v; numbersOf(out.version, v) != 3) return wrong("version", "expected three numbers, such as \"1.0.0\"");
    const auto use = doc.value("use", Json());
    if (use != "runtime" && use != "build") return wrong("use", "expected \"runtime\", for what games need while they run, or \"build\", for what only makes static content");
    out.use = use == "build" ? Package::Use::Build : Package::Use::Runtime;
    for (const auto& [key, to] : {std::pair{"library", &out.library}, std::pair{"entry", &out.entry}}) {
        auto path = requireRelPath(doc, key, "", false);
        if (auto* error = std::get_if<Error>(&path)) return wrong(key, error->message, error->code);
        *to = std::get<std::string>(std::move(path));
    }
    if (out.library.empty() && out.entry.empty()) return wrong("", "has neither a library nor an entry");
    if (!out.entry.empty() && (!out.entry.ends_with(".ts") || out.entry.find('/') == out.entry.npos)) return wrong("entry", "expected a .ts file in a folder of its own, such as \"src/index.ts\"");
    if (!out.library.empty()) {
        if (!doc.contains("abi") || !doc.at("abi").is_number_integer()) return wrong("abi", "a library needs the HANIYA_EXT_ABI_VERSION that it is built with");
        if (const auto abi = doc.at("abi").get<std::int64_t>(); abi != HANIYA_EXT_ABI_VERSION)
            return wrong("abi", "is " + std::to_string(abi) + ", but this engine has " + std::to_string(HANIYA_EXT_ABI_VERSION) + "; get the package for this engine, or build it again with its headers", ErrorCode::Unsupported);
    }
    if (doc.contains("licenses")) {
        if (!doc.at("licenses").is_array()) return wrong("licenses", "expected a list of files");
        for (const auto& each : doc.at("licenses")) {
            if (!each.is_string() || !isCleanRelativePath(each.get<std::string>())) return wrong("licenses", "expected files below the folder of the package");
            out.licenses.push_back(each.get<std::string>());
        }
    }
    std::error_code ec;
    if (out.licenses.empty()) return wrong("licenses", "name at least one file with the text of the license; it comes with every game that uses the package");
    for (const auto& each : out.licenses) if (!fs::is_regular_file(folder / base::pathOf(each), ec)) return wrong("licenses", each + " does not exist", ErrorCode::MissingInput);
    if (!out.entry.empty() && !fs::is_regular_file(folder / base::pathOf(out.entry), ec)) return wrong("entry", out.entry + " does not exist", ErrorCode::MissingInput);
    if (doc.contains("dependencies")) {
        if (!doc.at("dependencies").is_object()) return wrong("dependencies", "expected names with versions, such as {\"@haniya/physics-jolt\": \"^1.0\"}");
        for (const auto& [name, range] : doc.at("dependencies").items()) {
            if (!range.is_string() || !isRange(range.get<std::string>())) return wrong("dependencies." + name, "expected a version such as \"^1.2\", \"1\" or \"*\"");
            out.dependencies[name] = range.get<std::string>();
        }
    }
    return out;
}

using Status = std::optional<Error>;
class Resolving {
public:
    Resolving(const fs::path& project, const fs::path& engine) : own_(project / "Packages"), engine_(engine), found_(packagesIn(own_)) {
        found_.merge(packagesIn(engine));  // What is there already stays.
    }
    Status add(const std::string& name, const std::string& range, const std::string& who) {
        wanted_[name].emplace_back(who, range);
        if (const auto at = std::ranges::find(path_, name); at != path_.end()) {
            std::string circle;
            for (auto it = at; it != path_.end(); ++it) circle += *it + " -> ";
            return Error{ErrorCode::Conflict, "packages", "they need each other in a circle: " + circle + name};
        }
        if (std::ranges::any_of(out, [&](const auto& p) { return p.name == name; })) return {};
        const auto it = found_.find(name);
        if (it == found_.end()) return missing(name, who);
        if (auto* error = std::get_if<Error>(&it->second)) return *error;
        const auto& package = std::get<Package>(it->second);
        path_.push_back(name);
        for (const auto& [other, versions] : package.dependencies) {
            if (auto error = add(other, versions, name + " " + package.version)) return error;
            const auto needed = std::ranges::find(out, other, &Package::name);
            if (package.use == Package::Use::Runtime && needed != out.end() && needed->use == Package::Use::Build)
                return Error{ErrorCode::Conflict, "packages." + name, "is needed while games run, but depends on " + other + ", which only builds have"};
        }
        path_.pop_back();
        out.push_back(package);
        return {};
    }
    Status versions() const {
        for (const auto& package : out) {
            const auto& wants = wanted_.at(package.name);
            if (std::ranges::all_of(wants, [&](const auto& w) { return inRange(package.version, w.second); })) continue;
            std::string all;
            for (const auto& [who, range] : wants) all += (all.empty() ? "" : ", ") + who + " wants " + range;
            return Error{ErrorCode::Conflict, "packages." + package.name, "is " + package.version + " in " + base::pathText(package.folder) + ", but " + all};
        }
        return {};
    }
    std::vector<Package> out;

private:
    Error missing(const std::string& name, const std::string& who) const {
        std::string all, broken;
        for (const auto& [each, package] : found_) {
            if (auto* error = std::get_if<Error>(&package)) broken += "; " + error->path + ": " + error->message;
            else all += (all.empty() ? "" : ", ") + each;
        }
        return {ErrorCode::MissingInput, "packages." + name, "there is no such package, which " + who + " wants. " + (all.empty() ? "There are none" : "There are " + all) + ", from " +
                base::pathText(own_) + " and " + base::pathText(engine_) + broken};
    }
    fs::path own_, engine_;
    std::map<std::string, Result<Package>> found_;
    std::map<std::string, std::vector<std::pair<std::string, std::string>>> wanted_;  // By whom, and which.
    std::vector<std::string> path_;
};
}  // namespace

std::string Package::modules() const { return "packages/" + name + "/"; }
std::string Package::module() const { return modules() + entry.substr(entry.rfind('/') + 1, entry.size() - entry.rfind('/') - 4) + ".js"; }

bool isRange(std::string_view range) { return rangeOf(range).has_value(); }
bool inRange(std::string_view version, std::string_view range) {
    Version v{};
    const auto allowed = rangeOf(range);
    return numbersOf(version, v) == 3 && allowed && v >= allowed->from && v < allowed->below;
}

fs::path enginePackages() { return importers::programFolder() / "packages"; }

std::map<std::string, Result<Package>> packagesIn(const fs::path& folder) {
    std::map<std::string, Result<Package>> out;
    std::error_code ec;
    for (const auto& entry : fs::directory_iterator(folder, ec)) {
        if (!fs::is_regular_file(entry.path() / fileName, ec)) continue;
        auto package = readPackage(entry.path());
        const auto* good = std::get_if<Package>(&package);
        const auto name = good ? good->name : base::pathText(entry.path());
        if (const auto other = out.find(name); other != out.end()) {
            other->second = Error{ErrorCode::Conflict, "packages." + name, "two folders in " + base::pathText(folder) + " hold it"};
            continue;
        }
        out.emplace(name, std::move(package));
    }
    return out;
}

Result<std::vector<Package>> resolvePackages(const fs::path& project, const std::map<std::string, std::string>& wanted, const fs::path& engine) {
    if (wanted.empty()) return std::vector<Package>{};
    Resolving all(project, engine);
    for (const auto& [name, range] : wanted) if (auto error = all.add(name, range, "project.haniya")) return *error;
    if (auto error = all.versions()) return *error;
    return std::move(all.out);
}
}  // namespace haniya::runtime
