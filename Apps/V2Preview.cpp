// haniya preview: the game in a window that follows changes to its TypeScript, shaders and scenes, and in which
// the scene can be changed by hand.
#include "BakePainter.hpp"
#include "DebugLines.hpp"
#include "FlyCamera.hpp"
#include "Png.hpp"
#include "PreviewControl.hpp"
#include <haniya/renderer/Baked.hpp>
#include <haniya/renderer/Library.hpp>
#include "SceneEditing.hpp"
#include "ScriptBuild.hpp"
#include "TextPanel.hpp"
#include "V2Arguments.hpp"
#include "V2Command.hpp"
#include "V2Host.hpp"
#include "V2Play.hpp"
#include "V2Shaders.hpp"
#include <haniya/base/Paths.hpp>
#include <haniya/cook/Reuse.hpp>
#include "ShaderMemory.hpp"
#include <SDL3/SDL.h>
#include <iostream>
#include <utility>

namespace haniya {
namespace {
using Json = nlohmann::json;
using Clock = std::chrono::steady_clock;
namespace fs = std::filesystem;

double since(Clock::time_point start) { return std::chrono::duration<double, std::milli>(Clock::now() - start).count(); }
std::string shown(const base::Error& error) { return error.path.empty() ? error.message : error.path + ": " + error.message; }
std::string format(const char* pattern, auto... values) {
    char text[256];
    std::snprintf(text, sizeof text, pattern, values...);
    return text;
}

struct Settings {
    PlayOptions play;
    fs::path record;             // Pictures of the window after every event.
    std::uint64_t events = 0;    // Ends after that many.
    std::optional<FlyCamera> camera;
    std::vector<std::string> arguments;  // For the game.
    bool control = false;        // Requests come through standard input.
};

class Preview {
public:
    explicit Preview(const Settings& settings)
        : settings_(settings), compiler_(v2host::require(gpu::ShaderCompiler::create())),
          play_(settings.play, v2host::require(renderer::bakedMaterials())), root_(play_.manifest().root), painter_(&play_.device()),
          lines_(play_.device(), *compiler_), handles_(play_.device(), *compiler_), editing_(play_, settings.play.project, settings.play.scene), panels_(play_.device(), *compiler_, settings.play.fonts),
          scripts_(root_ / "src", {".ts"}), packages_(root_ / "Packages", {".ts"}), shaders_(root_ / play_.manifest().shadersDir, {".slang", ".shader.json"}),
          project_(root_, {"project.haniya"}), scenes_(root_ / "Scenes", {".json"}),
          build_(root_, v2host::executableDirectory() / "typescript") {
        const auto& built = play_.manifest().built;  // Players of a release have what is compiled and nothing else.
        renderer::attachCompiler(play_.materials(), built && !built->shaderCompiler ? nullptr : compiler_.get());
        play_.mayClose = [this] { return !editing_.unsaved(); };
        play_.extend = [this](runtime::HostCallbacks& callbacks) {
            callbacks = editing_.prepare(std::move(callbacks));
            callbacks.painter = painter_.painter(play_.manifest().shadersDir);
            callbacks.warn = [said = std::set<std::string>()](const std::string& text) mutable {
                if (said.insert(text).second) std::cout << Json{{"event", "warning"}, {"text", text}}.dump() << std::endl;  // Every change of the scene finds the same again.
            };
            callbacks.print = [this](std::string_view level, std::string_view text) {
                const Json line{{"event", "log"}, {"level", level}, {"text", text}, {"tick", play_.session() ? play_.session()->simulation().tick().value : 0}};
                std::cout << line.dump(-1, ' ', false, Json::error_handler_t::replace) << std::endl;
            };
            if (reusing_) callbacks.loading = reusing_;
            callbacks.debugLines = [this](std::span<const script::DebugLine> lines) {
                lines_.add(lines, play_.session()->simulation().tick().value, play_.manifest().tickHz);
            };
        };
        play_.beforeStep = [this] { lines_.begin(play_.session()->simulation().tick().value); };
        play_.aim = [this](render::Frame& frame) {
            frame.cut |= std::exchange(cut_, false);
            if (editing_.on()) editing_.aim(frame);
            else if (camera_.on && !frame.views.empty()) frame.views[0].world = camera_.matrix();
        };
        editing_.tell = [this](Json what) {
            closing_ = false;
            problems_.erase("window");
            what["event"] = "edited";
            what["unsaved"] = editing_.unsaved();
            event(std::move(what));
        };
        editing_.wrong = [this](const std::string& text) {
            if (text.empty()) problems_.erase("scene");
            else report("scene", text);
        };
        handles_.thickness = 2.5f;
        play_.overlay = [this](gpu::CommandList& list, gpu::TextureHandle target, const render::Frame* frame) -> render::Status {
            if (frame)
                if (auto error = lines_.draw(list, target, *frame)) return error;
            if (frame && editing_.on()) {
                handles_.clear();
                handles_.add(editing_.lines(), 0, 1);
                if (auto error = handles_.draw(list, target, *frame)) return error;
            }
            const float scale = play_.window().displayScale();
            if (auto error = panels_.draw(list, target, TextPanels::Corner::TopLeft, facts(), scale)) return error;
            return panels_.draw(list, target, TextPanels::Corner::BottomLeft, mistakes(), scale);
        };
        play_.input().system.arguments = settings.arguments;
        if (settings.camera) {
            camera_ = *settings.camera;
            play_.holdMouse = true;
        }
    }
    ~Preview() { play_.stop(); }

