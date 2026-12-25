#include "Packages.hpp"
#include "Files.hpp"
#include <haniya/base/Paths.hpp>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <fstream>

namespace haniya::cook::packages {
namespace fs = std::filesystem;
namespace {
using Json = nlohmann::json;
constexpr const char* engine = "@haniya/engine";
constexpr const char* whole = "__whole";
constexpr std::string_view nodeModules[]{"assert", "async_hooks", "buffer", "child_process", "cluster", "console", "crypto", "dgram", "diagnostics_channel", "dns", "events", "fs", "http",
    "http2", "https", "inspector", "module", "net", "os", "path", "perf_hooks", "process", "punycode", "querystring", "readline", "repl", "stream", "string_decoder", "timers", "tls",
    "trace_events", "tty", "url", "util", "v8", "vm", "wasi", "worker_threads", "zlib"};

Error wrong(std::string text) { return {ErrorCode::InvalidValue, {}, std::move(text)}; }
bool isPackage(std::string_view name) { return name != engine && !name.starts_with('.') && !name.starts_with('/'); }
bool isName(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '$' || static_cast<unsigned char>(c) >= 128; }
std::string trimmed(std::string_view text) {
    const auto from = text.find_first_not_of(" \t\n"), to = text.find_last_not_of(" \t\n");
    return from == text.npos ? std::string{} : std::string(text.substr(from, to - from + 1));
}

// import a, { b as c } from "x";   import * as d from "x";   import "x";   export { e } from "x";   export * from "x";
struct Import {
    bool exports;
    std::size_t head, what, name, end;  // Where it starts, what follows the word, the name in its quotes, and what follows them.
    std::string clause;                 // Between the word and "from".
};
std::vector<Import> importsOf(const std::string& text) {
    std::vector<Import> out;
    for (std::size_t line = 0; line < text.size(); line = std::min(text.find('\n', line), text.size() - 1) + 1) {
        const auto word = std::string_view(text).substr(line, 6);
        if ((word != "import" && word != "export") || line + 6 >= text.size() || isName(text[line + 6]) || text[line + 6] == '(' || text[line + 6] == '.') continue;
        const auto quote = text.find_first_of("\"';", line + 6);
        if (quote == text.npos || text[quote] != '"') continue;
        const auto close = text.find('"', quote + 1);
        if (close == text.npos || text.compare(close, 2, "\";") != 0) continue;
        auto clause = trimmed(std::string_view(text).substr(line + 6, quote - line - 6));
        if (!clause.empty()) {  // `export const a = "b";` is none.
            if (!clause.ends_with("from") || (clause.size() > 4 && isName(clause[clause.size() - 5]))) continue;
            clause = trimmed(std::string_view(clause).substr(0, clause.size() - 4));
        } else if (word == "export") continue;
        out.push_back({word == "export", line, line + 6, quote + 1, close, std::move(clause)});
        line = close;
    }
    return out;
}

std::string fileOf(std::string name) {
    for (char& c : name) if (!isName(c) && c != '@' && c != '.' && c != '/' && c != '-') c = '_';
    if (name.ends_with(".js")) name.resize(name.size() - 3);
    return name + ".js";
}
std::string readAll(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    std::string text{std::istreambuf_iterator<char>(in), {}};
    std::erase(text, '\r');
    return text;
}
// "node_modules/@a/b" of "x/node_modules/@a/b/c.js": where the package that a file belongs to is.
std::string packageFolder(std::string path) {
    std::replace(path.begin(), path.end(), '\\', '/');
    const std::string_view mark = "node_modules/";
    const auto at = path.rfind(mark);
    if (at == path.npos) return {};
    auto end = path.find('/', at + mark.size());
    if (end != path.npos && path[at + mark.size()] == '@') end = path.find('/', end + 1);
    return end == path.npos ? std::string{} : path.substr(0, end);
}
std::string packageName(const std::string& path) { return path.substr(path.rfind("node_modules/") + 13); }

// What esbuild says, for someone who writes a game.
std::string explain(const std::string& errors, const fs::path& project) {
    std::vector<std::string> out;
    const auto add = [&](std::string line) { if (!line.empty() && std::find(out.begin(), out.end(), line) == out.end()) out.push_back(std::move(line)); };
    const std::string_view mark = "[ERROR] ", missing = "Could not resolve \"";
    for (auto at = errors.find(mark); at != errors.npos;) {
        const auto next = errors.find(mark, at + 1);
        const auto block = errors.substr(at + mark.size(), next == errors.npos ? next : errors.rfind('\n', next) - at - mark.size());
        at = next;
        const auto found = block.find(missing);
        if (found == block.npos) {
            add(trimmed(block));
            continue;
        }
        auto name = block.substr(found + missing.size());
        name.resize(std::min(name.find('"'), name.size()));
        if (name.starts_with("node:")) name.erase(0, 5);
        // The place is a line of its own: "    node_modules/a/index.js:1:30:"
        std::string owner;
        for (std::size_t line = block.find('\n'); line != block.npos && owner.empty(); line = block.find('\n', line + 1)) {
            const auto text = trimmed(std::string_view(block).substr(line + 1, block.find('\n', line + 1) - line - 1));
            if (text.ends_with(':')) owner = packageFolder(text);
        }
        if (!owner.empty()) owner = packageName(owner);
        const auto in = " (in " + shown(project) + ")";
        if (std::ranges::find(nodeModules, std::string_view(name).substr(0, name.find('/'))) != std::end(nodeModules))
            add((owner.empty() ? "the game" : "the package " + owner) + " needs \"" + name + "\", which only exists in Node.js; a game can use packages that only calculate");
        else if (!owner.empty()) add("the package " + owner + " needs the package \"" + name + "\", which is not installed; run: npm install" + in);
        else add("the package \"" + name + "\" is not installed; run: npm install " + name + in);
    }
    std::string text;
    for (const auto& line : out) text += (text.empty() ? "" : "\n") + line;
    return text.empty() ? errors : text;
}

std::string kindOf(const Json& license) {
    if (license.is_string()) return license;
    if (license.is_object()) return license.contains("type") ? kindOf(license.at("type")) : std::string{};
    std::string out;
    if (license.is_array()) for (const auto& each : license) out += (out.empty() ? "" : " or ") + kindOf(each);
    return out;
}
bool isLicense(std::string name) {
    std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return name.starts_with("license") || name.starts_with("licence") || name.starts_with("copying") || name.starts_with("notice");
}
// The text that has to come with the game, and the packages that say nothing about their license.
std::string licensesOf(std::vector<fs::path> folders, std::vector<std::string>& silent) {
    std::sort(folders.begin(), folders.end(), [](const auto& a, const auto& b) { return std::pair(a.filename(), a) < std::pair(b.filename(), b); });
    std::string out;
    for (const auto& each : folders) {
        const auto about = Json::parse(readAll(each / "package.json"), nullptr, false);
        const auto field = [&](const char* name) { return about.is_object() && about.contains(name) ? about.at(name) : Json(); };
        auto kind = kindOf(field("license"));
        if (kind.empty()) kind = kindOf(field("licenses"));
        std::vector<fs::path> texts;
        std::error_code ec;
        for (const auto& file : fs::directory_iterator(each, ec))
            if (file.is_regular_file(ec) && isLicense(base::pathText(file.path().filename()))) texts.push_back(file.path());
        std::sort(texts.begin(), texts.end());
        const auto text = [](const Json& j) { return j.is_string() ? j.get<std::string>() : std::string{}; };
        auto label = text(field("name"));
        if (label.empty()) label = base::pathText(each.filename());
        if (const auto version = text(field("version")); !version.empty()) label += " " + version;
        if (kind.empty() && texts.empty()) silent.push_back(label);
        const auto author = field("author");
        const auto name = author.is_object() && author.contains("name") ? text(author.at("name")) : text(author);
        if (!out.empty()) out += "\n\n" + std::string(80, '-') + "\n\n";
        out += label + "\nLicense: " + (kind.empty() ? "not stated" : kind);
        if (!name.empty()) out += "\nAuthor: " + name;
        if (const auto home = text(field("homepage")); !home.empty()) out += "\n" + home;
        for (const auto& file : texts) out += "\n\n" + trimmed(readAll(file));
    }
    return out + "\n";
}

// Esbuild looks for packages from the files that import them, so these stand below the project, and go again.
class Stubs {
public:
    explicit Stubs(const fs::path& project) : root_(project / ".haniya"), path_(root_ / "packages") {}
    ~Stubs() {
        std::error_code ec;
        fs::remove_all(path_, ec);
        fs::remove(root_, ec);  // Only when it is empty.
    }
    Stubs(const Stubs&) = delete;
    Stubs& operator=(const Stubs&) = delete;
    Status write(const std::string& name, const std::string& text) const {
        const auto file = path_ / base::pathOf(name);
        std::error_code ec;
        fs::create_directories(file.parent_path(), ec);
        std::ofstream out(file, std::ios::binary);
        out << text;
        return out.flush() ? Status{} : Error{ErrorCode::MissingInput, shown(file), "cannot be written"};
    }

private:
    fs::path root_, path_;
};
}  // namespace

std::map<std::string, Use> used(const Files& modules) {
    std::map<std::string, Use> out;
    for (const auto& [module, text] : modules)
        for (const auto& found : importsOf(text)) {
            const auto name = text.substr(found.name, found.end - found.name);
            if (!isPackage(name)) continue;
            auto& use = out[name];
            use.from.insert(module);
            const auto open = found.clause.find('{'), star = found.clause.find('*');
            if (star != found.clause.npos) use.names.insert(found.clause.find("* as ") == found.clause.npos ? "*" : whole);
            if (open != found.clause.npos) {
                const auto inside = found.clause.substr(open + 1, found.clause.rfind('}') - open - 1);
                for (std::size_t at = 0; at <= inside.size();) {
                    const auto end = std::min(inside.find(',', at), inside.size());
                    auto part = trimmed(std::string_view(inside).substr(at, end - at));
                    part.resize(std::min(part.find(" as "), part.size()));
                    if (!part.empty()) use.names.insert(part);
                    at = end + 1;
                }
            }
            if (!found.exports && !found.clause.empty() && isName(found.clause[0])) use.names.insert("default");
        }
    return out;
}

std::string rewritten(const std::string& module, const std::string& text, const Own& own) {
    std::string up, out;
    for (const char c : module) if (c == '/') up += "../";
    if (up.empty()) up = "./";
    std::size_t done = 0;
    for (const auto& found : importsOf(text)) {
        const auto name = text.substr(found.name, found.end - found.name);
        if (!isPackage(name)) continue;
        if (const auto it = own.find(name); it != own.end()) {
            out += text.substr(done, found.name - done) + up + it->second;
            done = found.end;
            continue;
        }
        auto head = text.substr(found.what, found.name - found.what);
        // What an old module exports is known only when it runs, so all of it comes as one object.
        if (const auto star = head.find("* as "); star != head.npos) {
            auto end = star + 5;
            while (end < head.size() && isName(head[end])) ++end;
            head = head.substr(0, star) + "{ " + whole + " as " + head.substr(star + 5, end - star - 5) + " }" + head.substr(end);
        }
        out += text.substr(done, found.what - done) + head + up + folder + "/" + fileOf(name);
        done = found.end;
    }
    return out + text.substr(done);
}

Result<Bundled> bundle(const std::map<std::string, Use>& packages, const fs::path& project, const fs::path& work, const Esbuild& esbuild) {
    const Stubs stubs(project);
    std::vector<std::string> arguments;
    for (const auto& [name, use] : packages) {
        const auto quoted = Json(name).dump();
        std::string text, names;
        if (use.names.contains("*")) text += "export * from " + quoted + ";\n";
        if (use.names.contains(whole)) text += std::string("import * as ") + whole + " from " + quoted + ";\nexport { " + whole + " };\n";
        for (const auto& each : use.names) if (each != "*" && each != whole) names += (names.empty() ? "" : ", ") + each;
        if (!names.empty()) text += "export { " + names + " } from " + quoted + ";\n";
        if (auto error = stubs.write(fileOf(name), text.empty() ? "import " + quoted + ";\n" : text)) return *error;
        arguments.push_back(".haniya/packages/" + fileOf(name));
    }
    const auto out = work / "bundled", meta = work / "packages.json";
    for (std::string each : {"--bundle", "--splitting", "--format=esm", "--target=es2022", "--platform=neutral", "--main-fields=module,main", "--conditions=module,import,default",
                             "--define:process.env.NODE_ENV=\"production\"", "--legal-comments=inline", "--outbase=.haniya/packages", "--log-limit=0", "--color=false"})
        arguments.push_back(std::move(each));
    arguments.push_back(std::string("--external:") + engine);
    arguments.push_back("--outdir=" + shown(out));
    arguments.push_back("--metafile=" + shown(meta));
    bool good = false;
    auto said = esbuild(arguments, good);
    if (auto* error = std::get_if<Error>(&said)) return *error;
    if (!good) return wrong(explain(std::get<std::string>(said), project));

    const auto about = Json::parse(readAll(meta));
    for (const auto& made : about.at("outputs")) {
        const auto entry = made.value("entryPoint", "");
        for (const auto& [name, use] : packages)
            if (use.names.contains("*") && made.at("exports").empty() && entry.ends_with("/packages/" + fileOf(name)))
                return wrong("export * from \"" + name + "\" in " + *use.from.begin() + " gives nothing: the package is an old module, whose names are known only when it runs; write the names, export { a, b } from it");
    }
    std::set<fs::path> folders;
    for (const auto& [path, input] : about.at("inputs").items())
        if (const auto found = packageFolder(path); !found.empty()) {
            std::error_code ec;
            folders.insert(fs::weakly_canonical(project / base::pathOf(found), ec));
        }
    Bundled result;
    std::vector<std::string> silent;
    result.files[std::string(folder) + "/" + licenses] = licensesOf({folders.begin(), folders.end()}, silent);
    for (const auto& file : fs::recursive_directory_iterator(out))
        if (file.path().extension() == ".js") result.files[std::string(folder) + "/" + base::pathText(file.path().lexically_relative(out))] = readAll(file.path());
    for (const auto& name : silent) result.notes.push_back(name + " does not state a license; ask its author before the game is published");
    return result;
}
}
