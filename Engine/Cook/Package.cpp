#include "Package.hpp"
#include "Files.hpp"
#include "Zip.hpp"
#include <haniya/base/Paths.hpp>
#include <haniya/base/Sha256.hpp>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <charconv>
#include <fstream>

namespace haniya::cook {
namespace fs = std::filesystem;
namespace {
using Json = nlohmann::json;
#ifdef _WIN32
constexpr const char* ending = ".exe";
#else
constexpr const char* ending = "";
#endif

bool isWide(std::uint32_t c) { return (c >= 0x3000 && c <= 0x9FFF) || (c >= 0xAC00 && c <= 0xD7AF) || (c >= 0xF900 && c <= 0xFAFF) || (c >= 0xFF00 && c <= 0xFFEF); }

// "My Game: 2" becomes "My Game 2.exe". Where programs have no ending, a game called "Sounds" may have a folder of that name.
std::string programName(const std::string& game, const fs::path& folder) {
    std::string out;
    for (const char c : game) if (static_cast<unsigned char>(c) >= 32 && std::string_view("<>:\"/\\|?*").find(c) == std::string_view::npos) out += c;
    const auto from = out.find_first_not_of(" ."), to = out.find_last_not_of(" .");
    auto name = from == out.npos ? "game" : out.substr(from, to - from + 1);
    std::error_code ec;
    while (fs::exists(folder / base::pathOf(name + ending), ec)) name += " game";
    return name + ending;
}
bool same(const fs::path& a, const fs::path& b) {
    std::error_code ec;
    if (fs::file_size(a, ec) != fs::file_size(b, ec) || ec) return false;
    std::ifstream x(a, std::ios::binary), y(b, std::ios::binary);
    return std::equal(std::istreambuf_iterator<char>(x), {}, std::istreambuf_iterator<char>(y));
}
Status copyTree(const fs::path& from, const fs::path& to) {
    std::error_code ec;
    if (!fs::is_directory(from, ec)) return Error{ErrorCode::MissingInput, shown(from), "is missing; it belongs beside the haniya program and holds what players run"};
    for (const auto& entry : fs::recursive_directory_iterator(from, ec)) {
        if (!entry.is_regular_file(ec)) continue;
        const auto name = entry.path().lexically_relative(from), target = to / name;
        if (fs::exists(target, ec)) {
            if (same(entry.path(), target)) continue;
            return Error{ErrorCode::Conflict, shown(name), "is a file of the player; give the one of the game another name"};
        }
        fs::create_directories(target.parent_path(), ec);
        if (!fs::copy_file(entry.path(), target, ec)) return Error{ErrorCode::MissingInput, shown(target), "cannot be written: " + reason(ec)};
    }
    return {};
}
Result<std::string> digestOf(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    base::Sha256 sha;
    std::vector<char> block(1 << 20);
    while (in) {
        in.read(block.data(), std::streamsize(block.size()));
        sha.raw({block.data(), std::size_t(in.gcount())});
    }
    if (!in.eof()) return Error{ErrorCode::MissingInput, shown(file), "cannot be read"};
    return sha.hex();
}
}  // namespace

bool hasWideText(std::string_view text) {
    for (std::size_t i = 0; i < text.size(); ++i) {
        const auto c = static_cast<unsigned char>(text[i]);
        std::uint32_t code = 0;
        if (c >= 0xE0 && c < 0xF0 && i + 2 < text.size()) code = (c & 15u) << 12 | (static_cast<unsigned char>(text[i + 1]) & 63u) << 6 | (static_cast<unsigned char>(text[i + 2]) & 63u);
        else if (c == '\\' && text.substr(i + 1, 1) == "u") std::from_chars(text.data() + i + 2, text.data() + std::min(i + 6, text.size()), code, 16);
        if (isWide(code)) return true;
    }
    return false;
}

Result<Packed> package(const fs::path& folder, const runtime::ProjectManifest& manifest, const fs::path& zip, const Packaging& how, const Checking& checking, bool showsWide) {
    const bool compiler = manifest.build.shaderCompiler;
    std::string player = "player";
    if (auto error = copyTree(how.players / "standard", folder)) return *error;
    std::error_code ec;
    if (compiler) {
        if (auto error = copyTree(how.players / "shaders", folder)) return *error;
        fs::remove(folder / (player + ending), ec);
        player = "player-shaders";
    }
    const auto program = programName(manifest.name, folder);
    fs::rename(folder / (player + ending), folder / base::pathOf(program), ec);
    if (ec) return Error{ErrorCode::MissingInput, program, "cannot be made of the player: " + reason(ec)};
    if (how.wide == Packaging::WideFont::Always || (how.wide == Packaging::WideFont::IfShown && showsWide)) {
        fs::create_directories(folder / "fonts", ec);
        fs::copy_file(how.wideFont, folder / "fonts" / how.wideFont.filename(), fs::copy_options::overwrite_existing, ec);
        if (ec) return Error{ErrorCode::MissingInput, shown(how.wideFont), "the game shows Chinese, Japanese or Korean, and the font for it cannot be copied: " + reason(ec)};
    }

    std::vector<ZipFile> files;
    for (const auto& entry : fs::recursive_directory_iterator(folder, ec))
        if (entry.is_regular_file(ec)) files.push_back({shown(entry.path().lexically_relative(folder)), entry.path().extension() == ".so"});
    std::sort(files.begin(), files.end(), [](const auto& a, const auto& b) { return a.name < b.name; });
    Json list{{"format", 2}, {"program", program}, {"files", Json::array()}};
    for (auto& file : files) {
        file.program |= file.name == program;
        const auto path = folder / base::pathOf(file.name);
        auto digest = digestOf(path);
        if (auto* error = std::get_if<Error>(&digest)) return *error;
        list["files"].push_back({{"path", file.name}, {"bytes", fs::file_size(path, ec)}, {"sha256", std::get<std::string>(digest)}});
        if (file.program) fs::permissions(path, fs::perms::owner_exec | fs::perms::group_exec | fs::perms::others_exec, fs::perm_options::add, ec);
    }
    {
        std::ofstream out(folder / packageList, std::ios::binary);
        out << list.dump(1) << "\n";
        if (!out.flush()) return Error{ErrorCode::MissingInput, packageList, "cannot be written"};
    }
    files.push_back({packageList});
    if (auto error = writeZip(zip, folder, files, checking.stop)) return *error;
    auto checked = checkPackage(zip, checking);
    if (auto* error = std::get_if<Error>(&checked)) return *error;
    return Packed{zip, fs::file_size(zip, ec), std::get<0>(std::move(checked))};
}
}