    Json run() {
        if (!play_.manifest().built) rememberShaders(*compiler_, play_.manifest());
        compiler_->setFiles(v2shaders::includes(play_.manifest().shadersDir, v2shaders::projectFiles(play_.manifest())));
        const auto files = v2shaders::projectShaders(play_.manifest());
        std::vector<world::Status> compiled(files.size());
        play_.aside([&] {
            for (std::size_t i = 0; i < files.size(); ++i) compiled[i] = v2shaders::compileProjectShader(play_.manifest(), files[i], play_.materials());
        });
        for (std::size_t i = 0; i < files.size(); ++i) answered(files[i], compiled[i]);
        declare();
        reuse();
        rebuild();
        if (settings_.control) control_.start();
        auto last = Clock::now(), looked = last;
        while (!done()) {
            bool open = play_.poll([this](const platform::Event& event) { return take(event); });
            for (const auto& line : control_.take()) open = answer(line) && open;
            if (play_.quit() || !open) {
                if (!keepOpen()) {
                    if (play_.session() && !halted_ && !play_.quit())
                        if (auto error = play_.lastStep()) report("game", shown(*error));
                    break;
                }
            }
            const auto start = Clock::now();
            const double elapsed = std::chrono::duration<double, std::milli>(start - last).count();
            last = start;
            if (camera_.on) camera_.update(float(elapsed / 1000));
            if (editing_.on()) editing_.update(float(elapsed / 1000));
            if (since(looked) > 30) {
                looked = start;
                look();
            }
            if (auto built = build_.poll()) finished(*built);
            if (play_.session() && !halted_ && !paused_) {
                if (auto error = play_.advance()) {
                    halted_ = true;
                    report("game", shown(*error));
                }
            } else {
                play_.rest();
            }
            const double steps = since(start);
            const auto stats = play_.draw();
            if (!stats) SDL_Delay(16);
            measure(elapsed, steps, since(start) - steps, stats);
            play_.pace();
        }
        return {{"events", count_}, {"device", play_.device().adapter().name}, {"unsaved", editing_.unsaved()}};
    }

    gpu::Instance& instance() { return play_.instance(); }
    void close() { play_.stop(); }

private:
    bool done() const { return settings_.events && count_ >= settings_.events; }

