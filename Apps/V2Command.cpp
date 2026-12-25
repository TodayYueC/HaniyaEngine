#include "Fields.hpp"
#include "V2Command.hpp"
#include "V2Arguments.hpp"
#include "V2Host.hpp"
#include "V2Server.hpp"
#include "V2Test.hpp"
#include "Recordings.hpp"
#include <haniya/net/Relay.hpp>
#include <algorithm>
#include <atomic>
#include <csignal>
#include <iostream>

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
    if (options.validation && !host.instance->validating())
        std::cerr << "note: --validation checks nothing here, for the Vulkan validation layer is not installed\n";
    Json result;
    try {
        result = use(host);
    } catch (...) {
        if (const auto log = host.takeLog(); !log.is_null()) std::cerr << log.get<std::string>() << "\n";  // Printed before it went wrong.
        for (const auto& each : host.warnings) std::cerr << each << "\n";
        throw;
    }
    if (!host.warnings.empty()) result["warnings"] = host.warnings;
    if (!host.slowContent.empty()) result["slowStart"] = host.slowContent;
    host.releaseDevice();
    if (args.validation) {
        expectNoMessages(*host.instance);
    }
    return result;
}

void prepare(V2Host& host, const Json& request) {
    onlyFields(request, "the request", {"seed", "scene", "viewport", "data", "launch", "play", "bindings", "ops"});
    if (request.contains("viewport")) {
        const auto& vp = request.at("viewport");
        if (!vp.is_array() || vp.size() != 2) throw std::invalid_argument("viewport must be [width, height]");
        host.width = vp.at(0).get<std::uint32_t>();
        host.height = vp.at(1).get<std::uint32_t>();
        host.checkViewport();
    }
    host.scene = request.value("scene", std::string{});
    if (request.contains("data")) host.data = base::pathOf(request.at("data").get<std::string>());
    if (request.contains("launch")) {
        onlyFields(request.at("launch"), "launch", {"server", "arguments"});
        host.server = request.at("launch").value("server", false);
        host.arguments = request.at("launch").value("arguments", std::vector<std::string>{});
    }
    if (request.contains("play")) host.replay = recordings::load(base::pathOf(request.at("play").get<std::string>()));
    if (request.contains("bindings")) host.bindings_ = request.at("bindings");  // What an earlier run saved.
}

Json operations(int argc, char** argv) {
    const auto usage = usageOf("v2");
    const auto args = parse(argc, argv, usage);
    if (args.positional.size() != 2) throw std::invalid_argument(usage);
    const auto request = Json::parse(v2host::readText(args.positional[1]));
    if (!request.is_object() || !request.contains("ops") || !request["ops"].is_array()) throw std::invalid_argument("the request is an object with a list: {\"ops\": [...]}");
    const auto& ops = request["ops"];
    const auto scripts = freshScripts(args.positional[0], false);
    const bool measure = std::any_of(ops.begin(), ops.end(), [](const Json& op) { return op.is_object() && op.value("op", "") == "profile"; });
    return withHost(args, measure, [&](V2Host& host) {
        prepare(host, request);
        host.open(args.positional[0], request.value("seed", std::uint64_t{1}));
        Json result{{"backend", "vulkan"}, {"device", host.device->adapter().name},
                    {"viewport", {host.width, host.height}}, {"results", Json::array()}};
        if (!scripts.is_null()) result["typescript"] = scripts;
        if (auto log = host.takeLog(); !log.is_null()) result["log"] = std::move(log);  // While it loaded.
        for (const auto& op : ops) {
            auto item = host.run(op);
            item["op"] = op.at("op");
            if (auto log = host.takeLog(); !log.is_null()) item["log"] = std::move(log);
            result["results"].push_back(std::move(item));
        }
        return result;
    });
}

Json asJson(std::pair<std::uint32_t, std::uint32_t> size) { return {size.first, size.second}; }

// The request's operations, if any, bring the game to the place of interest first.
Json profile(int argc, char** argv) {
    const auto usage = usageOf("profile");
    const auto args = parse(argc, argv, usage, {"--size", "--warmup", "--steps", "--request"});
    if (args.positional.size() != 1) throw std::invalid_argument(usage);
    Json request = {{"viewport", {1280, 720}}, {"ops", Json::array()}};
    if (const auto it = args.options.find("--request"); it != args.options.end()) request.update(Json::parse(v2host::readText(it->second)));
    if (const auto it = args.options.find("--size"); it != args.options.end()) request["viewport"] = asJson(sizeOf(it->second));
    (void)freshScripts(args.positional[0], false);
    return withHost(args, true, [&](V2Host& host) {
        prepare(host, request);
        host.open(args.positional[0], request.value("seed", std::uint64_t{1}));
        for (const auto& op : request.at("ops")) (void)host.run(op);
        return host.run({{"op", "profile"}, {"warmup", number(args, "--warmup", std::uint64_t{60})}, {"steps", number(args, "--steps", std::uint64_t{120})}});
    });
}

