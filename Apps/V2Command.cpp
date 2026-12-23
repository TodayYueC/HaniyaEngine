#include "V2Command.hpp"
#include "V2Arguments.hpp"
#include "V2Host.hpp"
#include "V2Test.hpp"
#include <algorithm>

namespace haniya {
namespace {
using Json = nlohmann::json;

// Runs `use` with a host and reports what the validation layer said, about destruction too.
template<class Fn> Json withHost(const Arguments& args, bool measure, Fn&& use) {
    gpu::InstanceOptions options;
    if (args.validation) {
        options.validation = true;
        options.loader = envLoader();
    }
    V2Host host(options, args.gpu, measure);
    if (args.requireValidation && !host.instance->validating())
        throw std::runtime_error("vulkan validation layer required (--require-validation) but unavailable");
    Json result = use(host);
    host.releaseDevice();
    if (args.validation) {
        expectNoMessages(*host.instance);
    }
    return result;
}

void prepare(V2Host& host, const Json& request) {
    if (request.contains("viewport")) {
        const auto& vp = request.at("viewport");
        if (!vp.is_array() || vp.size() != 2) throw std::invalid_argument("viewport must be [width, height]");
        host.width = vp.at(0).get<std::uint32_t>();
        host.height = vp.at(1).get<std::uint32_t>();
        host.checkViewport();
    }
    if (request.contains("bindings")) host.bindings_ = request.at("bindings");  // What an earlier run saved.
}

Json operations(int argc, char** argv) {
    const auto usage = std::string("v2 ") + flagHelp + " <project.haniya|dir> <request.json>";
    const auto args = parse(argc, argv, usage);
    if (args.positional.size() != 2) throw std::invalid_argument(usage);
    const auto request = Json::parse(v2host::readText(args.positional[1]));
    const auto& ops = request.at("ops");
    if (!ops.is_array()) throw std::invalid_argument("expected ops array");
    const bool measure = std::any_of(ops.begin(), ops.end(), [](const Json& op) { return op.value("op", "") == "profile"; });
    return withHost(args, measure, [&](V2Host& host) {
        prepare(host, request);
        host.open(args.positional[0], request.value("seed", std::uint64_t{1}));
        Json result{{"backend", "vulkan"}, {"device", host.device->adapter().name},
                    {"viewport", {host.width, host.height}}, {"results", Json::array()}};
        for (const auto& op : ops) {
            auto item = host.run(op);
            item["op"] = op.at("op");
            result["results"].push_back(std::move(item));
        }
        return result;
    });
}

Json asJson(std::pair<std::uint32_t, std::uint32_t> size) { return {size.first, size.second}; }

// The request's operations, if any, bring the game to the place of interest first.
Json profile(int argc, char** argv) {
    const auto usage = std::string("profile ") + flagHelp + " [--size 1280x720] [--warmup 60] [--steps 120] [--request request.json] <project.haniya|dir>";
    const auto args = parse(argc, argv, usage, {"--size", "--warmup", "--steps", "--request"});
    if (args.positional.size() != 1) throw std::invalid_argument(usage);
    Json request = {{"viewport", {1280, 720}}, {"ops", Json::array()}};
    if (const auto it = args.options.find("--request"); it != args.options.end()) request.update(Json::parse(v2host::readText(it->second)));
    if (const auto it = args.options.find("--size"); it != args.options.end()) request["viewport"] = asJson(sizeOf(it->second));
    return withHost(args, true, [&](V2Host& host) {
        prepare(host, request);
        host.open(args.positional[0], request.value("seed", std::uint64_t{1}));
        for (const auto& op : request.at("ops")) (void)host.run(op);
        return host.run({{"op", "profile"}, {"warmup", number(args, "--warmup", std::uint64_t{60})}, {"steps", number(args, "--steps", std::uint64_t{120})}});
    });
}

Json test(int argc, char** argv) {
    const auto usage = std::string("test ") + flagHelp + " [--size 640x360] [--max-steps 36000] <project.haniya|dir> [part of a test's name]";
    const auto args = parse(argc, argv, usage, {"--size", "--max-steps"});
    if (args.positional.empty() || args.positional.size() > 2) throw std::invalid_argument(usage);
    return withHost(args, false, [&](V2Host& host) {
        const auto it = args.options.find("--size");
        prepare(host, {{"viewport", it == args.options.end() ? Json{640, 360} : asJson(sizeOf(it->second))}});
        return runTests(host, args.positional[0], args.positional.size() > 1 ? args.positional[1] : "", number(args, "--max-steps", std::uint64_t{36000}));
    });
}
}  // namespace

bool isV2Command(int argc, char** argv) {
    const std::string_view command = argc > 1 ? argv[1] : "";
    if (command == "v2" || command == "test" || command == "build" || command == "trace" || command == "edit") return true;
    if (command != "profile" && command != "preview") return false;  // Shared with v1 scenes: the project decides.
    return std::any_of(argv + 2, argv + argc, [](const char* arg) { return arg[0] != '-' && runtime::isV2Project(arg); });
}

Json v2Command(int argc, char** argv) {
    const std::string_view command = argv[1];
    if (command == "preview") {
#ifdef HANIYA_PREVIEW
        return previewCommand(argc, argv);
#else
        throw std::invalid_argument("preview: this build has no window");
#endif
    }
    if (command == "build") return buildCommand(argc, argv);
    if (command == "trace") return traceCommand(argc, argv);
    if (command == "edit") return editCommand(argc, argv);
    return command == "test" ? test(argc, argv) : command == "profile" ? profile(argc, argv) : operations(argc, argv);
}

}  // namespace haniya