    // Another program follows the preview through these lines.
    void event(Json what) {
        ++count_;
        if (!settings_.record.empty()) {
            (void)play_.draw();
            const auto name = settings_.record / (std::to_string(count_) + "-" + what.at("event").get<std::string>() + ".png");
            writePng(play_.picture(), name, int(play_.window().pixelWidth()), int(play_.window().pixelHeight()));
            what["picture"] = base::pathText(name);
        }
        std::cout << what.dump() << std::endl;
    }
    void report(const std::string& source, const std::string& text) {
        if (problems_[source] == text) return;
        problems_[source] = text;
        event({{"event", "error"}, {"source", source}, {"text", text}});
    }
    std::vector<TextPanels::Line> mistakes() const {
        std::vector<TextPanels::Line> lines;
        for (const auto& [source, text] : problems_) {
            if (source != "window" && source != "scene" && source != "cache")
                lines.push_back({source == "game" ? "The game stopped. It starts again after the next change, or with F5."
                                 : source == "types" ? "types: the game runs with these scripts, but they do not pass the check." : source + ": the last version that worked is shown.", {1, .45f, .4f, 1}});
            lines.push_back({text.size() > 1500 ? text.substr(0, text.find('\n', 1200)) + "\n..." : text});
        }
        return lines;
    }

    // Closing with changes that are not saved needs to be done twice.
    bool keepOpen() {
        if (play_.quit()) restart();
        editing_.finishDrag();
        if (!editing_.unsaved() || std::exchange(closing_, true)) return false;
        report("window", "Changes to the scene are not saved. Ctrl+S in the editing mode (F6) saves them; closing the window once more drops them.");
        return true;
    }

    // False when it asks to close the window.
    bool answer(const std::string& line) {
        Json out{{"event", "answer"}};
        bool open = true;
        try {
            const auto request = Json::parse(line);
            const auto op = request.at("op").get<std::string>();
            if (op == "input") {
                for (const auto& e : input_.events(request)) if (!take(e)) (void)play_.pass(e);
                out["answer"] = editing_.state();
            } else if (op == "state") {
                out["answer"] = editing_.state();
                const auto s = std::exchange(asked_, {});
                const double n = std::max(s.frames, 1u);
                out["answer"]["frames"] = {{"count", s.frames}, {"ms", s.frame / n}, {"worstMs", s.worst}, {"stepsMs", s.steps / n}, {"drawMs", s.draw / n}, {"gpuMs", play_.gpuMs()}};
                const auto sound = play_.audio().mixer().stats();
                out["answer"]["sound"] = {{"output", play_.audio().available()}, {"playing", sound.active}, {"ranOut", sound.starved}};
            } else if (op == "close") {
                open = false;
            } else {
                out["answer"] = editing_.run(request);
            }
        } catch (const base::Error& error) {
            out["error"] = shown(error);
        } catch (const std::exception& error) {
            out["error"] = error.what();
        }
        event(std::move(out));
        return open;
    }

    // The project apart from what it says about scenes, which can change while the game goes on.
    std::string rest() const {
        std::ifstream in(play_.manifest().manifestPath, std::ios::binary);
        const std::string text{std::istreambuf_iterator<char>(in), {}};
        auto json = Json::parse(text, nullptr, false);
        if (!json.is_object()) return text;
        for (const char* key : {"assets", "scenes", "startScene"}) json.erase(key);
        return json.dump();
    }

    void follow() {
        const auto start = Clock::now();
        if (auto error = editing_.follow()) {
            broken_ = true;
            return report("scene", shown(*error));
        }
        broken_ = false;
        problems_.erase("scene");
        note(format("Scene reloaded in %.0f ms; F5 starts the game anew", since(start)));
        event({{"event", "reloaded"}, {"scene", true}, {"ms", since(start)}});
    }

    void declare() {
        base::Result<std::string> text;
        play_.aside([&] { text = runtime::Session::dumpDts(root_); });
        if (auto* error = std::get_if<base::Error>(&text)) return report("project", shown(*error));
        problems_.erase("project");
        build_.declarations = std::get<std::string>(std::move(text));
    }