Json test(int argc, char** argv) {
    const auto usage = usageOf("test");
    const auto args = parse(argc, argv, usage, {"--size", "--max-steps", "--record"});
    if (args.positional.empty() || args.positional.size() > 2) throw std::invalid_argument(usage);
    const auto scripts = freshScripts(args.positional[0], true);
    return withHost(args, false, [&](V2Host& host) {
        const auto it = args.options.find("--size");
        prepare(host, {{"viewport", it == args.options.end() ? Json{640, 360} : asJson(sizeOf(it->second))}});
        std::filesystem::path records;
        if (const auto record = args.options.find("--record"); record != args.options.end()) records = base::pathOf(record->second);
        auto result = runTests(host, args.positional[0], args.positional.size() > 1 ? args.positional[1] : "", number(args, "--max-steps", std::uint64_t{36000}), records);
        if (!scripts.is_null()) result["typescript"] = scripts;
        return result;
    });
}
#ifdef HANIYA_PREVIEW
Json serve(int argc, char** argv) {
    const auto usage = usageOf("serve");
    const auto args = parse(argc, argv, usage, {"--data", "--ticks", "--seed"}, {"--"});
    if (args.positional.size() != 1) throw std::invalid_argument(usage);
    const auto data = args.options.find("--data");
    const auto seed = args.options.find("--seed");
    (void)freshScripts(args.positional[0], false);
    runServer({args.positional[0], data == args.options.end() ? std::filesystem::path{} : base::pathOf(data->second), v2host::executableDirectory() / "fonts",
               args.game, seed == args.options.end() ? newSeed() : seedOf(seed->second), number(args, "--ticks", std::uint64_t{0}), true});
    return {{"event", "ended"}};
}
#endif
// Between two copies of a game on this computer. Says where to join before it begins, and in the end how much it lost.
Json relay(int argc, char** argv) {
    const auto usage = usageOf("relay");
    const auto args = parse(argc, argv, usage, {"--port", "--delay", "--jitter", "--loss", "--seconds"});
    if (args.positional.size() != 1) throw std::invalid_argument(usage);
    const auto within = [&](const std::string& what, double value, double most) {
        if (!(value >= 0 && value <= most)) throw std::invalid_argument(what + " is from 0 to " + Json(most).dump() + "; " + usage);
        return value;
    };
    const auto port = [&](const std::string& what, const std::string& text) {
        const int n = std::all_of(text.begin(), text.end(), [](unsigned char c) { return c >= '0' && c <= '9'; }) && !text.empty() && text.size() < 6 ? std::stoi(text) : -1;
        return std::uint16_t(within(what, n, 65535));
    };
    net::BadLine line;
    line.target = port("the port of the host", args.positional[0]);
    if (const auto it = args.options.find("--port"); it != args.options.end()) line.port = port("--port", it->second);
    line.delay = within("--delay", number(args, "--delay", 50.0), 60000) / 1000;
    line.jitter = within("--jitter", number(args, "--jitter", 10.0), 60000) / 1000;
    line.loss = within("--loss", number(args, "--loss", 2.0), 100) / 100;
    line.seconds = within("--seconds", number(args, "--seconds", 0.0), 1e9);
    static std::atomic<bool> stop{false};
    const auto told = [](int) { stop = true; };
    std::signal(SIGINT, told);
    std::signal(SIGTERM, told);
#ifdef SIGBREAK
    std::signal(SIGBREAK, told);  // Of Windows, for programs that another one started.
#endif
    const auto done = v2host::require(net::relay(line, [](std::uint16_t own) { std::cout << Json{{"event", "ready"}, {"join", "127.0.0.1:" + std::to_string(own)}} << std::endl; }, stop));
    return {{"event", "ended"}, {"passed", done.passed}, {"lost", done.lost}};
}
}  // namespace

bool isV2Command(int argc, char** argv) {
    const std::string_view command = argc > 1 ? argv[1] : "describe";
    if (command == "describe") return argc != 3 || std::string_view(argv[2]) != "v1";
    if (command == "edit") return true;
    // Everything else about v1 names a scene, which is a single file, or is one of these.
    if (argc >= 3 && std::string_view(argv[2]).ends_with(".json") && !isGuided(std::string(command), true)) return false;
    return command != "module" && command != "projects" && command != "projects-shot";
}
std::string helpFor(int argc, char** argv) {
    const std::string command = argc > 1 ? argv[1] : "describe";
    return isV2Command(argc, argv) && command != "describe" && isGuided(command, false) ? "haniya describe " + command : "haniya describe";
}

Json v2Command(int argc, char** argv) {
    const std::string_view command = argc > 1 ? argv[1] : "describe";
    if (command == "describe" || command == "new" || command == "dts") return guideCommand(argc, argv);
    if (command == "preview") {
#ifdef HANIYA_PREVIEW
        return previewCommand(argc, argv);
#else
        throw std::invalid_argument("preview: this build has no window");
#endif
    }
    if (command == "serve") {
#ifdef HANIYA_PREVIEW
        return serve(argc, argv);
#else
        throw std::invalid_argument("serve: this build has no player");
#endif
    }
    if (command == "relay") return relay(argc, argv);
    if (command == "scripts") return scriptsCommand(argc, argv);
    if (command == "build") return buildCommand(argc, argv);
    if (command == "pack") return packCommand(argc, argv);
    if (command == "verify") return verifyCommand(argc, argv);
    if (command == "trace") return traceCommand(argc, argv);
    if (command == "edit") return editCommand(argc, argv);
    if (command == "test") return test(argc, argv);
    if (command == "profile") return profile(argc, argv);
    if (command == "v2") return operations(argc, argv);
    throw std::invalid_argument("there is no command " + std::string(command) + "; " + commandNames());
}

}  // namespace haniya
