#include "V2VulkanPlayer.hpp"
#include "Recordings.hpp"
#include "V2Play.hpp"
#include "V2Server.hpp"
#include "V2Shaders.hpp"
#include <haniya/base/Paths.hpp>
#include <haniya/renderer/Baked.hpp>
#include <haniya/renderer/Library.hpp>
#include <SDL3/SDL.h>
#include <array>
#include <charconv>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <optional>
#include <stdexcept>
#include <string_view>
#include <vector>

namespace haniya {
namespace {
namespace fs = std::filesystem;

void check(const std::optional<base::Error>& error) {
    if (error) throw std::runtime_error(error->path + ": " + error->message);
}
template<class T> T get(base::Result<T> result) {
    if (auto* error = std::get_if<base::Error>(&result)) check(*error);
    return std::get<T>(std::move(result));
}

fs::path exeDirectory() {
    const auto* path = SDL_GetBasePath();
    if (!path) return fs::current_path();
    return fs::path(reinterpret_cast<const char8_t*>(path));
}

bool parseWxH(std::string_view s, std::uint32_t& w, std::uint32_t& h) {
    const auto x = s.find('x');
    if (x == std::string_view::npos) return false;
    const auto a = s.substr(0, x), b = s.substr(x + 1);
    auto r1 = std::from_chars(a.data(), a.data() + a.size(), w);
    auto r2 = std::from_chars(b.data(), b.data() + b.size(), h);
    return r1.ec == std::errc{} && r1.ptr == a.data() + a.size() &&
           r2.ec == std::errc{} && r2.ptr == b.data() + b.size() &&
           w > 0 && h > 0 && w <= 16384 && h <= 16384;
}
// Where the time between two pictures went, for --times.
class FrameTimes {
public:
    void begin() { start_ = Clock::now(); }
    void stepped() { stepped_ = Clock::now(); }
    void drawn(std::uint64_t tick) {
        const auto now = Clock::now();
        const auto ms = [](Clock::duration d) { return std::chrono::duration<double, std::milli>(d).count(); };
        rows_.push_back({double(tick), last_ ? ms(now - *last_) : ms(now - start_), ms(stepped_ - start_), ms(now - stepped_)});
        last_ = now;
    }
    void save(const fs::path& path) const {
        std::ofstream out(path);
        out << "{\"columns\":[\"step\",\"sinceLastMs\",\"gameMs\",\"drawMs\"],\"rows\":[";
        for (std::size_t i = 0; i < rows_.size(); ++i)
            out << (i ? ",[" : "[") << std::uint64_t(rows_[i][0]) << ',' << rows_[i][1] << ',' << rows_[i][2] << ',' << rows_[i][3] << ']';
        out << "]}\n";
        if (!out.flush()) throw std::runtime_error("could not write " + base::pathText(path));
    }
private:
    using Clock = std::chrono::steady_clock;
    Clock::time_point start_, stepped_;
    std::optional<Clock::time_point> last_;
    std::vector<std::array<double, 4>> rows_;
};
}  // namespace

bool shouldRunV2Player(int argc, char** argv) {
    for (int i = 1; i < argc; ++i) {
        const std::string_view a = argv[i];
        if (a == "--v2" || a == "--server" || a == "--") return true;
        if (!a.starts_with("--") && runtime::isV2Project(fs::path(a))) return true;
    }
    // A packed game gets options and no project.
    return runtime::isV2Project(exeDirectory() / "project.haniya");
}

int runV2VulkanPlayer(int argc, char** argv) try {
    using Clock = std::chrono::steady_clock;
    const auto startTime = Clock::now();
    bool smoke = false, startup = false, hidden = false;
    std::uint64_t maxTicks = 0;
    std::uint32_t resizeW = 0, resizeH = 0;
    fs::path projectPath, dataPath, timesPath, replayPath, recordPath;
    std::string gpu;
    std::vector<std::string> arguments;
    bool server = false;
    std::uint64_t seed = newSeed();

    for (int i = 1; i < argc; ++i) {
        const std::string_view a = argv[i];
        if (a == "--v2") continue;
        if (a == "--") {  // The rest is for the game.
            arguments.assign(argv + i + 1, argv + argc);
            break;
        }
        if (a == "--server") { server = true; continue; }
        if (a == "--smoke") { smoke = true; hidden = true; }
        else if (a == "--startup") { startup = true; smoke = true; hidden = true; }
        else if (a == "--hidden") { hidden = true; }
        else if (a == "--ticks" && i + 1 < argc) {
            const std::string_view v = argv[++i];
            auto r = std::from_chars(v.data(), v.data() + v.size(), maxTicks);
            if (r.ec != std::errc{} || r.ptr != v.data() + v.size() || maxTicks == 0)
                throw std::invalid_argument("--ticks expects a positive integer");
        } else if (a == "--seed" && i + 1 < argc) {
            seed = seedOf(argv[++i]);  // The same random numbers again.
        } else if (a == "--gpu" && i + 1 < argc) {
            gpu = argv[++i];
        } else if (a == "--data" && i + 1 < argc) {
            dataPath = fs::path(argv[++i]);  // Instead of the user's own folder.
        } else if (a == "--times" && i + 1 < argc) {
            timesPath = fs::path(argv[++i]);  // Of every frame, as JSON.
        } else if (a == "--replay" && i + 1 < argc) {
            replayPath = fs::path(argv[++i]);  // Plays a recording and says whether the game went the same way.
        } else if (a == "--record" && i + 1 < argc) {
            recordPath = fs::path(argv[++i]);  // Keeps what the player does, also when the game breaks.
        } else if (a == "--resize" && i + 1 < argc) {
            if (!parseWxH(argv[++i], resizeW, resizeH))
                throw std::invalid_argument("--resize expects WxH (e.g. 640x360)");
        } else if (a.starts_with("--")) {
            throw std::invalid_argument("unknown v2 player option: " + std::string(a));
        } else {
            projectPath = fs::path(a);
        }
    }
    if (projectPath.empty()) projectPath = exeDirectory() / "project.haniya";

    if (server) {
        runServer({projectPath, dataPath, exeDirectory() / "fonts", std::move(arguments), seed, maxTicks});
        return 0;
    }

    auto materials = get(renderer::bakedMaterials());
    const auto manifest = get(runtime::loadProject(projectPath));
#if defined(HANIYA_SHADER_COMPILER)
    const auto compiler = get(gpu::ShaderCompiler::create());
    compiler->setFiles(v2shaders::includes(manifest.shadersDir, v2shaders::projectFiles(manifest)));
    renderer::attachCompiler(*materials, compiler.get());
    if (!manifest.built) check(v2shaders::loadProjectShaders(manifest, *materials));
#else
    if (!manifest.built && !v2shaders::projectShaders(manifest).empty())
        throw std::runtime_error(manifest.shadersDir + ": the player runs what haniya build --out writes, with compiled shaders; haniya preview runs the project itself");
#endif
    if (!replayPath.empty() && !recordPath.empty()) throw std::invalid_argument("--replay and --record are not for the same run");
    const auto replay = replayPath.empty() ? nullptr : recordings::load(replayPath);
    V2Play play({projectPath, dataPath, exeDirectory() / "fonts", {}, gpu, replay, 0, 0, seed, {}, hidden}, std::move(materials));
    play.input().system.arguments = std::move(arguments);
    play.extend = [counted = maxTicks > 0](runtime::HostCallbacks& callbacks) {
        callbacks.waitForRequests = counted;  // Counted steps follow no clock, as those of `haniya v2`.
        callbacks.print = [](std::string_view level, std::string_view line) {
            std::fprintf(level == "log" ? stdout : stderr, "%.*s\n", int(line.size()), line.data());
            std::fflush(stdout);
        };
    };
    check(play.start());
    if (!play.session()) return 0;  // The window was closed while the game opened.
    const auto readyTime = Clock::now();
    struct Record {
        runtime::Session* session;
        const fs::path& path;
        ~Record() {
            if (path.empty()) return;
            try {
                (void)recordings::save(path, get(session->recordFinish()));
            } catch (const std::exception& e) {
                std::fprintf(stderr, "%s\n", e.what());
            }
        }
    } record{play.session(), recordPath};
    if (!recordPath.empty()) check(play.session()->recordStart(manifest.tickHz));
    FrameTimes times;
    bool didResize = false;
    const auto tick = [&] { return play.session()->simulation().tick().value; };

    for (;;) {
        times.begin();
        if (!play.poll() && !smoke) {
            check(play.lastStep());
            break;
        }
        check(smoke || maxTicks > 0 || replay ? play.step() : play.advance());
        if (!replay && play.quit()) break;
        times.stepped();
        const auto stats = play.draw();
        if (!stats) {
            if (hidden) throw std::runtime_error("no drawable swapchain image");
            SDL_Delay(16);
            continue;
        }
        if (!stats->fallbacks.empty()) throw std::runtime_error("missing player shader: " + stats->fallbacks.front());
        times.drawn(tick());
        if (!smoke) play.pace();

        if (startup) {
            const auto presented = Clock::now();
            const auto& work = play.session()->host().contentWork();
            const auto counts = [](const std::array<std::uint64_t, 3>& n) {
                return "[" + std::to_string(n[0]) + "," + std::to_string(n[1]) + "," + std::to_string(n[2]) + "]";  // static, load, dynamic
            };
            std::printf("{\"readyMs\":%.3f,\"firstPresentMs\":%.3f,\"content\":{\"packed\":%llu,\"generators\":%s,\"evaluated\":%s}}\n",
                        std::chrono::duration<double, std::milli>(readyTime - startTime).count(),
                        std::chrono::duration<double, std::milli>(presented - startTime).count(),
                        static_cast<unsigned long long>(work.packed), counts(work.generators).c_str(), counts(work.evaluated).c_str());
        }
        if (!didResize && resizeW > 0 && resizeH > 0 && tick() >= 1) {
            play.window().setSize(resizeW, resizeH);
            didResize = true;
        }
        if (smoke || (maxTicks > 0 && tick() >= maxTicks) || (replay && play.session()->replayed())) break;
    }

    if (!timesPath.empty()) times.save(timesPath);
    if (replay) {
        auto said = recordings::report(play.session()->replayReport());
        said["step"] = tick(), said["steps"] = replay->ticks;
        std::printf("%s\n", nlohmann::json{{"replay", std::move(said)}}.dump().c_str());
        if (!play.session()->replayReport().matches()) return 1;
    }
    if (didResize && !startup) {
        (void)play.poll();
        const auto& in = play.input();
        std::printf("{\"logical\":[%u,%u],\"pixel\":[%u,%u]}\n", in.logicalWidth, in.logicalHeight, in.width, in.height);
    }
    return 0;
} catch (const std::exception& error) {
    std::fprintf(stderr, "%s\n", error.what());
    return 1;
}

}  // namespace haniya