    // Static content whose code did not change comes from the build cache.
    void reuse() {
        reusing_ = nullptr;
        const auto manifest = runtime::loadProject(root_);
        if (!std::holds_alternative<runtime::ProjectManifest>(manifest)) return;  // Starting the game says what is wrong.
        decltype(cook::reuseGenerators(std::get<runtime::ProjectManifest>(manifest), textHost())) made;
        play_.aside([&] { made = cook::reuseGenerators(std::get<runtime::ProjectManifest>(manifest), textHost(), [this](std::vector<std::string> lines) { slow_ = std::move(lines); }); });
        if (auto* error = std::get_if<base::Error>(&made)) return report("cache", shown(*error));
        problems_.erase("cache");
        reusing_ = std::get<0>(std::move(made));
    }

    bool compile(const fs::path& file) { return answered(file, v2shaders::compileProjectShader(play_.manifest(), file, play_.materials())); }
    bool answered(const fs::path& file, const world::Status& error) {
        const auto name = "Shaders/" + base::pathText(file.filename());
        if (error) {
            report(name, shown(*error));
            return false;
        }
        problems_.erase(name);
        return true;
    }

    void look() {
        const bool packages = !packages_.changed().empty();
        if (!scripts_.changed().empty() || packages) rebuild();
        std::set<fs::path> shaders;
        const auto start = Clock::now();
        for (auto file : shaders_.changed()) {
            if (file.parent_path() != root_ / play_.manifest().shadersDir) {  // Any material may include it.
                for (const auto& each : v2shaders::projectShaders(play_.manifest())) shaders.insert(each);
                continue;
            }
            if (file.extension() == ".json") file.replace_extension().replace_extension(".slang");
            std::error_code ec;
            if (fs::is_regular_file(file, ec)) shaders.insert(file);
            else problems_.erase("Shaders/" + base::pathText(file.filename()));
        }
        Json good = Json::array();
        for (const auto& file : shaders)
            if (compile(file)) good.push_back(base::pathText(file.filename()));
        if (!good.empty()) {
            note(format("Shader reloaded in %.0f ms", since(start)));
            if (!play_.session() || halted_) restart();
            else event({{"event", "reloaded"}, {"shaders", good}, {"ms", since(start)}});
        }
        const auto files = scenes_.changed();
        const bool scenes = !files.empty(), project = !project_.changed().empty();
        if (project && rest() != rest_) {
            declare();
            reuse();
            restart();
        } else if (scenes || project) {
            if (!play_.session() || halted_ || !editing_.ready()) restart();
            else if (editing_.changedOutside() || editing_.others(files) || broken_) follow();  // Not what was saved here.
        }
    }

    void rebuild() {
        if (play_.manifest().entry.empty() || !fs::is_directory(root_ / "src")) return restart();  // Nothing to build.
        build_.start();
        buildStart_ = Clock::now();
    }

    void finished(const ScriptBuild::Result& built) {
        if (built.stage == ScriptBuild::Result::Stage::Checked) {  // The game already runs with these scripts.
            if (!built.good) return report("types", built.text);
            problems_.erase("types");
            return event({{"event", "checked"}, {"ms", since(buildStart_)}});
        }
        if (!built.good) {
            report("scripts", built.text);
            if (!play_.session() && !halted_) restart();  // What the last good build left.
            return;
        }
        problems_.erase("scripts");
        if (!play_.session() || halted_) return restart();
        if (auto error = play_.session()->reload()) return report("scripts", shown(*error));
        note(format("Scripts reloaded in %.0f ms; F5 starts the game anew", since(buildStart_)));
        loaded({{"event", "reloaded"}, {"scripts", true}, {"ms", since(buildStart_)}});
    }

