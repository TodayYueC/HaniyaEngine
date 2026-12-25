#include "V2Server.hpp"
#include "V2Data.hpp"
#include "V2Text.hpp"
#include <haniya/runtime/Session.hpp>
#include <haniya/world/Clock.hpp>
#include <SDL3/SDL_timer.h>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <stdexcept>
#if defined(_WIN32)
#define NOMINMAX
#include <windows.h>
#endif

namespace haniya {
namespace {
using Clock = std::chrono::steady_clock;

template<class T> T require(base::Result<T> result) {
    if (auto* e = std::get_if<base::Error>(&result)) throw std::runtime_error(e->path + ": " + e->message);
    return std::get<T>(std::move(result));
}

// Somebody wants the server to stop. It still takes one step and finishes what it writes.
class Stopping {
    static inline std::atomic<bool> asked_{false}, over_{false};
#if defined(_WIN32)
    static BOOL WINAPI told(DWORD what) {
        asked_ = true;
        // For these Windows ends the program as soon as this returns, or after a few seconds.
        if (what == CTRL_CLOSE_EVENT || what == CTRL_LOGOFF_EVENT || what == CTRL_SHUTDOWN_EVENT)
            while (!over_) Sleep(10);
        return TRUE;
    }

public:
    Stopping() { SetConsoleCtrlHandler(told, TRUE); }
#else
    static void told(int) { asked_ = true; }

public:
    Stopping() {
        std::signal(SIGINT, told);
        std::signal(SIGTERM, told);
    }
#endif
    ~Stopping() { over_ = true; }
    bool asked() const { return asked_; }
};
}  // namespace

void runServer(const ServerOptions& options) {
    const auto manifest = require(runtime::loadProject(options.project));
    const auto say = [json = options.json](std::string_view event, std::string_view level, std::string_view text) {
        if (json) {
            nlohmann::json line{{"event", event}, {"text", text}};
            if (!level.empty()) line["level"] = level;
            const auto out = line.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
            std::fprintf(stdout, "%s\n", out.c_str());
        } else {
            std::fprintf(level == "log" || level.empty() ? stdout : stderr, "%.*s\n", int(text.size()), text.data());
        }
        std::fflush(stdout);
    };
    bool quit = false;
    const V2TextBridge text(options.fonts / "NotoSans-Regular.ttf", options.fonts / "NotoSansSC-Regular.otf");
    auto callbacks = text.callbacks(manifest);
    runtime::seeNothing(callbacks);
    callbacks.print = [&](std::string_view level, std::string_view line) { say("log", level, line); };
    callbacks.warn = [&](const std::string& what) { say("log", "warn", what); };
    callbacks.setWindow = [&](const script::WindowRequest& request) -> world::Status {
        quit |= request.quit;
        return {};
    };
    callbacks.userFolder = options.data.empty() ? require(V2Data::forProject(manifest.id.text())).files().parent_path() / "server" : options.data;

    const Stopping stopping;
    const auto session = require(runtime::Session::open(manifest.manifestPath, options.seed, std::move(callbacks)));
    auto input = session->input();
    input.system.server = true;
    input.system.arguments = options.arguments;
    input.focused = false;
    session->setInput(input);
    auto clock = require(world::FixedClock::make(manifest.tickHz, std::max(8u, manifest.tickHz / 8)));
    say("started", "", manifest.name + " runs without a window; Ctrl+C stops it");

    const std::uint64_t period = 1000000000ull / manifest.tickHz;
    auto last = Clock::now();
    while (!quit) {
        const auto now = Clock::now();
        const auto due = require(clock.advance(std::chrono::duration_cast<std::chrono::nanoseconds>(now - last)));
        last = now;
        for (std::uint32_t i = 0; i < due.steps && !quit; ++i) (void)require(session->step());
        if (quit) break;
        if (stopping.asked() || (options.ticks && session->simulation().tick().value >= options.ticks)) {
            input.closing = true;
            session->setInput(input);
            (void)require(session->step());
            break;
        }
        const auto rest = std::uint64_t((1 - double(due.alpha)) * double(period));
        SDL_DelayNS(std::max<std::uint64_t>(rest, 100000));
    }
    say("stopped", "", "stopped after " + std::to_string(session->simulation().tick().value) + " steps");
}
}  // namespace haniya
