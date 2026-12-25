// haniya describe, new and dts: what somebody needs who knows nothing about the engine but the name of this program.
#include "Guide.inc"
#include "V2Arguments.hpp"
#include "V2Command.hpp"
#include "V2Host.hpp"
#include <haniya/base/Paths.hpp>
#include <haniya/render/Names.hpp>
#include <haniya/renderer/ShaderReference.hpp>
#include <fstream>
#include <random>

namespace haniya {
namespace {
using Json = nlohmann::json;
namespace fs = std::filesystem;

Json guideFile(std::string_view wanted) {
    for (const auto& [name, code, size] : guideFiles)
        if (name == wanted) return Json::parse(code, code + size);
    throw std::logic_error("the guide is missing");
}
const Json& guide() {
    static const Json all = guideFile("Guide.json");
    return all;
}

template<class E> std::vector<std::string> known() {
    std::vector<std::string> out;
    for (const auto& [name, value] : render::names<E>()) out.emplace_back(name);
    return out;
}

// What to write comes from the guide; what the engine offers from the code that shaders are compiled with.
Json shaders() {
    auto out = guideFile("Shaders.json");
    out["kinds"] = {{"hooks", known<render::ShaderHook>()}, {"uniforms and outputs", known<render::UniformType>()}, {"textures", known<render::TextureKind>()}};
    const auto reference = renderer::shaderReference();
    const auto list = [](const renderer::ShaderReference::Declarations& declarations) {
        auto texts = Json::array();
        for (const auto& [name, text] : declarations) texts.push_back(text);
        return texts;
    };
    out["types"] = list(reference.types);
    out["functions"] = {{"hooks and raw", list(reference.materials)}, {"raw", list(reference.raw)}, {"output hook", list(reference.output)}, {"pass and compute", list(reference.passes)},
                        {"pass and compute with #include \"haniya/scene.slang\"", list(reference.scene)}};
    return out;
}

// In a development package these are beside the program, in the repository above it.
fs::path besideOrAbove(const fs::path& name) {
    for (auto folder = v2host::executableDirectory();; folder = folder.parent_path()) {
        std::error_code ec;
        if (fs::exists(folder / name, ec)) return folder / name;
        if (folder == folder.parent_path()) return {};
    }
}

// Those beside the program and, given a project, those in its Packages/.
Json packages(const std::string& project) {
    auto out = guide().at("packages");
    out["packages"] = Json::array();
    std::vector<fs::path> folders{runtime::enginePackages()};
    if (!project.empty()) folders.insert(folders.begin(), (fs::is_directory(base::pathOf(project)) ? base::pathOf(project) : base::pathOf(project).parent_path()) / "Packages");
    for (const auto& folder : folders)
        for (const auto& [name, found] : runtime::packagesIn(folder)) {
            if (const auto* error = std::get_if<base::Error>(&found)) {
                out["broken"].push_back(error->path + ": " + error->message);
                continue;
            }
            const auto& p = std::get<runtime::Package>(found);
            Json about{{"name", p.name}, {"version", p.version}, {"summary", p.summary}, {"use", p.use == runtime::Package::Use::Build ? "build" : "runtime"}, {"license", p.license}, {"folder", base::pathText(p.folder)}};
            if (!p.entry.empty()) about["interface"] = base::pathText(p.folder / base::pathOf(p.entry));
            if (fs::exists(p.folder / "README.md")) about["manual"] = base::pathText(p.folder / "README.md");
            if (!p.dependencies.empty()) about["needs"] = p.dependencies;
            out["packages"].push_back(std::move(about));
        }
    return out;
}

Json describe(int argc, char** argv) {
    if (argc > 2 && argc < 5 && argv[2] == std::string_view("packages")) return packages(argc == 4 ? argv[3] : "");
    if (argc > 3) throw std::invalid_argument(usageOf("describe"));
    const auto& commands = guide().at("commands");
    if (argc == 3) {
        if (argv[2] == std::string_view("shaders")) return shaders();
        if (argv[2] == std::string_view("player")) return guide().at("player");
        if (const auto it = commands.find(argv[2]); it != commands.end()) return *it;
        throw std::invalid_argument("there is no command " + std::string(argv[2]) + "; " + commandNames());
    }
    auto out = guide();
    out.erase("player");
    out.erase("packages");
    for (auto& [name, about] : out["commands"].items()) about = {{"usage", about["usage"]}, {"does", about["does"]}};
    out["folders"] = {{"haniya", base::pathText(v2host::executableDirectory())}};
    const auto file = [](const char* name) { return fs::path("Docs") / name; };
    for (const auto& [key, path] : {std::pair{"guide", file("GameDevelopment.md")}, std::pair{"examples", fs::path("Samples") / "Basics"}, std::pair{"largerExample", fs::path("Samples") / "Games" / "StylizedBay"},
                                    std::pair{"extensionHeaders", fs::path("Engine") / "Extensions" / "include"}})
        if (const auto found = besideOrAbove(path); !found.empty()) out["folders"][key] = base::pathText(found);
    return out;
}

Json create(int argc, char** argv) {
    const auto usage = usageOf("new");
    const auto args = parse(argc, argv, usage, {"--name", "--template"});
    if (args.positional.size() != 1) throw std::invalid_argument(usage);
    const auto folder = base::pathOf(args.positional[0]);
    std::error_code ec;
    if (fs::exists(folder, ec) && !(fs::is_directory(folder, ec) && fs::is_empty(folder, ec)))
        throw std::invalid_argument(args.positional[0] + " is not empty; choose a new folder");
    const auto given = args.options.find("--name");
    const auto name = given != args.options.end() ? given->second : base::pathText(fs::absolute(folder).lexically_normal().filename());
    if (name.empty()) throw std::invalid_argument("the game needs a name; " + usage);
    std::random_device random;
    std::string id;
    for (int i = 0; i < 32; ++i) id += "0123456789abcdef"[random() % 16];
    const auto quoted = Json(name).dump();
    const auto chosen = args.options.find("--template");
    const auto kind = chosen == args.options.end() ? std::string("3d") : chosen->second;
    if (kind != "3d" && kind != "2d") throw std::invalid_argument("--template is 3d or 2d, not " + kind);
    const auto own = "New/" + kind + "/";
    Json written = Json::array();
    for (const auto& [path, code, size] : guideFiles) {
        const std::string_view at(path);
        if (!at.starts_with("New/") || ((at.starts_with("New/3d/") || at.starts_with("New/2d/")) && !at.starts_with(own))) continue;
        std::string text(reinterpret_cast<const char*>(code), size);
        for (const auto& [mark, value] : {std::pair<std::string_view, std::string>{"%ID%", id}, {"%NAME%", quoted.substr(1, quoted.size() - 2)}})
            for (std::size_t found = 0; (found = text.find(mark, found)) != text.npos; found += value.size()) text.replace(found, mark.size(), value);
        auto rest = std::string(at.substr(at.starts_with(own) ? own.size() : 4));
        if (rest == "gitignore") rest = ".gitignore";
        const auto file = folder / rest;
        fs::create_directories(file.parent_path());
        std::ofstream out(file, std::ios::binary);
        out << text;
        if (!out.flush()) throw std::runtime_error("cannot write " + base::pathText(file));
        written.push_back(rest);
    }
    return {{"files", written}, {"next", {"haniya scripts \"" + args.positional[0] + "\"", "haniya test \"" + args.positional[0] + "\"", "haniya preview \"" + args.positional[0] + "\""}}};
}

// Declarations at the top of the module that contain the text. Of long ones only the lines that do, with their comments.
Json declarations(const std::string& dts, const std::string& text) {
    std::vector<std::vector<std::string>> all(1);
    std::istringstream in(dts);
    bool comment = false;  // The last lines belong to what follows.
    for (std::string line; std::getline(in, line);) {
        const bool top = line.size() > 2 && line.starts_with("  ") && line[2] != ' ' && line[2] != '}';
        if (top && !comment) all.emplace_back();
        if (top) comment = line.starts_with("  /*");
        all.back().push_back(line);
    }
    Json out = Json::array();
    for (const auto& lines : all) {
        std::string whole, part;
        std::vector<std::string> pending;
        bool found = false;
        for (std::size_t i = 0; i < lines.size(); ++i) {
            const auto& line = lines[i];
            whole += line + "\n";
            const auto first = line.find_first_not_of(' ');
            const bool about = first != line.npos && (line.compare(first, 2, "/*") == 0 || (!pending.empty() && pending.back().find("*/") == std::string::npos));
            pending.push_back(line);
            if (about) continue;
            const bool hit = std::any_of(pending.begin(), pending.end(), [&](const std::string& each) { return each.find(text) != each.npos; });
            found |= hit;
            if (hit || !i || i + 1 == lines.size()) for (const auto& each : pending) part += each + "\n";
            pending.clear();
        }
        if (found) out.push_back(lines.size() <= 30 ? whole : part);
    }
    return out;
}

Json dts(int argc, char** argv) {
    const auto usage = usageOf("dts");
    const auto args = parse(argc, argv, usage, {"--out", "--find"});
    if (args.positional.size() > 1) throw std::invalid_argument(usage);
    auto text = args.positional.empty() ? v2host::require(runtime::Session::dumpDts()) : v2host::require(runtime::Session::dumpDts(base::pathOf(args.positional[0])));
    if (const auto it = args.options.find("--find"); it != args.options.end()) {
        auto found = declarations(text, it->second);
        if (found.empty()) throw std::invalid_argument("no declaration contains \"" + it->second + "\"; haniya dts --out engine.d.ts writes all of them");
        return {{"declarations", std::move(found)}};
    }
    const auto out = args.options.find("--out");
    if (out == args.options.end()) return {{"dts", std::move(text)}};
    std::ofstream file(base::pathOf(out->second), std::ios::binary);
    file << text;
    if (!file.flush()) throw std::runtime_error("cannot write " + out->second);
    return {{"file", out->second}, {"bytes", text.size()}};
}
}  // namespace

std::string usageOf(const std::string& command) { return "usage: haniya " + guide().at("commands").at(command).at("usage").get<std::string>(); }
bool isGuided(const std::string& command, bool onlyV2) {
    return guide().at("commands").contains(command) && !(onlyV2 && (command == "profile" || command == "preview" || command == "serve"));
}
std::string commandNames() {
    std::string out = "commands are";
    for (const auto& [name, about] : guide().at("commands").items()) out += (out.ends_with("are") ? " " : ", ") + name;
    return out;
}
std::string operationNames() {
    std::string out;
    for (const auto& [name, about] : guide().at("commands").at("v2").at("operations").items()) out += (out.empty() ? "" : ", ") + name;
    return out;
}

Json guideCommand(int argc, char** argv) {
    const std::string_view command = argc > 1 ? argv[1] : "describe";
    return command == "new" ? create(argc, argv) : command == "dts" ? dts(argc, argv) : describe(argc, argv);
}
}  // namespace haniya
