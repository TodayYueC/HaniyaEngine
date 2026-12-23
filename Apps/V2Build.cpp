// haniya build: every generator, import, content node and shader of a project, once per change.
#include "V2Arguments.hpp"
#include "V2Command.hpp"
#include "V2Host.hpp"
#include "V2Shaders.hpp"
#include "V2Text.hpp"
#include "RendererDigest.inc"
#include "TextDigest.inc"
#include <haniya/base/Sha256.hpp>
#include <haniya/cook/Project.hpp>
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

cook::ShaderTool shaderTool(const runtime::ProjectManifest& manifest) {
    auto compilers = std::make_shared<Compilers>();
    const auto version = (*Compilers::Lease(*compilers)).version();
    return {version + ", renderer " + rendererDigest, [compilers, folder = manifest.shadersDir](cook::Context& context, const std::string& file) -> cook::Result<cook::Made> {
        const v2shaders::FileText files = [&](const std::string& path) -> base::Result<std::string> {
            const auto& bytes = context.read(path);
            if (auto* error = std::get_if<base::Error>(&bytes)) return *error;
            const auto& data = std::get<cook::Bytes>(bytes);
            return std::string(data.begin(), data.end());
        };
        const auto source = v2shaders::projectShader(file, files);
        if (auto* error = std::get_if<base::Error>(&source)) return *error;
        Compilers::Lease compiler(*compilers);
        (*compiler).setFiles(v2shaders::includes(folder, files));
        auto bytes = renderer::compileToBytes(*compiler, std::get<renderer::ShaderSource>(source));
        if (auto* error = std::get_if<base::Error>(&bytes)) return v2shaders::placed(std::move(*error), file);
        return cook::Made{std::get<cook::Bytes>(std::move(bytes))};
    }};
}

std::string digestOf(const fs::path& file) {
    std::error_code ec;
    return fs::is_regular_file(file, ec) ? base::sha256(v2host::readText(file)) : "absent";
}
}  // namespace

Json buildCommand(int argc, char** argv) {
    const std::string usage = "build [--cache <folder>] [--cache-size <MiB>] [--jobs <threads>] [--quality <name>] "
                              "[--show all|changed|<kind>|<node>] [--last] [--out <folder> [--map <file>] [--scripts auto|compiled|interpreted]] <project.haniya|dir>";
    const auto args = parse(argc, argv, usage, {"--cache", "--cache-size", "--jobs", "--quality", "--show", "--out", "--map", "--scripts"}, {"--last"});
    if (args.positional.size() != 1) throw std::invalid_argument(usage);
    const auto option = [&](const char* name, const std::string& fallback) {
        const auto it = args.options.find(name);
        return it == args.options.end() ? fallback : it->second;
    };
    cook::BuildOptions options;
    const auto cache = option("--cache", "");
    options.cache = fs::path(cache.begin(), cache.end());
    if (args.options.contains("--cache-size")) options.cacheMiB = number(args, "--cache-size", std::uint64_t{0});
    options.jobs = number(args, "--jobs", 0u);
    options.quality = option("--quality", options.quality);
    options.cancel = &stopped;
    options.out = fs::path(option("--out", ""));
    options.map = fs::path(option("--map", ""));
    if (!options.map.empty() && options.out.empty()) throw std::invalid_argument("--map belongs to --out");
    const auto scripts = option("--scripts", "auto");
    if (scripts == "compiled") options.scripts = cook::BuildOptions::Scripts::Compiled;
    else if (scripts == "interpreted") options.scripts = cook::BuildOptions::Scripts::Interpreted;
    else if (scripts != "auto") throw std::invalid_argument("--scripts is auto, compiled or interpreted, not " + scripts);
    if (args.options.contains("--scripts") && options.out.empty()) throw std::invalid_argument("--scripts belongs to --out");
    const auto show = option("--show", "changed");
    const auto& path = args.positional[0];
    if (args.options.contains("--last")) return Json::parse(cook::reportJson(v2host::require(cook::lastReport(path, options)), show));

    const auto manifest = v2host::require(runtime::loadProject(path));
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
    hosting.fonts = digestOf(sans) + digestOf(chinese) + textDigest;
    hosting.session = [&](const runtime::ProjectManifest& m) { return text.callbacks(m); };
    if (!v2shaders::projectShaders(manifest).empty()) hosting.shaders = shaderTool(manifest);

    const auto before = std::signal(SIGINT, onInterrupt);
    auto report = cook::build(path, hosting, options);
    std::signal(SIGINT, before);
    return Json::parse(cook::reportJson(v2host::require(std::move(report)), show));
}

Json traceCommand(int argc, char** argv) {
    const std::string usage = "trace <release.map.json> <dist/main.js:line:column | asset[/part] | object id[/member]>";
    const auto args = parse(argc, argv, usage);
    if (args.positional.size() != 2) throw std::invalid_argument(usage);
    return Json::parse(v2host::require(cook::trace(v2host::readText(args.positional[0]), args.positional[1])));
}
}  // namespace haniya