    void restart() {
        problems_.erase("game");
        lines_.clear();
        halted_ = false;
        cut_ = true;
        const auto start = Clock::now();
        rest_ = rest();
        if (auto error = play_.start()) {
            halted_ = true;
            return report("game", shown(*error));
        }
        if (!play_.session()) return;  // The window was closed.
        if (auto error = editing_.attach()) report("scene", shown(*error));
        else problems_.erase("scene");
        // One step, so that there is something to see.
        if (auto error = play_.step()) {
            halted_ = true;
            return report("game", shown(*error));
        }
        loaded({{"event", "started"}, {"ms", since(start)}});
    }

    bool take(const platform::Event& event) {
        if (const auto* key = std::get_if<platform::KeyEvent>(&event)) {
            const int number = int(key->key) - int(platform::Key::F1) + 1;
            if (number >= 1 && number <= 6) {
                if (key->down && !key->repeat) command(number);
                return true;
            }
        }
        if (!editing_.on()) return camera_.on && camera_.take(event);
        try {
            return editing_.take(event);
        } catch (const base::Error& error) {
            report("scene", shown(error));
            return true;
        }
    }

    void edit() {
        if (editing_.on()) {
            editing_.leave();
            paused_ = pausedBefore_;
            cut_ = true;
            return;
        }
        if (!play_.session()) return note("There is no game to edit");
        play_.rest();  // Shows where everything is now, not between two steps.
        const auto frame = v2host::require(play_.session()->extract(0, 1));
        auto from = *frame;
        if (camera_.on && !from.views.empty()) from.views[0].world = camera_.matrix();
        camera_.on = false;
        pausedBefore_ = std::exchange(paused_, true);
        editing_.enter(from);
    }

    void command(int number) {
        if (number == 6) edit();
        if (number == 1 && !editing_.on()) {
            cut_ = true;
            if (camera_.on) {
                camera_.on = false;
                play_.releaseMouse();
            } else if (play_.session()) {
                const auto frame = v2host::require(play_.session()->extract(0, 1));
                if (frame->views.empty()) return note("There is no camera to start from");
                camera_.start(frame->views[0].world);
                play_.holdMouse = true;
                play_.clearInput();
                if (auto error = play_.window().setMouseLocked(true)) note(shown(*error));
            }
        }
        if (number == 2) hidden_ = !hidden_;
        if (number == 3) lines_.visible = !lines_.visible;
        if (number == 4) paused_ = !paused_;
        if (number == 5) restart();
    }

    void loaded(Json what) {
        if (!slow_.empty()) what["slowStart"] = slow_;
        event(std::move(what));
    }
    void note(std::string text) {
        note_ = std::move(text);
        noted_ = Clock::now();
    }

    // Numbers that can be read: means over a quarter of a second, and the slowest frame of it.
    void measure(double frame, double steps, double draw, const std::optional<renderer::Stats>& stats) {
        for (auto* s : {&sum_, &asked_}) {
            s->frames++;
            s->frame += frame;
            s->steps += steps;
            s->draw += draw;
            s->worst = std::max(s->worst, frame);
        }
        if (sum_.frame < 250) return;
        const auto s = std::exchange(sum_, {});
        const double n = s.frames;
        numbers_.clear();
        numbers_.push_back({format("%.0f fps   %.1f ms, worst %.1f ms", 1000 * n / s.frame, s.frame / n, s.worst)});
        numbers_.push_back({format("game %.2f ms   drawing %.2f ms   GPU %.2f ms", s.steps / n, s.draw / n, play_.gpuMs())});
        if (stats && play_.session())
            numbers_.push_back({format("%u x %u   %u draws   step %llu", play_.window().pixelWidth(), play_.window().pixelHeight(), unsigned(stats->drawCalls),
                                       static_cast<unsigned long long>(play_.session()->simulation().tick().value))});
    }

