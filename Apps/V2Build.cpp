// haniya build: every generator, import, content node and shader of a project, once per change.
#include "BakePainter.hpp"
#include "V2Arguments.hpp"
#include "V2Command.hpp"
#include "V2Host.hpp"
#include "V2Shaders.hpp"
#include "V2Text.hpp"
#include "RendererDigest.inc"
#include "TextDigest.inc"
#include <haniya/base/Paths.hpp>
#include <haniya/base/Sha256.hpp>
#include <haniya/cook/Project.hpp>
#include <haniya/renderer/Library.hpp>
#include <csignal>

namespace haniya {
namespace {
using Json = nlohmann::json;
namespace fs = std::filesystem;

std::atomic<bool> stopped{false};
static_assert(std::atomic<bool>::is_always_lock_free);
extern "C" void onInterrupt(int) { stopped = true; }

// Slang compiles one module at a time per compiler, so each thread borrows its own.
class Compilers {
public:
    class Lease {
    public:
        explicit Lease(Compilers& from) : from_(from) {
            {
                std::scoped_lock guard(from.mutex_);
                if (!from.idle_.empty()) {
                    compiler_ = std::move(from.idle_.back());
                    from.idle_.pop_back();
                }
            }
            if (!compiler_) compiler_ = v2host::require(gpu::ShaderCompiler::create());
        }
        ~Lease() {
            compiler_->setFiles({});
            std::scoped_lock guard(from_.mutex_);
            from_.idle_.push_back(std::move(compiler_));
        }
        Lease(const Lease&) = delete;
        Lease& operator=(const Lease&) = delete;
        gpu::ShaderCompiler& operator*() const { return *compiler_; }

