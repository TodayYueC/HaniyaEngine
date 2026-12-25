// ZIP files of games, and what makes one unfit for players. Nothing is run here; Tests/Kit.py does that.
#include "../../Engine/Cook/Package.hpp"
#include "../../Engine/Cook/Zip.hpp"
#include <haniya/base/Paths.hpp>
#include <haniya/base/Sha256.hpp>
#include <nlohmann/json.hpp>
#include <fstream>
#include <iostream>

using namespace haniya;
using namespace haniya::cook;
namespace fs = std::filesystem;
using Json = nlohmann::json;

namespace {
void need(bool ok, const std::string& what) {
    if (!ok) throw std::runtime_error(what);
}
const fs::path root = fs::temp_directory_path() / "haniya-package-tests";
std::string readAll(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}
void writeAll(const fs::path& file, const std::string& text) {
    fs::create_directories(file.parent_path());
    std::ofstream(file, std::ios::binary) << text;
}

using Files = std::map<std::string, std::string>;
Files game() {
    Files out{{"Game.exe", "MZ"}, {"dist/main.js", "export {};\n"}, {"dist/npm/a.js", "export {};\n"}, {"built/content.bin", std::string(300000, 'c')}, {"Extensions/lib.dll", "x"}, {"formats/webp.dll", "x"},
              {"formats/webp.txt", "license"}, {"licenses/npm.txt", "license"}};
    out["project.haniya"] = R"({"format":2,"id":"66666666666666666666666666666666","name":"Game","entry":"dist/main.js","extensions":["Extensions/lib"],"built":{"content":"built/content.bin","sha256":")" + std::string(64, '0') + R"(","modules":[]}})";
    for (const char* name : {"LICENSE", "ThirdParty.md", "Noto-OFL.txt", "cgltf.txt", "curl.txt", "dr_libs.txt", "earcut.txt", "enet.txt", "freetype.txt", "harfbuzz.txt", "jsmn.txt", "libunibreak.txt", "json.txt", "lua.txt",
                             "meshoptimizer.txt", "ogg.txt", "opus.txt", "quickjs-ng.txt", "sdl3.txt", "sheenbidi.txt", "stb.txt", "vma.txt", "volk.txt", "vorbis.txt", "vulkan-headers.txt", "wuffs.txt"})
        out[std::string("licenses/") + name] = "license";
    return out;
}
fs::path pack(const Files& files, const std::string& list = {}) {
    const auto folder = root / "stage", zip = root / "game.zip";
    fs::remove_all(root);
    std::vector<ZipFile> names;
    Json entries = Json::array();
    for (const auto& [name, text] : files) {
        writeAll(folder / base::pathOf(name), text);
        names.push_back({name});
        entries.push_back({{"path", name}, {"bytes", text.size()}, {"sha256", base::sha256(text)}});
    }
    writeAll(folder / packageList, list.empty() ? Json{{"format", 2}, {"program", "Game.exe"}, {"files", entries}}.dump() : list);
    names.push_back({packageList});
    if (auto error = writeZip(zip, folder, names)) throw std::runtime_error(error->message);
    return zip;
}
Result<Checked> check(const fs::path& zip) { return checkPackage(zip, {false, {"D:/Work/My Game"}}); }
void refused(const fs::path& zip, const std::string& what) {
    const auto checked = check(zip);
    const auto* error = std::get_if<Error>(&checked);
    need(error, "accepted: " + what);
    need((error->path + error->message).find(what) != std::string::npos, "\"" + what + "\" is not in: " + error->path + ": " + error->message);
}

void archives() {
    fs::remove_all(root);
    std::string noise;
    for (std::uint32_t i = 0, x = 1; i < 3'000'000; ++i, x = x * 1664525 + 1013904223) noise += char(x >> 24);
    const Files files{{"a.txt", ""}, {"b/一二.bin", noise}, {"c", "c"}, {"d/e/f.txt", std::string(2'000'000, 'z')}};
    std::vector<ZipFile> names;
    for (const auto& [name, text] : files) writeAll(root / "in" / base::pathOf(name), text), names.push_back({name, name == "c"});
    need(!writeZip(root / "1.zip", root / "in", names), "no ZIP file was written");
    for (const auto& [name, program] : names) fs::last_write_time(root / "in" / base::pathOf(name), fs::file_time_type::clock::now() - std::chrono::hours(1000));
    need(!writeZip(root / "2.zip", root / "in", names) && readAll(root / "1.zip") == readAll(root / "2.zip"), "the same files give another ZIP file");
    const auto read = readZip(root / "1.zip", root / "out");
    need(std::holds_alternative<std::vector<std::string>>(read) && std::get<0>(read).size() == 4, "it cannot be read");
    for (const auto& [name, text] : files) need(readAll(root / "out" / base::pathOf(name)) == text, name + " changed");
    need(zipHas(root / "1.zip", {"c", "a.txt"}) && !zipHas(root / "1.zip", {"c", "x"}) && !zipHas(root / "nothing.zip", {}), "zipHas is wrong");

    auto bytes = readAll(root / "1.zip");
    bytes[bytes.size() / 3] ^= 1;
    writeAll(root / "3.zip", bytes);
    need(std::holds_alternative<Error>(readZip(root / "3.zip", root / "broken")), "a changed byte is not noticed");
    writeAll(root / "4.zip", bytes.substr(0, bytes.size() / 2));
    need(std::holds_alternative<Error>(readZip(root / "4.zip", root / "half")), "half a file is not noticed");

    // Names that lead somewhere else, and two that Windows takes for one.
    for (const auto& [from, to] : {std::pair<std::string, std::string>{"d/e/f.txt", "../../f.t"}, {"d/e/f.txt", "C:/f/f.tx"}, {"a.txt", "\\\\a/b"}, {"d/e/f.txt", "B/\xe4\xb8\x80\xe4\xba\x8c"}}) {
        auto changed = readAll(root / "1.zip");
        for (auto at = changed.find(from); at != changed.npos; at = changed.find(from, at + 1)) changed.replace(at, from.size(), to);
        writeAll(root / "5.zip", changed);
        const auto bad = readZip(root / "5.zip", root / "deep/er/bad");
        if (to[0] != 'B') need(std::holds_alternative<Error>(bad), "the name " + to + " is accepted");
    }
    need(!fs::exists(root / "deep/f.t"), "a file was written outside of its folder");
}

void packages() {
    const auto fine = check(pack(game()));
    if (const auto* error = std::get_if<Error>(&fine)) throw std::runtime_error(error->path + ": " + error->message);
    const auto& checked = std::get<0>(fine);
    need(checked.program == "Game.exe" && checked.name == "Game" && !checked.ran, "it says something else about the game");
    need(checked.notes.size() == 1 && checked.notes[0].find("licenses/lib.txt") != std::string::npos, "nothing is said about the license of the extension");

    const auto without = [](const std::string& name) {
        auto files = game();
        files.erase(name);
        refused(pack(files), name + " is missing");
    };
    for (const char* name : {"dist/main.js", "built/content.bin", "licenses/quickjs-ng.txt", "licenses/npm.txt", "formats/webp.txt"}) without(name);
    const auto with = [](const std::string& name, const std::string& text, const std::string& what) {
        auto files = game();
        files[name] = text;
        refused(pack(files), what);
    };
    for (const char* name : {"src/main.ts", "dist/main.js.map", "data/node_modules/x.js", "Extensions/lib.pdb", "tsconfig.json", ".haniya/engine.txt", "Shaders/water.slang"}) with(name, "x", std::string(name) + " belongs to the making");
    for (const char* name : {"typescript/tsc.exe", "slang-compiler.dll"}) with(name, "x", std::string(name) + " is a development tool");
    // Paths of this computer in each way they are written, also over the edge of what is read at once.
    with("dist/main.js", "const a = \"d:\\\\work\\\\my game\\\\x\";", "dist/main.js contains the path d:\\\\work\\\\my game");
    with("built/content.bin", std::string((1 << 20) - 5, 'c') + "D:/Work/My Game/a", "built/content.bin contains the path d:/work/my game/");
    auto traced = game();
    traced["Extensions/lib.dll"] = "RSDS D:\\Work\\My Game\\lib.pdb";
    need(std::get<Checked>(check(pack(traced))).notes.size() == 2, "nothing is said about the path in the extension");

    // The list of files is what counts.
    auto files = game();
    Json entries = Json::array();
    for (const auto& [name, text] : files) entries.push_back({{"path", name}, {"bytes", text.size()}, {"sha256", base::sha256(text)}});
    const auto list = [&](const Json& of) { return Json{{"format", 2}, {"program", "Game.exe"}, {"files", of}}.dump(); };
    files["dist/main.js"] = "export { };\n";
    refused(pack(files, list(entries)), "dist/main.js is not the file that was packed");
    files = game();
    files["virus.exe"] = "MZ";
    refused(pack(files, list(entries)), "virus.exe is not in manifest.json");
    refused(pack(game(), "{}"), "haniya pack did not write this file");
    fs::remove(root / "game.zip");
    refused(root / "game.zip", "is no ZIP file");

    need(hasWideText("a中") && hasWideText("x = \"\\u4e2d\"") && !hasWideText("é \\u00e9 ∑ 😀"), "text of East Asia is not told apart");
}
}  // namespace

int main() try {
    archives();
    packages();
    fs::remove_all(root);
    std::cout << "packages ok\n";
} catch (const std::exception& e) {
    std::cerr << e.what() << "\n";
    return 1;
}
