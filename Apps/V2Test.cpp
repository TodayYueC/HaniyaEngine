#include "V2Test.hpp"
#include <chrono>
#include <utility>

namespace haniya {
namespace {
using Json = nlohmann::json;

// Null when the test passed, otherwise what went wrong.
Json play(V2Host& host, std::size_t index, std::uint64_t maxSteps) {
    const auto tick = [&] { return host.session->simulation().tick().value; };
    const auto apply = [&](const Json& ops) {
        for (const auto& op : ops) (void)host.run(op);
    };
    Json answer = nullptr;
    for (bool fresh = true;; fresh = false) {
        Json turn;
        try {
            turn = Json::parse(v2host::require(host.session->host().resumeTest(index, answer.dump(), fresh)));
            answer = nullptr;
            if (turn.contains("failed")) {
                auto failure = turn.at("failed");
                failure["step"] = tick();
                return failure;
            }
            if (turn.contains("done")) return nullptr;
            apply(turn.at("ops"));
            if (turn.contains("request")) {
                answer = host.run(turn.at("request"));
                apply(turn.at("after"));
                continue;
            }
            const auto steps = turn.at("steps").get<std::uint64_t>();
            for (std::uint64_t i = 0; i < steps; ++i) {
                if (tick() >= maxSteps)
                    return {{"step", tick()}, {"what", "the test ended within --max-steps"}, {"expected", maxSteps}, {"actual", "still running"}};
                host.step();
                if (i == 0) apply(turn.at("after"));
            }
        } catch (const std::exception& e) {  // The game or the test itself broke.
            return {{"step", tick()}, {"error", e.what()}};
        }
    }
}
}  // namespace

Json runTests(V2Host& host, const std::filesystem::path& project, const std::string& filter, std::uint64_t maxSteps) {
    host.tests = true;
    host.open(project, 1);
    const auto tests = host.session->host().tests();
    if (tests.empty()) throw std::invalid_argument("the project has no tests; write some with defineTest in *.test.ts files");
    Json out = {{"passed", 0}, {"failed", 0}, {"tests", Json::array()}};
    bool used = false;
    for (std::size_t i = 0; i < tests.size(); ++i) {
        if (tests[i].name.find(filter) == std::string::npos) continue;
        if (std::exchange(used, true)) {
            host.close();
            host.open(project, 1);
        }
        const auto start = std::chrono::steady_clock::now();
        auto failure = play(host, i, maxSteps);
        const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
        const bool passed = failure.is_null();
        Json item = {{"test", tests[i].name}, {"source", tests[i].location}, {"passed", passed},
                     {"steps", host.session->simulation().tick().value}, {"seconds", std::round(seconds * 1000) / 1000}};
        if (auto log = host.takeLog(); !log.is_null()) item["log"] = std::move(log);
        if (!passed) item["failure"] = std::move(failure);
        out[passed ? "passed" : "failed"] = out[passed ? "passed" : "failed"].get<int>() + 1;
        out["tests"].push_back(std::move(item));
    }
    if (!used) throw std::invalid_argument("no test has '" + filter + "' in its name");
    return out;
}
}  // namespace haniya