    private:
        Compilers& from_;
        std::unique_ptr<gpu::ShaderCompiler> compiler_;
    };

private:
    std::mutex mutex_;
    std::vector<std::unique_ptr<gpu::ShaderCompiler>> idle_;
};

cook::Result<cook::Made> compiled(Compilers& compilers, const std::string& folder, const v2shaders::FileText& files, const renderer::ShaderUse& use, bool withSource) {
    Compilers::Lease compiler(compilers);
    (*compiler).setFiles(v2shaders::includes(folder, files));
    auto bytes = renderer::compileToBytes(*compiler, use, withSource);
    if (auto* error = std::get_if<base::Error>(&bytes)) return std::move(*error);
    return cook::Made{std::get<cook::Bytes>(std::move(bytes))};
}
v2shaders::FileText textOf(cook::Context& context) {
    return [&context](const std::string& path) -> base::Result<std::string> {
        const auto& bytes = context.read(path);
        if (auto* error = std::get_if<base::Error>(&bytes)) return *error;
        const auto& data = std::get<cook::Bytes>(bytes);
        return std::string(data.begin(), data.end());
    };
}

cook::ShaderTool shaderTool(const runtime::ProjectManifest& manifest) {
    auto compilers = std::make_shared<Compilers>();
    // Games with a compiler combine their shaders with new ones, which takes the text.
    const bool text = manifest.build.shaderCompiler;
    cook::ShaderTool tool;
    tool.version = (*Compilers::Lease(*compilers)).version() + ", renderer " + rendererDigest + (text ? ", with text" : "");
    tool.compile = [=, folder = manifest.shadersDir](cook::Context& context, const std::string& file) -> cook::Result<cook::Made> {
        const auto source = v2shaders::projectShader(file, textOf(context));
        if (auto* error = std::get_if<base::Error>(&source)) return *error;
        auto made = compiled(*compilers, folder, textOf(context), {&std::get<0>(source)}, text);
        if (auto* error = std::get_if<base::Error>(&made)) return v2shaders::placed(std::move(*error), file);
        return made;
    };
    tool.library = [=, version = tool.version, folder = manifest.shadersDir](const std::vector<std::string>& files, const std::vector<script::ShaderCompileRequest>& asked,
                                                                          const content::FileReader& read) -> cook::Result<cook::ShaderTool::Library> {
        const auto sources = std::make_shared<std::vector<renderer::ShaderSource>>();
        for (const auto& file : files) {
            auto source = v2shaders::projectShader(file, [&](const std::string& path) -> base::Result<std::string> {
                auto bytes = read(path);
                if (auto* error = std::get_if<base::Error>(&bytes)) return *error;
                return std::string(std::get<0>(bytes).begin(), std::get<0>(bytes).end());
            });
            if (auto* error = std::get_if<base::Error>(&source)) return *error;
            sources->push_back(std::get<0>(std::move(source)));
        }
        for (const auto& source : asked)
            if (std::ranges::find(*sources, source) == sources->end()) sources->push_back(source);
        // Scripts may give several shaders one name, one after the other.
        const auto called = [&](const renderer::ShaderSource* s) {
            return !s ? std::string("standard") : s->name + (std::size_t(s - sources->data()) < files.size() ? "" : "@" + renderer::shaderDigest(*s).substr(0, 8));
        };
        const auto digest = [](const renderer::ShaderSource* s) { return s ? renderer::shaderDigest(*s) : std::string("none"); };
        cook::ShaderTool::Library out;
        for (const auto& use : renderer::usesOf(*sources)) {
            auto id = "shader:" + called(use.shader) + (use.fog ? "+" + called(use.fog) : "") + (use.output ? "+" + called(use.output) : "") + (use.skyCube ? " light" : "");
            out.parts.push_back(id);
            if (use.shader && !use.fog && !use.output && !use.skyCube && std::size_t(use.shader - sources->data()) < files.size()) continue;  // tool.compile did it.
            cook::Node node{std::move(id), "shader", "slang", version};
            node.params = {{"shader", digest(use.shader)}, {"fog", digest(use.fog)}, {"output", digest(use.output)}, {"skyCube", use.skyCube ? "true" : "false"}};
            // `use` points into the sources.
            node.run = [=, keep = sources](cook::Context& context) { return compiled(*compilers, folder, textOf(context), use, text && !use.fog && !use.output && !use.skyCube); };
            node.place = use.shader ? "shader " + use.shader->name : std::string{};
            out.nodes.push_back(std::move(node));
        }
        out.join = [sources, count = files.size()](const std::vector<std::shared_ptr<const cook::Bytes>>& products) {
            std::vector<std::span<const std::uint8_t>> parts;
            for (const auto& each : products) parts.emplace_back(*each);
            return renderer::joinLibraries(parts, std::span(*sources).first(count));
        };
        return out;
    };
    return tool;
}

std::string digestOf(const fs::path& file) {
    std::error_code ec;
    return fs::is_regular_file(file, ec) ? base::sha256(v2host::readText(file)) : "absent";
}
}  // namespace

std::string textHost() {
    const auto fonts = v2host::executableDirectory() / "fonts";
    return digestOf(fonts / "NotoSans-Regular.ttf") + digestOf(fonts / "NotoSansSC-Regular.otf") + textDigest;
}

namespace {
std::string option(const Arguments& args, const char* name, const std::string& fallback = {}) {
    const auto it = args.options.find(name);
    return it == args.options.end() ? fallback : it->second;
}
// What build and pack have in common.
cook::BuildOptions optionsOf(const Arguments& args) {
    cook::BuildOptions options;
    options.cache = base::pathOf(option(args, "--cache"));
    if (args.options.contains("--cache-size")) options.cacheMiB = number(args, "--cache-size", std::uint64_t{0});
    options.jobs = number(args, "--jobs", 0u);
    options.cancel = &stopped;
    options.out = base::pathOf(option(args, "--out"));
    options.map = base::pathOf(option(args, "--map"));
    const auto scripts = option(args, "--scripts", "auto");
    if (scripts == "compiled") options.scripts = cook::BuildOptions::Scripts::Compiled;
    else if (scripts == "interpreted") options.scripts = cook::BuildOptions::Scripts::Interpreted;
    else if (scripts != "auto") throw std::invalid_argument("--scripts is auto, compiled or interpreted, not " + scripts);
    return options;
}
Json build(const std::string& path, const cook::BuildOptions& options, const std::string& show) {
    const auto before = std::signal(SIGINT, onInterrupt);
    struct Restored {
        void (*handler)(int);
        ~Restored() { std::signal(SIGINT, handler); }
    } restored{before};
    const auto scripts = freshScripts(path, true, &stopped);
    const auto manifest = v2host::require(runtime::loadProject(base::pathOf(path)));
    const auto fonts = v2host::executableDirectory() / "fonts";
    const auto sans = fonts / "NotoSans-Regular.ttf", chinese = fonts / "NotoSansSC-Regular.otf";
    V2TextBridge text(sans, chinese);
    auto callbacks = text.callbacks(manifest);
    world::World world;
    render::Resources resources;
    if (auto error = callbacks.installExtra(world, resources)) v2host::fail(*error);
    cook::Hosting hosting;
    hosting.measureText = callbacks.measureText;
    hosting.textOutline = callbacks.textOutline;
    hosting.fonts = textHost();
    hosting.session = [&](const runtime::ProjectManifest& m) { return text.callbacks(m); };
    hosting.shaders = shaderTool(manifest);
    BakePainter painter;
    hosting.painter = [&](const runtime::ProjectManifest& m) { return painter.painter(m.shadersDir); };
    auto report = Json::parse(cook::reportJson(v2host::require(cook::build(base::pathOf(path), hosting, options)), show));
    if (!scripts.is_null()) report["typescript"] = scripts;
    return report;
}
}  // namespace

Json buildCommand(int argc, char** argv) {
    const auto usage = usageOf("build");
    const auto args = parse(argc, argv, usage, {"--cache", "--cache-size", "--jobs", "--quality", "--show", "--out", "--map", "--scripts"}, {"--last"});
    if (args.positional.size() != 1) throw std::invalid_argument(usage);
    auto options = optionsOf(args);
    options.quality = option(args, "--quality", options.quality);
    for (const char* name : {"--map", "--scripts"}) if (args.options.contains(name) && options.out.empty()) throw std::invalid_argument(std::string(name) + " belongs to --out");
    const auto show = option(args, "--show", "changed");
    if (args.options.contains("--last")) return Json::parse(cook::reportJson(v2host::require(cook::lastReport(base::pathOf(args.positional[0]), options)), show));
    return build(args.positional[0], options, show);
}

Json packCommand(int argc, char** argv) {
    const auto usage = usageOf("pack");
    const auto args = parse(argc, argv, usage, {"--cache", "--cache-size", "--jobs", "--out", "--zip", "--map", "--scripts", "--cjk-font"}, {"--no-run"});
    auto options = optionsOf(args);
    if (args.positional.size() != 1 || options.out.empty()) throw std::invalid_argument(usage);
    const auto here = v2host::executableDirectory();
    cook::Packaging how{here / "players", here / "fonts/NotoSansSC-Regular.otf"};
    how.zip = base::pathOf(option(args, "--zip"));
    how.run = !args.options.contains("--no-run");
    const auto wide = option(args, "--cjk-font", "auto");
    if (wide == "always") how.wide = cook::Packaging::WideFont::Always;
    else if (wide == "never") how.wide = cook::Packaging::WideFont::Never;
    else if (wide != "auto") throw std::invalid_argument("--cjk-font is auto, always or never, not " + wide);
    options.package = std::move(how);
    auto report = build(args.positional[0], options, "failed");
    if (!report.at("ok").get<bool>()) {
        if (!report.contains("error")) throw std::runtime_error("stopped; the earlier package was kept");
        const auto& error = report.at("error");
        throw std::runtime_error(error.value("path", "") + ": " + error.value("message", ""));
    }
    report.erase("nodes");
    return report;
}

Json verifyCommand(int argc, char** argv) {
    const auto usage = usageOf("verify");
    const auto args = parse(argc, argv, usage, {}, {"--no-run"});
    if (args.positional.size() != 1) throw std::invalid_argument(usage);
    const auto before = std::signal(SIGINT, onInterrupt);
    cook::Checking how;
    how.run = !args.options.contains("--no-run");
    how.stop = [] { return stopped.load(); };
    auto checked = cook::checkPackage(base::pathOf(args.positional[0]), how);
    std::signal(SIGINT, before);
    return Json::parse(cook::checkedJson(v2host::require(std::move(checked))));
}

Json traceCommand(int argc, char** argv) {
    const auto usage = usageOf("trace");
    const auto args = parse(argc, argv, usage);
    if (args.positional.size() != 2) throw std::invalid_argument(usage);
    return Json::parse(v2host::require(cook::trace(v2host::readText(args.positional[0]), args.positional[1])));
}
}  // namespace haniya
