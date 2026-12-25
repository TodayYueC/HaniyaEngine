#include "Process.hpp"
#include "Files.hpp"
#include <haniya/base/Paths.hpp>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else
#include <cerrno>
#include <chrono>
#include <csignal>
#include <fcntl.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>
extern char** environ;
#endif

namespace haniya::cook {
namespace {
Error unstarted(const Command& command, const std::error_code& why) {
    return {ErrorCode::MissingInput, shown(command.program), "does not start: " + reason(why)};
}
#ifdef _WIN32
std::error_code lastError() { return {int(GetLastError()), std::system_category()}; }
struct Handle {
    HANDLE value = nullptr;
    ~Handle() { close(); }
    void close() {
        if (value) CloseHandle(value);
        value = nullptr;
    }
};
// The way programs written in C, C++ and Go take a line apart.
void quote(std::wstring& line, const std::wstring& argument) {
    line += L" \"";
    std::size_t slashes = 0;
    for (const wchar_t c : argument) {
        if (c == L'"') line.append(slashes + 1, L'\\');
        slashes = c == L'\\' ? slashes + 1 : 0;
        line += c;
    }
    line.append(slashes, L'\\');
    line += L'"';
}
#endif
}  // namespace

std::vector<std::pair<std::string, std::string>> variables() {
    std::vector<std::pair<std::string, std::string>> out;
    const auto add = [&](const std::string& each) {
        if (const auto equals = each.find('='); equals != 0 && equals != each.npos) out.emplace_back(each.substr(0, equals), each.substr(equals + 1));
    };
#ifdef _WIN32
    wchar_t* const all = GetEnvironmentStringsW();
    for (const wchar_t* at = all; at && *at; at += wcslen(at) + 1) {
        const auto text = std::filesystem::path(at).u8string();
        add({text.begin(), text.end()});
    }
    if (all) FreeEnvironmentStringsW(all);
#else
    for (char** at = environ; at && *at; ++at) add(*at);
#endif
    return out;
}

#ifdef _WIN32
Result<Ran> run(const Command& command) {
    std::wstring line = L"\"" + command.program.wstring() + L"\"", block;
    for (const auto& argument : command.arguments) quote(line, base::pathOf(argument).wstring());
    for (const auto& [name, value] : command.variables) block += base::pathOf(name).wstring() + L"=" + base::pathOf(value).wstring() + L'\0';
    block += L'\0';
    SECURITY_ATTRIBUTES inherited{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
    Handle read, write, nothing;
    if (!CreatePipe(&read.value, &write.value, &inherited, 1 << 16)) return unstarted(command, lastError());
    SetHandleInformation(read.value, HANDLE_FLAG_INHERIT, 0);
    nothing.value = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &inherited, OPEN_EXISTING, 0, nullptr);
    if (nothing.value == INVALID_HANDLE_VALUE) nothing.value = nullptr;
    if (!nothing.value) return unstarted(command, lastError());
    // Only these two: without the list it would also get the pipes of programs that other threads start right now.
    HANDLE handed[]{nothing.value, write.value};
    SIZE_T bytes = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &bytes);
    std::vector<std::byte> room(bytes);
    STARTUPINFOEXW start{};
    start.StartupInfo.cb = sizeof(start);
    start.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    start.StartupInfo.hStdInput = nothing.value;
    start.StartupInfo.hStdOutput = start.StartupInfo.hStdError = write.value;
    start.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(room.data());
    if (!InitializeProcThreadAttributeList(start.lpAttributeList, 1, 0, &bytes)) return unstarted(command, lastError());
    struct List {
        LPPROC_THREAD_ATTRIBUTE_LIST value;
        ~List() { DeleteProcThreadAttributeList(value); }
    } const list{start.lpAttributeList};
    if (!UpdateProcThreadAttribute(list.value, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, handed, sizeof(handed), nullptr, nullptr)) return unstarted(command, lastError());
    PROCESS_INFORMATION made{};
    const auto folder = command.folder.wstring();
    if (!CreateProcessW(command.program.c_str(), line.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT | EXTENDED_STARTUPINFO_PRESENT,
                        command.variables.empty() ? nullptr : block.data(), folder.empty() ? nullptr : folder.c_str(), &start.StartupInfo, &made))
        return unstarted(command, lastError());
    Handle process{made.hProcess}, thread{made.hThread};
    write.close();
    Ran ran;
    // Peeks, because what the program itself started may hold the other end of the pipe.
    const auto drain = [&] {
        char buffer[4096];
        DWORD ready = 0, got = 0;
        while (PeekNamedPipe(read.value, nullptr, 0, nullptr, &ready, nullptr) && ready && ReadFile(read.value, buffer, DWORD(std::min<std::size_t>(ready, sizeof(buffer))), &got, nullptr) && got)
            ran.output.append(buffer, got);
    };
    while (WaitForSingleObject(process.value, 2) == WAIT_TIMEOUT) {
        drain();
        if (command.stop && command.stop()) {
            ran.stopped = true;
            TerminateProcess(process.value, 1);
            WaitForSingleObject(process.value, INFINITE);
            break;
        }
    }
    drain();
    DWORD code = 1;
    GetExitCodeProcess(process.value, &code);
    ran.code = int(code);
    std::erase(ran.output, '\r');
    return ran;
}
#else
Result<Ran> run(const Command& command) {
    const auto program = command.program.string(), folder = command.folder.string();
    std::vector<char*> arguments{const_cast<char*>(program.c_str())}, variables;
    for (const auto& argument : command.arguments) arguments.push_back(const_cast<char*>(argument.c_str()));
    arguments.push_back(nullptr);
    std::vector<std::string> texts;
    for (const auto& [name, value] : command.variables) texts.push_back(name + "=" + value);
    for (auto& text : texts) variables.push_back(text.data());
    variables.push_back(nullptr);
    int out[2], failed[2];  // The second says why it could not start, and closes when it did.
    if (pipe2(out, O_CLOEXEC)) return unstarted(command, {errno, std::generic_category()});
    if (pipe2(failed, O_CLOEXEC)) {
        const auto why = errno;
        close(out[0]), close(out[1]);
        return unstarted(command, {why, std::generic_category()});
    }
    const auto child = fork();
    if (child == 0) {  // Only calls that are safe while other threads hold locks.
        const int nothing = open("/dev/null", O_RDONLY);
        const bool ready = nothing >= 0 && dup2(nothing, 0) >= 0 && dup2(out[1], 1) >= 0 && dup2(out[1], 2) >= 0 && (folder.empty() || chdir(folder.c_str()) == 0);
        if (ready) {
            if (command.variables.empty()) execv(program.c_str(), arguments.data());
            else execve(program.c_str(), arguments.data(), variables.data());
        }
        const int why = errno;
        [[maybe_unused]] const auto told = write(failed[1], &why, sizeof(why));
        _exit(127);
    }
    const auto forked = errno;
    close(out[1]), close(failed[1]);
    int why = child < 0 ? forked : 0;
    if (child >= 0 && read(failed[0], &why, sizeof(why)) != ssize_t(sizeof(why))) why = 0;
    close(failed[0]);
    if (why) {
        close(out[0]);
        if (child > 0) waitpid(child, nullptr, 0);
        return unstarted(command, {why, std::generic_category()});
    }
    fcntl(out[0], F_SETFL, O_NONBLOCK);
    Ran ran;
    const auto drain = [&] {
        char buffer[4096];
        for (ssize_t got; (got = read(out[0], buffer, sizeof(buffer))) > 0;) ran.output.append(buffer, std::size_t(got));
    };
    int state = 0;
    while (waitpid(child, &state, WNOHANG) == 0) {
        drain();
        if (command.stop && command.stop()) {
            ran.stopped = true;
            kill(child, SIGKILL);
            waitpid(child, &state, 0);
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    drain();
    close(out[0]);
    ran.code = WIFEXITED(state) ? WEXITSTATUS(state) : 128 + WTERMSIG(state);
    std::erase(ran.output, '\r');
    return ran;
}
#endif
}
