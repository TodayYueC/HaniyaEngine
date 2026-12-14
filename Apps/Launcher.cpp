// Desktop entry point. Keep console attachment and JSON output in the CLI.
#include <filesystem>
#include <string>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace fs = std::filesystem;

#ifdef _WIN32
int WINAPI WinMain(HINSTANCE, HINSTANCE, LPSTR, int) {
    std::wstring executable(32768,L'\0');
    auto count = GetModuleFileNameW(nullptr,executable.data(),DWORD(executable.size()));
    if (!count || count == executable.size()) return 1;
    executable.resize(count);
    const auto root = fs::path(executable).parent_path();
    const auto app = root/L"haniya.exe";
    std::wstring command = L"\"" + app.wstring() + L"\" edit Examples/Valley.json";
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    if (CreateProcessW(app.c_str(), command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW,
                       nullptr, root.c_str(), &startup, &process)) {
        CloseHandle(process.hThread);
        CloseHandle(process.hProcess);
        return 0;
    }
    MessageBoxW(nullptr,L"Cannot start haniya.exe. Check the editor installation.",L"HaniyaEngine",MB_ICONERROR);
    return 1;
}
#else
int main() {
    const auto root = fs::read_symlink("/proc/self/exe").parent_path();
    fs::current_path(root);
    execl("./haniya","haniya","edit","Examples/Valley.json",static_cast<char*>(nullptr));
    return 1;
}
#endif
