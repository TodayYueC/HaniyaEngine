#include "Package.hpp"
#include "Release.hpp"
#include "Files.hpp"
#include "Process.hpp"
#include "Zip.hpp"
#include <haniya/base/Paths.hpp>
#include <haniya/base/Sha256.hpp>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <fstream>
#include <set>

namespace haniya::cook {
namespace fs = std::filesystem;
namespace {
using Json = nlohmann::json;
// Code that is in every player.
constexpr const char* always[]{"LICENSE", "ThirdParty.md", "Noto-OFL.txt", "cgltf.txt", "curl.txt", "dr_libs.txt", "earcut.txt", "enet.txt", "freetype.txt", "harfbuzz.txt", "jsmn.txt",
    "json.txt", "lua.txt", "meshoptimizer.txt", "ogg.txt", "quickjs-ng.txt", "sdl3.txt", "stb.txt", "vma.txt", "volk.txt", "vorbis.txt", "vulkan-headers.txt", "wuffs.txt"};
constexpr std::string_view sourceEndings[]{".ts", ".tsx", ".mts", ".cts", ".map", ".pdb", ".lib", ".exp", ".cpp", ".cc", ".cxx", ".c", ".h", ".hpp", ".hh", ".slang"};
constexpr std::string_view sourceNames[]{"tsconfig.json", "package.json", "package-lock.json", "cmakelists.txt"};

#ifdef _WIN32
constexpr const char* homeVariable = "USERPROFILE";
#else
constexpr const char* homeVariable = "HOME";
#endif

char low(char c) { return c >= 'A' && c <= 'Z' ? char(c + 32) : c; }
std::string lower(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(), low);
    return text;
}

// The ways a folder is written in programs, scripts and JSON, in small letters.
std::vector<std::string> spellings(const std::vector<fs::path>& folders) {
    std::set<std::string> out;
    for (auto folder : folders) {
        const auto text = lower(shown(folder.lexically_normal()));
        if (text.size() < 4) continue;  // A drive or the root is part of every path.
        for (const std::string_view slash : {"/", "\\", "\\\\"}) {
            std::string each;
            for (const char c : text + (text.ends_with('/') ? "" : "/")) c == '/' ? each += slash : each += c;
            out.insert(each);
        }
    }
    return {out.begin(), out.end()};
}

// Compares a file with what the list says and looks for the texts at the same time.
struct Contents {
    std::string sha256, found;
    std::uint64_t bytes = 0;
};
Contents read(const fs::path& file, const std::vector<std::string>& texts) {
    std::size_t longest = 0;
    for (const auto& text : texts) longest = std::max(longest, text.size());
    std::ifstream in(file, std::ios::binary);
    base::Sha256 sha;
    Contents out;
    std::string block, kept;
    while (in) {
        block.resize(1 << 20);
        in.read(block.data(), std::streamsize(block.size()));
        block.resize(std::size_t(in.gcount()));
        sha.raw(block);
        out.bytes += block.size();
        if (!out.found.empty() || texts.empty()) continue;
        kept += lower(std::move(block));
        for (const auto& text : texts) if (kept.find(text) != kept.npos) out.found = text;
        if (kept.size() > longest) kept.erase(0, kept.size() - longest);
    }
    out.sha256 = sha.hex();
    return out;
}

class Check {
public:
    Check(const fs::path& zip, const Checking& how) : zip_(zip), how_(how) {}
    Result<Checked> run() {
        auto unpacked = readZip(zip_, folder_);
        if (auto* error = std::get_if<Error>(&unpacked)) return *error;
        for (auto& name : std::get<0>(unpacked)) names_.insert(std::move(name));
        for (const auto step : {&Check::list, &Check::project, &Check::sources, &Check::licenses, &Check::play})
            if (auto error = (this->*step)()) return *error;
        return std::move(out_);
    }

private:
    Error bad(const std::string& name, const std::string& what) const { return {ErrorCode::InvalidValue, called_, name + " " + what}; }
    fs::path at(const std::string& name) const { return folder_ / base::pathOf(name); }

