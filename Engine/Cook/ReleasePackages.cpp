// Which packages a release comes with: their scripts are among its modules already, what is left are libraries and licenses.
#include "Files.hpp"
#include "Release.hpp"
#include <haniya/base/Paths.hpp>
#include <algorithm>
#include <fstream>

namespace haniya::cook {
namespace fs = std::filesystem;
namespace {
using runtime::Package;

// "tag.name" as a whole word: esbuild leaves such names as they are written.
bool isWord(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '$'; }
std::size_t mentioned(const std::string& text, const std::string& what, std::size_t from = 0) {
    for (auto at = text.find(what, from); at != text.npos; at = text.find(what, at + 1))
        if ((!at || !(isWord(text[at - 1]) || text[at - 1] == '.')) && (at + what.size() == text.size() || !isWord(text[at + what.size()]))) return at;
    return text.npos;
}
std::string placeAt(const std::string& path, const std::string& text, std::size_t at) {
    const auto line = std::count(text.begin(), text.begin() + std::ptrdiff_t(at), '\n') + 1;
    return path + ":" + std::to_string(line) + ":" + std::to_string(at - (at ? text.rfind('\n', at - 1) + 1 : 0) + 1);
}
// Where a module first uses what it imports from the package; or else where it imports it.
std::string useOf(const std::string& path, const std::string& text, std::size_t name) {
    const auto start = text.rfind("import", name);
    const auto end = std::min(text.find('\n', name), text.size());
    if (start != text.npos)
        for (auto at = start + 6; at < name;) {
            if (!isWord(text[at])) { ++at; continue; }
            auto to = at;
            while (isWord(text[to])) ++to;
            if (const auto use = mentioned(text, text.substr(at, to - at), end); use != text.npos) return placeAt(path, text, use);
            at = to;
        }
    return placeAt(path, text, name);
}

class Choosing {
public:
    Choosing(const Opened& project, const script::Program& program, const Stripped& stripped) : manifest_(project.manifest), project_(project), program_(program), stripped_(stripped) {}

    // Something of a build package that the game would need while it runs.
    Status leftover(const Package& p) const {
        const auto wrong = [&](const std::string& place, const std::string& what) {
            return Error{ErrorCode::Conflict, place, what + " the package " + p.name + ", which only builds have; use it in static content only"};
        };
        const auto folder = manifest_.modulesDir + "/" + p.modules();
        for (const auto& library : project_.extensions.loaded()) {
            if (library.package != p.name) continue;
            if (!library.systems.empty()) return wrong(p.name, "has the system " + library.systems[0] + ", which runs in games, but is");
            for (const auto& node : program_.nodes)
                if (node.lifetime != content::Lifetime::Static && std::ranges::find(library.operators, node.op) != library.operators.end())
                    return wrong(node.location.empty() ? node.key : node.location, "makes content while the game runs with " + node.op + " of");
            for (const auto& [tag, names] : {std::pair{"gen.", &library.operators}, std::pair{"ext.", &library.functions}, std::pair{"gpu.", &library.gpuOperators}})
                for (const auto& name : *names)
                    for (const auto& [path, text] : stripped_.modules)
                        if (const auto at = mentioned(text, tag + name); at != text.npos && !path.starts_with(folder))
                            return wrong(placeAt(path, text, at), std::string("uses, while the game runs, ") + tag + name + " of");
        }
        for (const auto& [path, text] : stripped_.modules) {
            if (!path.starts_with(folder)) continue;
            for (const auto& [from, code] : stripped_.modules)
                if (const auto at = code.find(p.modules()); !from.starts_with(folder) && at != code.npos) return wrong(useOf(from, code, at), "needs, while the game runs,");
            return wrong(path, "does something when it loads, so the game would need");
        }
        return {};
    }
    bool comes(const Package& p) const {
        if (p.use == Package::Use::Build) return false;
        return p.entry.empty() || stripped_.modules.contains(manifest_.modulesDir + "/" + p.module());
    }

private:
    const runtime::ProjectManifest& manifest_;
    const Opened& project_;
    const script::Program& program_;
    const Stripped& stripped_;
};

Status copyTo(const fs::path& from, const fs::path& to) {
    std::error_code ec;
    fs::create_directories(to.parent_path(), ec);
    if (!fs::copy_file(from, to, ec)) return Error{ErrorCode::MissingInput, shown(from), "cannot be copied: " + reason(ec)};
    return {};
}
Status writeLicense(const Package& p, const fs::path& to) {
    std::error_code ec;
    fs::create_directories(to.parent_path(), ec);
    std::ofstream out(to, std::ios::binary);
    out << p.name << " " << p.version << "\nLicense: " << p.license << "\n";
    for (const auto& file : p.licenses) {
        std::ifstream in(p.folder / base::pathOf(file), std::ios::binary);
        out << "\n" << std::string(80, '-') << "\n\n" << in.rdbuf();
    }
    return out.flush() ? Status{} : Error{ErrorCode::MissingInput, shown(to), "cannot be written"};
}
}  // namespace

std::string licenseFileOf(const std::string& package) {
    auto name = package;
    std::erase(name, '@');
    std::replace(name.begin(), name.end(), '/', '-');
    return "licenses/packages/" + name + ".txt";
}

Result<ReleasedPackages> releasePackages(const Opened& project, const script::Program& program, const Stripped& stripped, const fs::path& release) {
    ReleasedPackages out;
    const Choosing choosing(project, program, stripped);
    for (const auto& p : project.manifest.packages) {
        if (!project.manifest.uses(p)) {
            out.notes.push_back("no script imports the package " + p.name + ", so the release comes without it");
            continue;
        }
        if (p.use == Package::Use::Build)
            if (auto error = choosing.leftover(p)) return *error;
        if (!choosing.comes(p)) continue;
        if (auto error = writeLicense(p, release / base::pathOf(licenseFileOf(p.name)))) return *error;
        out.packages.push_back({p.name, p.version});
        for (const auto& library : project.extensions.loaded()) {
            if (library.package != p.name) continue;
            const auto file = p.modules() + library.file.substr(library.file.rfind('/') + 1);
            if (auto error = copyTo(library.root / base::pathOf(library.file), release / base::pathOf(file))) return *error;
            out.libraries.push_back(file);
        }
    }
    return out;
}
}  // namespace haniya::cook