    std::vector<TextPanels::Line> facts() const {
        if (hidden_) return {};
        auto lines = editing_.on() ? editing_.facts() : numbers_;
        if (build_.running()) lines.push_back({"Building and checking TypeScript...", {1, .8f, .35f, 1}});
        else if (note_.size() && since(noted_) < 4000) lines.push_back({note_, {.55f, .9f, .6f, 1}});
        if (paused_ && !editing_.on()) lines.push_back({"Paused", {1, .8f, .35f, 1}});
        if (!editing_.on()) lines.push_back({camera_.on ? format("WASD QE mouse: fly, wheel: %.1f m/s   F1 back to the game", camera_.speed)
                                    : "F1 free camera   F2 hide this   F3 debug lines   F4 pause   F5 start anew   F6 edit the scene", {.6f, .65f, .7f, 1}});
        return lines;
    }

    Settings settings_;
    std::unique_ptr<gpu::ShaderCompiler> compiler_;
    V2Play play_;
    fs::path root_;
    BakePainter painter_;
    DebugLines lines_, handles_;
    SceneEditing editing_;
    ControlLines control_;
    ControlInput input_;
    TextPanels panels_;
    FileWatch scripts_, packages_, shaders_, project_, scenes_;
    ScriptBuild build_;
    std::vector<std::string> slow_;  // As in V2Host::slowContent.
    std::shared_ptr<script::LoadWatch> reusing_;
    Clock::time_point buildStart_, noted_;
    FlyCamera camera_;
    std::map<std::string, std::string> problems_;
    std::vector<TextPanels::Line> numbers_;
    std::string note_, rest_;
    struct Sum { std::uint32_t frames = 0; double frame = 0, steps = 0, draw = 0, worst = 0; } sum_, asked_;  // Since the last numbers, and since the last "state".
    std::uint64_t count_ = 0;
    bool halted_ = false, paused_ = false, hidden_ = false, cut_ = false, pausedBefore_ = false, closing_ = false, broken_ = false;
};
}  // namespace

nlohmann::json previewCommand(int argc, char** argv) {
    const auto usage = usageOf("preview");
    const auto args = parse(argc, argv, usage, {"--size", "--seed", "--camera", "--record", "--events", "--scene"}, {"--hidden", "--control", "--"});
    if (args.positional.size() != 1) throw std::invalid_argument(usage);
    Settings settings;
    auto& play = settings.play;
    play.project = args.positional[0];
    play.fonts = v2host::executableDirectory() / "fonts";
    play.gpu = args.gpu;
    play.hidden = args.options.contains("--hidden");
    play.validation = args.validation;
    play.scene = option(args, "--scene");
    settings.control = args.options.contains("--control");
    play.loader = args.validation ? envLoader() : "";
    play.timing = true;
    settings.arguments = args.game;
    settings.events = number(args, "--events", std::uint64_t{0});
    if (const auto it = args.options.find("--size"); it != args.options.end()) std::tie(play.width, play.height) = sizeOf(it->second);
    if (const auto it = args.options.find("--seed"); it != args.options.end()) play.seed = seedOf(it->second);
    if (const auto it = args.options.find("--record"); it != args.options.end()) {
        settings.record = it->second;
        fs::create_directories(settings.record);
    }
    if (const auto it = args.options.find("--camera"); it != args.options.end()) {
        auto& camera = settings.camera.emplace();
        std::istringstream text(it->second);
        char comma[4]{};
        text >> camera.position.x >> comma[0] >> camera.position.y >> comma[1] >> camera.position.z >> comma[2] >> camera.yaw >> comma[3] >> camera.pitch;
        if (!text || std::string_view(comma, 4) != ",,,," || !(text >> std::ws).eof())
            throw std::invalid_argument("--camera expects x,y,z,yaw,pitch with the angles in radians");
        camera.begin();
    }
    Preview preview(settings);
    if (args.requireValidation && !preview.instance().validating())
        throw std::runtime_error("vulkan validation layer required (--require-validation) but unavailable");
    auto result = preview.run();
    preview.close();
    if (args.validation) expectNoMessages(preview.instance());
    return result;
}
}  // namespace haniya