    // Every file is as it was packed, and there is no other.
    Status list() {
        std::ifstream in(at(packageList), std::ios::binary);
        const auto doc = Json::parse(in, nullptr, false);
        if (!doc.is_object() || !doc.contains("files") || !doc.at("files").is_array()) return bad(packageList, "is missing or cannot be read: haniya pack did not write this file");
        out_.program = doc.value("program", "");
        auto folders = how_.hidden;
        folders.push_back(base::pathOf(environment(homeVariable)));
        const auto texts = spellings(folders);
        auto left = names_;
        left.erase(packageList);
        for (const auto& each : doc.at("files")) {
            const auto name = each.value("path", "");
            if (!left.erase(name)) return bad(name, "is missing");
            const auto now = read(at(name), texts);
            if (now.sha256 != each.value("sha256", "") || now.bytes != each.value("bytes", std::uint64_t{0})) return bad(name, "is not the file that was packed");
            if (now.found.empty()) {
            } else if (name.starts_with("Extensions/") || name.starts_with("packages/")) {
                out_.notes.push_back(name + " contains the path " + now.found + " of this computer, as debug information does; link it without");
            } else return bad(name, "contains the path " + now.found + " of this computer");
            out_.bytes += now.bytes;
        }
        if (!left.empty()) return bad(*left.begin(), "is not in " + std::string(packageList));
        out_.files = names_.size();
        return {};
    }
    Status project() {
        auto loaded = runtime::loadProject(folder_);
        if (auto* error = std::get_if<Error>(&loaded)) return bad("project.haniya", "cannot be read: " + error->message);
        manifest_.emplace(std::get<0>(std::move(loaded)));
        out_.name = manifest_->name;
        if (!manifest_->built) return bad("project.haniya", "is no finished game");
        if (out_.program.empty() || !names_.contains(out_.program)) return bad("the program", "that starts the game is missing");
        std::vector<std::string> needed{manifest_->built->content};
        if (!manifest_->entry.empty()) needed.push_back(manifest_->entry);
        if (manifest_->built->shaders) needed.push_back(manifest_->built->shaders->path);
        for (const auto* files : {&manifest_->sounds, &manifest_->fonts}) for (const auto& [name, path] : *files) needed.push_back(path);
        for (const auto& scene : manifest_->scenes) needed.push_back(scene.path);
        if (!manifest_->window.loading.image.empty()) needed.push_back(manifest_->window.loading.image);
        for (const auto& extension : manifest_->extensions)
            if (std::ranges::none_of(names_, [&](const auto& name) { return name == extension.path || name.starts_with(extension.path + "."); })) needed.push_back(extension.path);
        for (const auto& name : needed) if (!names_.contains(name)) return bad(name, "is missing, and the game needs it");
        return {};
    }
    Status licenses() {
        std::vector<std::string> needed;
        for (const char* name : always) needed.push_back(std::string("licenses/") + name);
        if (!out_.program.ends_with(".exe")) needed.push_back("licenses/mbedtls.txt");
        if (std::ranges::any_of(names_, [](const auto& n) { return n.find("slang-compiler") != n.npos; })) needed.push_back("licenses/slang.txt");
        for (const auto& package : manifest_->built->packages) needed.push_back(licenseFileOf(package));
        for (const auto& name : names_) {
            const auto dot = name.rfind('.');
            if (name.starts_with("formats/") && !name.ends_with(".txt")) needed.push_back(name.substr(0, dot) + ".txt");
            if (name.starts_with(manifest_->modulesDir + "/npm/")) needed.push_back("licenses/npm.txt");
            if (name.starts_with("Extensions/") && (name.ends_with(".dll") || name.ends_with(".so"))) {
                const auto license = "licenses/" + name.substr(11, dot - 11) + ".txt";
                if (!names_.contains(license)) out_.notes.push_back(name + " comes without " + license + "; add it when the library contains code of others");
            }
        }
        for (const auto& name : needed) if (!names_.contains(name)) return bad(name, "is missing; a game has to come with the licenses of what is in it");
        return {};
    }
    // What was only needed to make the game.
    Status sources() {
        for (const auto& name : names_) {
            const auto small = lower(name);
            const auto file = small.substr(small.rfind('/') + 1);
            const auto dot = file.rfind('.');
            const auto ending = dot == file.npos ? std::string{} : file.substr(dot);
            const bool compiler = manifest_->built->shaderCompiler;
            if (("/" + small).find("/node_modules/") != small.npos || ("/" + small).find("/.haniya/") != small.npos || std::ranges::find(sourceNames, file) != std::end(sourceNames) ||
                (std::ranges::find(sourceEndings, ending) != std::end(sourceEndings) && !(compiler && ending == ".slang")))
                return bad(name, "belongs to the making of the game and must not go to players; see build.include of project.haniya");
            if (file.starts_with("tsc") || file.starts_with("esbuild") || (!compiler && (file.starts_with("slang-") || file.starts_with("libslang"))))
                return bad(name, "is a development tool and must not go to players");
        }
        return {};
    }

