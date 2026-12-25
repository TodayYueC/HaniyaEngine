#include "NativeScripts.hpp"
#include "Compile.hpp"
#include "Files.hpp"
#include <haniya/base/Paths.hpp>
#include <haniya/base/Sha256.hpp>
#include <cstdlib>
#include <fstream>
#include <mutex>
#include <sstream>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif

namespace haniya::cook {
namespace fs = std::filesystem;
namespace {
std::string readText(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}
void writeText(const fs::path& file, std::string_view text) {
    std::ofstream out(file, std::ios::binary);
    out.write(text.data(), std::streamsize(text.size()));
    if (!out.flush()) throw std::runtime_error(base::pathText(file) + " cannot be written");
}

#ifdef _WIN32
using Variables = std::vector<std::wstring>;  // "NAME=value"
#else
using Variables = std::vector<std::string>;
#endif
// Runs lines of the system's command language inside a folder, with this program's variables unless others are given.
// What they print is in "log.txt".
int runLines(const fs::path& folder, const std::string& lines, const Variables& variables = {}) {
#ifdef _WIN32
    writeText(folder / "run.bat", "@echo off\r\ncd /d \"%~dp0\"\r\n(\r\n" + lines + "\r\n) > log.txt 2>&1\r\n");
    // Not _wspawnve: it crashes when this program was started without "=C:" variables, as by Git Bash.
    const auto shell = base::pathOf(environment("ComSpec"));
    auto command = L"cmd.exe /d /s /c \"\"" + (folder / "run.bat").wstring() + L"\"\"";
    std::wstring block;
    for (const auto& v : variables) block += v + L'\0';
    block += L'\0';
    STARTUPINFOW start{};
    start.cb = sizeof(start);
    PROCESS_INFORMATION made{};
    if (!CreateProcessW(shell.c_str(), command.data(), nullptr, nullptr, FALSE, CREATE_UNICODE_ENVIRONMENT, variables.empty() ? nullptr : block.data(), nullptr, &start, &made))
        throw std::runtime_error("cannot start " + base::pathText(shell) + ": " + reason(std::error_code(int(GetLastError()), std::system_category())));
    WaitForSingleObject(made.hProcess, INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(made.hProcess, &code);
    CloseHandle(made.hThread);
    CloseHandle(made.hProcess);
    return int(code);
#else
    (void)variables;
    // In English, whatever the system speaks: `wrongLines` reads it.
    writeText(folder / "run.sh", "cd \"$(dirname \"$0\")\" || exit 1\nexport LC_ALL=C\n(\n" + lines + "\n) > log.txt 2>&1\n");
    return std::system(("/bin/sh '" + base::pathText(folder / "run.sh") + "'").c_str());
#endif
}
std::string firstLine(std::string text) { return text.substr(0, text.find_first_of("\r\n")); }

std::optional<CCompiler> commandCompiler(const std::string& command) {
    WorkFolder work("scripts");
    if (runLines(work.path(), command + " --version") != 0) return std::nullopt;
    return CCompiler{firstLine(readText(work.path() / "log.txt")), {}, command};
}

#ifdef _WIN32
std::optional<CCompiler> visualStudio() {
    const auto finder = base::pathOf(environment("ProgramFiles(x86)")) / "Microsoft Visual Studio/Installer/vswhere.exe";
    std::error_code ec;
    if (!fs::is_regular_file(finder, ec)) return std::nullopt;
#if defined(_M_ARM64)
    const std::string part = "Microsoft.VisualStudio.Component.VC.Tools.ARM64", setup = "vcvarsarm64.bat";
#else
    const std::string part = "Microsoft.VisualStudio.Component.VC.Tools.x86.x64", setup = "vcvars64.bat";
#endif
    WorkFolder work("scripts");
    if (runLines(work.path(), "\"%ProgramFiles(x86)%\\Microsoft Visual Studio\\Installer\\vswhere.exe\" -utf8 -latest -products * -requires " + part + " -property installationPath") != 0) return std::nullopt;
    const auto found = firstLine(readText(work.path() / "log.txt"));
    if (found.empty()) return std::nullopt;
    const auto tools = base::pathOf(found) / "VC/Auxiliary/Build";
    if (!fs::is_regular_file(tools / setup, ec)) return std::nullopt;
    return CCompiler{"MSVC " + firstLine(readText(tools / "Microsoft.VCToolsVersion.default.txt")), (tools / setup).make_preferred(), {}};
}
#endif

#ifdef _WIN32
constexpr const char* object = "scripts.obj";
#else
constexpr const char* object = "scripts.o";
#endif

// One use of the compiler. The numbers of scripts must come out the same as interpreted: no option may change the
// rules of arithmetic. With /d2ReducedOptimizeHugeFunctions MSVC takes seconds instead of minutes for long functions.
std::string compileLine(const CCompiler& compiler) {
    if (!compiler.setup.empty()) return "cl /nologo /c /O2 /fp:precise /MT /std:c11 /utf-8 /Brepro /d2ReducedOptimizeHugeFunctions /I. scripts.c";
#ifdef _WIN32
    return compiler.command + " -O2 -ffp-contract=off -std=c11 -I. -c scripts.c -o " + object;
#else
    return compiler.command + " -O2 -ffp-contract=off -std=c11 -fPIC -fvisibility=hidden -I. -c scripts.c -o " + object;
#endif
}
std::string linkLine(const CCompiler& compiler, std::size_t objects) {
    std::string all;
    for (std::size_t i = 0; i < objects; ++i) all += " " + std::to_string(i) + ".obj";
    if (!compiler.setup.empty()) return "link /nologo /DLL /OUT:scripts.bin /Brepro /OPT:REF /OPT:ICF /NOIMPLIB /NOEXP" + all;
#ifdef _WIN32
    return compiler.command + " -shared" + all + " -o scripts.bin";
#else
    return compiler.command + " -shared" + all + " -o scripts.bin -lm";
#endif
}

// What setting up Visual Studio changes, asked for once and only when something has to be compiled.
class Setup {
public:
    explicit Setup(const CCompiler& compiler) : compiler_(compiler) {}
    const Variables& variables() {
#ifdef _WIN32
        std::call_once(once_, [&] {
            if (compiler_.setup.empty()) return;
            WorkFolder work("scripts");
            if (runLines(work.path(), "chcp 65001 >nul\r\ncall \"" + base::pathText(compiler_.setup) + "\" >nul\r\nset") != 0) return;
            std::istringstream lines(readText(work.path() / "log.txt"));
            for (std::string line; std::getline(lines, line);) {
                while (line.ends_with('\r')) line.pop_back();
                if (line.find('=', 1) != line.npos) variables_.push_back(base::pathOf(line).native());
            }
        });
#endif
        return variables_;
    }

    // From several threads.
    void note(std::string text) {
        const std::lock_guard held(lock_);
        notes_.push_back(std::move(text));
    }
    const std::vector<std::string>& notes() const { return notes_; }  // When everything has run.

private:
    const CCompiler& compiler_;
    std::mutex lock_;
    std::vector<std::string> notes_;
    std::once_flag once_;
    Variables variables_;
};

// Where a compiler says something is wrong: "scripts.c(86): error" or "scripts.c:86:12: error". Of an error inside a macro
// GCC and Clang name the place in the script in a note below it: "scripts.c:86:9: note: in expansion of macro".
std::vector<int> wrongLines(const std::string& log) {
    std::vector<int> out;
    std::istringstream lines(log);
    bool elsewhere = false;  // The last error is not in the script itself.
    for (std::string line; std::getline(lines, line);) {
        const bool error = line.find("error") != line.npos;
        if (error || line.find("warning") != line.npos) elsewhere = error;
        const auto at = line.find("scripts.c");
        if (at == line.npos || !elsewhere) continue;
        if (const int n = std::atoi(line.c_str() + std::min(at + 10, line.size())); n > 0) out.push_back(n), elsewhere = false;
    }
    return out;
}

Result<Bytes> run(const CCompiler& compiler, Setup& setup, const fs::path& folder, const std::string& line, const char* product) {
    auto code = runLines(folder, line, setup.variables());
    // Failing without naming an error is no judgement on the code: the compiler itself broke down, or something ended it.
    if (code != 0 && readText(folder / "log.txt").find("error") == std::string::npos) {
        const auto first = code;
        code = runLines(folder, line, setup.variables());
        if (code == 0) setup.note(compiler.name + " ended with exit code " + std::to_string(first) + " without naming an error, and was started again");
    }
    if (code != 0)
        return Error{ErrorCode::Unsupported, "scripts", compiler.name + " cannot compile the scripts of the release; --scripts interpreted builds without it. Exit code " + std::to_string(code) + ", it says: " + readText(folder / "log.txt").substr(0, 2000)};
    const auto bytes = readText(folder / product);
    return Bytes(bytes.begin(), bytes.end());
}
template<class F> Result<Made> guarded(F&& work) {
    try {
        auto bytes = work();
        if (auto* error = std::get_if<Error>(&bytes)) return *error;
        return Made{std::get<Bytes>(std::move(bytes))};
    } catch (const std::exception& e) {
        return Error{ErrorCode::Unknown, "scripts", e.what()};
    }
}
}  // namespace

std::optional<CCompiler> findCompiler() {
    if (const auto named = environment("HANIYA_CC"); !named.empty()) return commandCompiler(named);
#ifdef _WIN32
    if (auto found = visualStudio()) return found;
    constexpr const char* others[] = {"clang", "gcc"};
#else
    constexpr const char* others[] = {"cc", "gcc", "clang"};
#endif
    for (const char* const command : others)
        if (auto found = commandCompiler(command)) return found;
    return std::nullopt;
}

// What a file that did not compile leaves behind instead of an object: its functions that are at fault, and what the compiler said.
constexpr std::string_view faulty = "functions the C compiler refused\n";

Result<NativeScripts> compileScripts(const CCompiler& compiler, const std::map<std::string, std::string>& modules, Builder& builder, const KnownNodes& before) {
    Setup setup(compiler);
    // Should the C code of a function be wrong, the release is made without that one, which runs interpreted as in the project.
    std::map<std::string, std::string> unwanted;
    for (int round = 0;; ++round) {
        auto translated = script::native::compileScripts(modules, unwanted);
        if (auto* error = std::get_if<Error>(&translated)) return *error;
        const auto& code = std::get<script::native::Code>(translated);
        const auto prefix = round ? "scripts/again " + std::to_string(round) + "/" : std::string("scripts/");
        std::vector<Node> nodes;
        std::vector<std::string> ids;
        for (std::size_t i = 0; i < code.sources.size(); ++i) {
            auto& node = nodes.emplace_back(Node{prefix + std::to_string(i), "scripts", compiler.name, "2"});
            node.params = {{"command", compileLine(compiler)}, {"code", base::sha256(code.sources[i])}};
            for (const auto& [name, text] : code.headers) node.params.emplace_back(name, base::sha256(text));
            node.run = [&, i](Context&) {
                return guarded([&]() -> Result<Bytes> {
                    WorkFolder work("scripts");
                    for (const auto& [name, text] : code.headers) writeText(work.path() / name, text);
                    writeText(work.path() / "scripts.c", code.sources[i]);
                    auto made = run(compiler, setup, work.path(), compileLine(compiler), object);
                    if (!std::get_if<Error>(&made)) return made;
                    const auto log = readText(work.path() / "log.txt");
                    const auto lines = wrongLines(log);
                    const auto functions = lines.empty() ? std::vector<std::string>{} : script::native::functionsAt(code.sources[i], lines);
                    if (functions.empty()) return made;
                    std::string text(faulty);
                    for (const auto& f : functions) text += f + "\n";
                    text += "\n" + log.substr(0, 1000);
                    return Bytes(text.begin(), text.end());
                });
            };
            ids.push_back(node.id);
        }
        if (auto error = builder.run(std::move(nodes), before)) return *error;
        if (auto error = builder.firstError()) return *error;
        const auto known = unwanted.size();
        std::string wrong;
        for (const auto& id : ids) {
            auto product = builder.product(id);
            if (auto* error = std::get_if<Error>(&product)) return *error;
            const auto& bytes = *std::get<0>(product);
            const std::string_view text(reinterpret_cast<const char*>(bytes.data()), bytes.size());
            if (!text.starts_with(faulty)) continue;
            const auto end = text.find("\n\n");
            wrong = text.substr(end + 2);
            std::istringstream names(std::string(text.substr(faulty.size(), end - faulty.size())));
            for (std::string name; std::getline(names, name);) unwanted.emplace(name, compiler.name + " does not compile what haniya made of it, please report this: " + wrong);
        }
        if (unwanted.size() != known) continue;
        if (!wrong.empty()) return Error{ErrorCode::Unsupported, "scripts", compiler.name + " cannot compile the scripts of the release: " + wrong};

        Node all{"scripts", "scripts", compiler.name, "1"};
        all.params = {{"command", linkLine(compiler, code.sources.size())}};
        all.inputs = ids;
        all.run = [&](Context& context) {
            return guarded([&] {
                WorkFolder work("scripts");
                for (std::size_t i = 0; i < context.inputs.size(); ++i) writeText(work.path() / (std::to_string(i) + ".obj"), {reinterpret_cast<const char*>(context.inputs[i]->data()), context.inputs[i]->size()});
                return run(compiler, setup, work.path(), linkLine(compiler, context.inputs.size()), "scripts.bin");
            });
        };
        nodes.clear();
        nodes.push_back(std::move(all));
        if (auto error = builder.run(std::move(nodes), before)) return *error;
        if (auto error = builder.firstError()) return *error;
        auto library = builder.product("scripts");
        if (auto* error = std::get_if<Error>(&library)) return *error;
        NativeScripts out{std::get<0>(std::move(library)), compiler.name, std::size_t(code.compiled), {}};
        out.notes = setup.notes();
        for (const auto& each : code.refused)
            if (each.find(" <eval>: ") == each.npos) out.interpreted.push_back(each);  // The body of a module or library runs once.
        return out;
    }
}
}
