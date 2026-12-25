#pragma once
// What the commands for v2 projects have in common on the command line.
#include <haniya/gpu/Gpu.hpp>
#include <algorithm>
#include <charconv>
#include <cstdlib>
#include <map>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace haniya {
inline std::string envLoader() {
#if defined(_MSC_VER)
    char* value = nullptr;
    std::size_t size = 0;
    std::string out;
    if (_dupenv_s(&value, &size, "HANIYA_VULKAN_LOADER") == 0 && value) {
        out = value;
        std::free(value);
    }
    return out;
#else
    const char* value = std::getenv("HANIYA_VULKAN_LOADER");
    return value ? value : "";
#endif
}

inline constexpr const char* flagHelp = "[--validation] [--require-validation] [--gpu <index or part of its name>]";

struct Arguments {
    bool validation = false, requireValidation = false;
    std::string gpu;
    std::vector<std::string> positional;
    std::map<std::string, std::string> options;
    std::vector<std::string> game;  // After "--", where a command passes them on to the game.
};

inline Arguments parse(int argc, char** argv, const std::string& usage, const std::vector<std::string>& options = {},
                       const std::vector<std::string>& switches = {}) {
    Arguments out;
    for (int i = 2; i < argc; ++i) {
        const std::string arg = argv[i];
        const auto value = [&]() -> std::string {
            if (++i >= argc) throw std::invalid_argument(arg + " needs a value; " + usage);
            return argv[i];
        };
        if (arg == "--" && std::find(switches.begin(), switches.end(), arg) != switches.end()) {
            out.game.assign(argv + i + 1, argv + argc);
            break;
        }
        if (arg == "--validation") out.validation = true;
        else if (arg == "--require-validation") out.validation = out.requireValidation = true;
        else if (arg == "--gpu") out.gpu = value();
        else if (std::find(options.begin(), options.end(), arg) != options.end()) out.options[arg] = value();
        else if (std::find(switches.begin(), switches.end(), arg) != switches.end()) out.options[arg] = "";
        else if (arg.starts_with("--")) throw std::invalid_argument("unknown option " + arg + "; " + usage);
        else out.positional.push_back(arg);
    }
    return out;
}

inline std::string option(const Arguments& args, const char* name, const std::string& fallback = {}) {
    const auto it = args.options.find(name);
    return it == args.options.end() ? fallback : it->second;
}

template<class T> T number(const Arguments& args, const std::string& name, T fallback) {
    const auto it = args.options.find(name);
    if (it == args.options.end()) return fallback;
    T out{};
    const auto& s = it->second;
    const auto [end, ec] = std::from_chars(s.data(), s.data() + s.size(), out);
    if (ec != std::errc{} || end != s.data() + s.size()) throw std::invalid_argument(name + " expects a number, not '" + s + "'");
    return out;
}

inline std::pair<std::uint32_t, std::uint32_t> sizeOf(const std::string& text) {
    const auto x = text.find('x');
    std::uint32_t w = 0, h = 0;
    if (x == text.npos || std::from_chars(text.data(), text.data() + x, w).ec != std::errc{} ||
        std::from_chars(text.data() + x + 1, text.data() + text.size(), h).ec != std::errc{})
        throw std::invalid_argument("--size expects WxH, such as 1280x720");
    return {w, h};
}

inline void expectNoMessages(const gpu::Instance& instance) {
    const auto d = instance.diagnostics();
    if (!d.errors && !d.warnings) return;
    std::ostringstream msg;
    msg << "vulkan validation failed: " << d.errors << " error(s), " << d.warnings << " warning(s)";
    for (std::size_t i = 0; i < std::min<std::size_t>(d.messages.size(), 8); ++i) msg << "\n  " << d.messages[i];
    throw std::runtime_error(msg.str());
}
}  // namespace haniya