    // As on a computer of somebody else: programs are found in the folders of the system only, and saved games of
    // this one stay as they are.
    Status play() {
        if (!how_.run) return {};
        WorkFolder data("data");
        Command command{at(out_.program), {"--startup", "--data", base::pathText(data.path()), "project.haniya"}, folder_, variables(), how_.stop};
#ifdef _WIN32
        const auto system = environment("SystemRoot");
        const auto path = system + "\\System32;" + system;
#else
        const std::string path = "/usr/bin:/bin";
        fs::permissions(command.program, fs::perms::owner_exec, fs::perm_options::add);
#endif
        std::erase_if(command.variables, [](const auto& v) {
            const auto name = lower(v.first);
            return name == "path" || name == "ld_library_path" || name == "sdl_audiodriver";
        });
        command.variables.emplace_back("PATH", path);
        command.variables.emplace_back("SDL_AUDIODRIVER", "dummy");
#ifndef _WIN32
        // A computer in a cloud has no display: the same pictures are drawn, to nowhere.
        if (environment("DISPLAY").empty() && environment("WAYLAND_DISPLAY").empty() && environment("SDL_VIDEO_DRIVER").empty())
            command.variables.emplace_back("SDL_VIDEO_DRIVER", "offscreen");
#endif
        std::string last;
        for (const bool first : {true, false}) {
            if (!first) command.arguments = {"--hidden", "--ticks", "60", "--data", base::pathText(data.path()), "project.haniya"};
            auto ran = cook::run(command);
            if (auto* error = std::get_if<Error>(&ran)) return *error;
            const auto& [code, said, stopped] = std::get<0>(ran);
            if (stopped) return bad(out_.program, "was stopped");
            if (code) return bad(out_.program, "does not run: it ended with code " + std::to_string(code) + "\n" + said);
            if (first) last = said.substr(0, said.find_last_not_of('\n') + 1);
        }
        const auto doc = Json::parse(last.substr(last.rfind('\n') + 1), nullptr, false);
        if (!doc.is_object() || !doc.contains("content")) return bad(out_.program, "says nothing about its start:\n" + last);
        out_.ran = true, out_.readyMs = doc.at("readyMs"), out_.firstPictureMs = doc.at("firstPresentMs");
        for (const char* work : {"generators", "evaluated"})
            if (doc.at("content").at(work).at(0) != 0) return bad(out_.program, "makes static content again, which the build should have made");
        return {};
    }

    const fs::path zip_;
    const std::string called_ = [this] {  // While it is being made it has another name.
        const auto name = shown(zip_.filename());
        return name.substr(0, name.find(".haniya-partial"));
    }();
    const Checking& how_;
    const WorkFolder work_{"package"};
    const fs::path folder_ = work_.path() / "game";
    std::set<std::string> names_;
    std::optional<runtime::ProjectManifest> manifest_;
    Checked out_;
};
}  // namespace

Result<Checked> checkPackage(const fs::path& zip, const Checking& how) { return Check(zip, how).run(); }
}
