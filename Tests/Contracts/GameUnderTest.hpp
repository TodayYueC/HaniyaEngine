#pragma once
// A game whose files are written by the test.
#include <haniya/base/Paths.hpp>
#include <haniya/runtime/Session.hpp>
#include <haniya/runtime/UserFiles.hpp>
#include <filesystem>
#include <fstream>
#include <functional>
#include <sstream>
#include <stdexcept>


namespace haniya::test {
namespace fs = std::filesystem;

inline void check(bool cond, const std::string& what) {
    if (!cond) throw std::runtime_error(what);
}
template<class T> T ok(base::Result<T> r) {
    if (auto* e = std::get_if<base::Error>(&r)) throw std::runtime_error(e->path + ": " + e->message);
    return std::get<T>(std::move(r));
}
inline void put(const fs::path& p, std::string_view text) {
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary) << text;
}
inline std::string get(const fs::path& p) {
    std::ostringstream out;
    out << std::ifstream(p, std::ios::binary).rdbuf();
    return out.str();
}

struct Game {
    std::unique_ptr<runtime::Session> session;
    Game(const fs::path& root, const std::string& code, const fs::path& user, bool waits = true, const std::string& more = "",
         const std::function<void(runtime::HostCallbacks&)>& extend = {}) {
        put(root / "project.haniya", R"({"format":2,"id":"66666666666666666666666666666666","name":"O","entry":"dist/main.js")" + more + "}");
        put(root / "dist/main.js", code);
        runtime::HostCallbacks callbacks;
        callbacks.userFolder = user;
        callbacks.waitForRequests = waits;
        if (extend) extend(callbacks);
        session = ok(runtime::Session::open(root, 7, std::move(callbacks)));
    }
    std::string log(int steps) {
        for (int i = 0; i < steps; ++i) ok(session->step());
        return session->host().log();
    }
};
inline void expect(const std::string& log, const std::string& part) { check(log.find(part) != log.npos, "expected \"" + part + "\" in\n" + log); }
}  // namespace haniya::test
